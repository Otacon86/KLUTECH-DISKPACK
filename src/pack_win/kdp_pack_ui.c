#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <commctrl.h>
#include <commdlg.h>
#include <shlobj.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "kdp_format.h"
#include "kdp_comp.h"
#include "crc32.h"
#include "kdp_pack_core.h"

/*
 * kdp_pack_ui.c
 * Win32-Oberfläche des KLUTECH-DiskPack Packers (Win32).
 * - Fenster mit Auswahl von Quellordner und Zielpfad (Basisname ohne .000)
 * - Modus-Auswahl: RAW (unkomprimiert) vs. Datenkompression (kdp_comp.h)
 * - Chunk-Größe: 720 KiB / 1200 KiB / 1440 KiB (Standard) / eigene Größe
 * - Fortschrittsbalken mit Prozentanzeige und deutsche Status-/Fehlermeldungen
 * - Kommandozeilenmodus: KDPACKWIN [quelle] [ziel] [chunk-KiB] [raw|comp]
 *
 * Die eigentliche Pack-Logik liegt in kdp_pack_core.c; dieses Modul stellt
 * nur die Benutzeroberfläche und die Rückmeldung des Fortschritts bereit.
 */

#define IDC_SRC_EDIT        101
#define IDC_SRC_BTN         102
#define IDC_DST_EDIT        103
#define IDC_DST_BTN         104
#define IDC_RADIO_1440      105
#define IDC_RADIO_720       106
#define IDC_RADIO_1200      107
#define IDC_RADIO_CUSTOM    108
#define IDC_CUSTOM_EDIT     109
#define IDC_ESTIMATE_LBL    110
#define IDC_PROGRESS_BAR    111
#define IDC_STATUS_LBL      112
#define IDC_START_BTN       113
#define IDC_RADIO_RAW       114
#define IDC_RADIO_COMP      115

static void pump_ui_messages(void) {
    MSG msg;
    while (PeekMessageA(&msg, NULL, 0, 0, PM_REMOVE)) {
        TranslateMessage(&msg);
        DispatchMessageA(&msg);
    }
}

/* Kontext für den Fortschritts-Callback: Referenzen auf die UI-Steuerelemente */
typedef struct {
    HWND hwnd_progress;
    HWND hwnd_status;
} PackUiCtx;

static int ui_progress_callback(unsigned long done_bytes, unsigned long total_bytes,
                                int pct, const char *status_msg, void *user_data) {
    PackUiCtx *ctx = (PackUiCtx *)user_data;
    (void)done_bytes;
    (void)total_bytes;
    if (ctx == NULL) {
        return 1;
    }
    if (ctx->hwnd_progress != NULL) {
        SendMessageA(ctx->hwnd_progress, PBM_SETPOS, (WPARAM)pct, 0);
    }
    if (ctx->hwnd_status != NULL && status_msg != NULL) {
        SetWindowTextA(ctx->hwnd_status, status_msg);
    }
    pump_ui_messages();
    return 1;
}

static void browse_folder(HWND hwnd_owner, HWND hwnd_edit) {
    BROWSEINFOA bi;
    LPITEMIDLIST pidl;
    char path[MAX_PATH];

    memset(&bi, 0, sizeof(bi));
    bi.hwndOwner = hwnd_owner;
    bi.lpszTitle = "Startordner zum Verpacken auswaehlen:";
    bi.ulFlags = BIF_RETURNONLYFSDIRS;

    pidl = SHBrowseForFolderA(&bi);
    if (pidl != NULL) {
        if (SHGetPathFromIDListA(pidl, path)) {
            SetWindowTextA(hwnd_edit, path);
        }
        CoTaskMemFree(pidl);
    }
}

static void browse_save_target(HWND hwnd_owner, HWND hwnd_edit) {
    OPENFILENAMEA ofn;
    char path[MAX_PATH];
    path[0] = '\0';

    memset(&ofn, 0, sizeof(ofn));
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner = hwnd_owner;
    ofn.lpstrFilter = "DiskPack Chunks (*.000)\0*.000\0Alle Dateien (*.*)\0*.*\0";
    ofn.lpstrFile = path;
    ofn.nMaxFile = sizeof(path);
    ofn.lpstrTitle = "Zielarchiv (Basisname) auswaehlen";
    ofn.Flags = OFN_OVERWRITEPROMPT | OFN_PATHMUSTEXIST;

    if (GetSaveFileNameA(&ofn)) {
        size_t len = strlen(path);
        if (len > 4 && strcmp(path + len - 4, ".000") == 0) {
            path[len - 4] = '\0';
        }
        SetWindowTextA(hwnd_edit, path);
    }
}

static uint16_t get_selected_mode(HWND hwnd) {
    if (IsDlgButtonChecked(hwnd, IDC_RADIO_COMP) == BST_CHECKED) {
        return KDP_MODE_COMPRESSED;
    }
    return KDP_MODE_RAW;
}

static uint32_t get_selected_chunk_size(HWND hwnd) {
    if (IsDlgButtonChecked(hwnd, IDC_RADIO_720) == BST_CHECKED) {
        return KDP_CHUNK_720K;
    } else if (IsDlgButtonChecked(hwnd, IDC_RADIO_1200) == BST_CHECKED) {
        return KDP_CHUNK_1200K;
    } else if (IsDlgButtonChecked(hwnd, IDC_RADIO_CUSTOM) == BST_CHECKED) {
        char buf[32];
        unsigned long kib = 1440UL;
        GetWindowTextA(GetDlgItem(hwnd, IDC_CUSTOM_EDIT), buf, sizeof(buf));
        kib = strtoul(buf, NULL, 10);
        if (kib < 1UL) kib = 1440UL;
        return (uint32_t)(kib * 1024UL);
    }
    return KDP_CHUNK_1440K;
}

static void update_estimate_display(HWND hwnd) {
    char src[MAX_PATH];
    DWORD attr;
    EntryList list;
    uint32_t chunk_size;
    unsigned long est_chunks;
    char text[160];

    GetWindowTextA(GetDlgItem(hwnd, IDC_SRC_EDIT), src, sizeof(src));
    if (src[0] == '\0') {
        SetWindowTextA(GetDlgItem(hwnd, IDC_ESTIMATE_LBL), "Geschaetzte Teile: -");
        return;
    }

    attr = GetFileAttributesA(src);
    if (attr == INVALID_FILE_ATTRIBUTES || !(attr & FILE_ATTRIBUTE_DIRECTORY)) {
        SetWindowTextA(GetDlgItem(hwnd, IDC_ESTIMATE_LBL), "Ungueltiger Quellordner");
        return;
    }

    memset(&list, 0, sizeof(list));
    if (!kdp_pack_scan_directory(src, &list)) {
        SetWindowTextA(GetDlgItem(hwnd, IDC_ESTIMATE_LBL), "Fehler beim Scannen!");
        return;
    }

    chunk_size = get_selected_chunk_size(hwnd);
    est_chunks = kdp_pack_estimate_chunks(list.total_data_bytes, list.count, chunk_size);

    if (est_chunks > 0) {
        unsigned long last_idx = est_chunks - 1UL;
        if (get_selected_mode(hwnd) == KDP_MODE_COMPRESSED) {
            sprintf(text, "Max. Teile (unkompr.): %lu (.000 bis .%03lu) | %lu Eintr., %.2f MB (Kompr. aktiv)",
                    est_chunks, last_idx, list.count, (double)list.total_data_bytes / (1024.0 * 1024.0));
        } else {
            sprintf(text, "Geschaetzte Teile: %lu (.000 bis .%03lu) | %lu Eintraege, %.2f MB",
                    est_chunks, last_idx, list.count, (double)list.total_data_bytes / (1024.0 * 1024.0));
        }
    } else {
        strcpy(text, "Geschaetzte Teile: 0");
    }

    SetWindowTextA(GetDlgItem(hwnd, IDC_ESTIMATE_LBL), text);
    kdp_pack_entry_list_free(&list);
}

static LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    static HFONT hFont = NULL;

    switch (msg) {
        case WM_CREATE: {
            HWND hCtrl;
            hFont = (HFONT)GetStockObject(DEFAULT_GUI_FONT);

            hCtrl = CreateWindowExA(0, "STATIC", "Startordner (Quellordner):", WS_CHILD | WS_VISIBLE,
                                    16, 16, 220, 18, hwnd, NULL, NULL, NULL);
            SendMessageA(hCtrl, WM_SETFONT, (WPARAM)hFont, TRUE);

            hCtrl = CreateWindowExA(WS_EX_CLIENTEDGE, "EDIT", "", WS_CHILD | WS_VISIBLE | ES_AUTOHSCROLL,
                                    16, 36, 380, 24, hwnd, (HMENU)IDC_SRC_EDIT, NULL, NULL);
            SendMessageA(hCtrl, WM_SETFONT, (WPARAM)hFont, TRUE);

            hCtrl = CreateWindowExA(0, "BUTTON", "Durchsuchen...", WS_CHILD | WS_VISIBLE | BS_PUSHBUTTON,
                                    404, 36, 92, 24, hwnd, (HMENU)IDC_SRC_BTN, NULL, NULL);
            SendMessageA(hCtrl, WM_SETFONT, (WPARAM)hFont, TRUE);

            hCtrl = CreateWindowExA(0, "STATIC", "Zielarchiv (Pfad + Basisname ohne .000):", WS_CHILD | WS_VISIBLE,
                                    16, 72, 300, 18, hwnd, NULL, NULL, NULL);
            SendMessageA(hCtrl, WM_SETFONT, (WPARAM)hFont, TRUE);

            hCtrl = CreateWindowExA(WS_EX_CLIENTEDGE, "EDIT", "", WS_CHILD | WS_VISIBLE | ES_AUTOHSCROLL,
                                    16, 92, 380, 24, hwnd, (HMENU)IDC_DST_EDIT, NULL, NULL);
            SendMessageA(hCtrl, WM_SETFONT, (WPARAM)hFont, TRUE);

            hCtrl = CreateWindowExA(0, "BUTTON", "Durchsuchen...", WS_CHILD | WS_VISIBLE | BS_PUSHBUTTON,
                                    404, 92, 92, 24, hwnd, (HMENU)IDC_DST_BTN, NULL, NULL);
            SendMessageA(hCtrl, WM_SETFONT, (WPARAM)hFont, TRUE);

            hCtrl = CreateWindowExA(0, "BUTTON", "Pack-Modus / Kompression", WS_CHILD | WS_VISIBLE | BS_GROUPBOX,
                                    16, 128, 480, 52, hwnd, NULL, NULL, NULL);
            SendMessageA(hCtrl, WM_SETFONT, (WPARAM)hFont, TRUE);

            hCtrl = CreateWindowExA(0, "BUTTON", "RAW (unkomprimiert)", WS_CHILD | WS_VISIBLE | BS_AUTORADIOBUTTON | WS_GROUP,
                                    28, 148, 200, 20, hwnd, (HMENU)IDC_RADIO_RAW, NULL, NULL);
            SendMessageA(hCtrl, WM_SETFONT, (WPARAM)hFont, TRUE);
            CheckDlgButton(hwnd, IDC_RADIO_RAW, BST_CHECKED);

            hCtrl = CreateWindowExA(0, "BUTTON", "Datenkompression", WS_CHILD | WS_VISIBLE | BS_AUTORADIOBUTTON,
                                    260, 148, 200, 20, hwnd, (HMENU)IDC_RADIO_COMP, NULL, NULL);
            SendMessageA(hCtrl, WM_SETFONT, (WPARAM)hFont, TRUE);

            hCtrl = CreateWindowExA(0, "BUTTON", "Diskettenformat / Chunk-Groesse", WS_CHILD | WS_VISIBLE | BS_GROUPBOX,
                                    16, 188, 480, 118, hwnd, NULL, NULL, NULL);
            SendMessageA(hCtrl, WM_SETFONT, (WPARAM)hFont, TRUE);

            hCtrl = CreateWindowExA(0, "BUTTON", "1440 KiB (3,5"" HD, Standard)", WS_CHILD | WS_VISIBLE | BS_AUTORADIOBUTTON | WS_GROUP,
                                    28, 210, 220, 20, hwnd, (HMENU)IDC_RADIO_1440, NULL, NULL);
            SendMessageA(hCtrl, WM_SETFONT, (WPARAM)hFont, TRUE);
            CheckDlgButton(hwnd, IDC_RADIO_1440, BST_CHECKED);

            hCtrl = CreateWindowExA(0, "BUTTON", "720 KiB (3,5"" DD)", WS_CHILD | WS_VISIBLE | BS_AUTORADIOBUTTON,
                                    28, 234, 220, 20, hwnd, (HMENU)IDC_RADIO_720, NULL, NULL);
            SendMessageA(hCtrl, WM_SETFONT, (WPARAM)hFont, TRUE);

            hCtrl = CreateWindowExA(0, "BUTTON", "1200 KiB (5,25"" HD)", WS_CHILD | WS_VISIBLE | BS_AUTORADIOBUTTON,
                                    260, 210, 220, 20, hwnd, (HMENU)IDC_RADIO_1200, NULL, NULL);
            SendMessageA(hCtrl, WM_SETFONT, (WPARAM)hFont, TRUE);

            hCtrl = CreateWindowExA(0, "BUTTON", "Eigene Groesse (KiB):", WS_CHILD | WS_VISIBLE | BS_AUTORADIOBUTTON,
                                    260, 234, 140, 20, hwnd, (HMENU)IDC_RADIO_CUSTOM, NULL, NULL);
            SendMessageA(hCtrl, WM_SETFONT, (WPARAM)hFont, TRUE);

            hCtrl = CreateWindowExA(WS_EX_CLIENTEDGE, "EDIT", "1440", WS_CHILD | WS_VISIBLE | ES_NUMBER,
                                    404, 232, 76, 22, hwnd, (HMENU)IDC_CUSTOM_EDIT, NULL, NULL);
            SendMessageA(hCtrl, WM_SETFONT, (WPARAM)hFont, TRUE);

            hCtrl = CreateWindowExA(0, "STATIC", "Geschaetzte Teile: -", WS_CHILD | WS_VISIBLE,
                                    28, 272, 456, 20, hwnd, (HMENU)IDC_ESTIMATE_LBL, NULL, NULL);
            SendMessageA(hCtrl, WM_SETFONT, (WPARAM)hFont, TRUE);

            hCtrl = CreateWindowExA(0, PROGRESS_CLASSA, NULL, WS_CHILD | WS_VISIBLE | PBS_SMOOTH,
                                    16, 320, 480, 24, hwnd, (HMENU)IDC_PROGRESS_BAR, NULL, NULL);
            SendMessageA(hCtrl, PBM_SETRANGE32, 0, 100);
            SendMessageA(hCtrl, PBM_SETPOS, 0, 0);

            hCtrl = CreateWindowExA(0, "STATIC", "Bereit.", WS_CHILD | WS_VISIBLE,
                                    16, 354, 480, 20, hwnd, (HMENU)IDC_STATUS_LBL, NULL, NULL);
            SendMessageA(hCtrl, WM_SETFONT, (WPARAM)hFont, TRUE);

            hCtrl = CreateWindowExA(0, "BUTTON", "Packen starten", WS_CHILD | WS_VISIBLE | BS_DEFPUSHBUTTON,
                                    180, 386, 150, 32, hwnd, (HMENU)IDC_START_BTN, NULL, NULL);
            SendMessageA(hCtrl, WM_SETFONT, (WPARAM)hFont, TRUE);
            return 0;
        }

        case WM_COMMAND: {
            int wmId = LOWORD(wParam);
            int wmEvent = HIWORD(wParam);

            if (wmId == IDC_SRC_BTN && wmEvent == BN_CLICKED) {
                browse_folder(hwnd, GetDlgItem(hwnd, IDC_SRC_EDIT));
                update_estimate_display(hwnd);
            } else if (wmId == IDC_DST_BTN && wmEvent == BN_CLICKED) {
                browse_save_target(hwnd, GetDlgItem(hwnd, IDC_DST_EDIT));
            } else if ((wmId == IDC_SRC_EDIT || wmId == IDC_CUSTOM_EDIT) && wmEvent == EN_CHANGE) {
                update_estimate_display(hwnd);
            } else if ((wmId == IDC_RADIO_1440 || wmId == IDC_RADIO_720 ||
                        wmId == IDC_RADIO_1200 || wmId == IDC_RADIO_CUSTOM ||
                        wmId == IDC_RADIO_RAW || wmId == IDC_RADIO_COMP) && wmEvent == BN_CLICKED) {
                update_estimate_display(hwnd);
            } else if (wmId == IDC_START_BTN && wmEvent == BN_CLICKED) {
                char src[MAX_PATH];
                char dst[MAX_PATH];
                uint32_t csize;
                uint16_t mode;
                PackUiCtx ctx;

                GetWindowTextA(GetDlgItem(hwnd, IDC_SRC_EDIT), src, sizeof(src));
                GetWindowTextA(GetDlgItem(hwnd, IDC_DST_EDIT), dst, sizeof(dst));
                csize = get_selected_chunk_size(hwnd);
                mode = get_selected_mode(hwnd);

                if (src[0] == '\0' || dst[0] == '\0') {
                    MessageBoxA(hwnd, "Bitte Startordner und Zielarchiv angeben!", "KLUTECH-DiskPack", MB_ICONWARNING);
                    return 0;
                }

                ctx.hwnd_progress = GetDlgItem(hwnd, IDC_PROGRESS_BAR);
                ctx.hwnd_status = GetDlgItem(hwnd, IDC_STATUS_LBL);

                EnableWindow(GetDlgItem(hwnd, IDC_START_BTN), FALSE);
                SendMessageA(GetDlgItem(hwnd, IDC_PROGRESS_BAR), PBM_SETPOS, 0, 0);

                if (kdp_pack_create_archive(src, dst, csize, mode,
                                            ui_progress_callback, &ctx)) {
                    MessageBoxA(hwnd, "Archiv erfolgreich gepackt!", "KLUTECH-DiskPack", MB_ICONINFORMATION);
                } else {
                    MessageBoxA(hwnd, "Fehler beim Packen aufgetreten!", "KLUTECH-DiskPack", MB_ICONERROR);
                }
                EnableWindow(GetDlgItem(hwnd, IDC_START_BTN), TRUE);
            }
            return 0;
        }
        case WM_DESTROY:
            PostQuitMessage(0);
            return 0;
    }
    return DefWindowProcA(hwnd, msg, wParam, lParam);
}

static int parse_cli_args(const char *cmd, char args[][MAX_PATH], int max_args) {
    int count = 0;
    const char *p = cmd;
    while (*p && count < max_args) {
        int idx = 0;
        int in_quotes = 0;
        while (*p == ' ' || *p == '\t') p++;
        if (!*p) break;
        if (*p == '"') {
            in_quotes = 1;
            p++;
        }
        while (*p && idx < MAX_PATH - 1) {
            if (in_quotes) {
                if (*p == '"') {
                    p++;
                    break;
                }
            } else {
                if (*p == ' ' || *p == '\t') break;
            }
            args[count][idx++] = *p++;
        }
        args[count][idx] = '\0';
        count++;
    }
    return count;
}

int WINAPI WinMain(HINSTANCE hInstance, HINSTANCE hPrevInstance, LPSTR lpCmdLine, int nCmdShow) {
    WNDCLASSEXA wc;
    HWND hwnd;
    MSG msg;
    char cli_args[4][MAX_PATH];
    int argc_cli;

    (void)hPrevInstance;

    argc_cli = parse_cli_args(lpCmdLine, cli_args, 4);
    if (argc_cli >= 2) {
        uint32_t csize = KDP_CHUNK_1440K;
        uint16_t mode = KDP_MODE_RAW;
        int a;

        for (a = 2; a < argc_cli; a++) {
            if (_stricmp(cli_args[a], "comp") == 0 ||
                _stricmp(cli_args[a], "-comp") == 0 ||
                _stricmp(cli_args[a], "/comp") == 0 ||
                _stricmp(cli_args[a], "1") == 0) {
                mode = KDP_MODE_COMPRESSED;
            } else if (_stricmp(cli_args[a], "raw") == 0 ||
                       _stricmp(cli_args[a], "-raw") == 0 ||
                       _stricmp(cli_args[a], "/raw") == 0 ||
                       _stricmp(cli_args[a], "0") == 0) {
                mode = KDP_MODE_RAW;
            } else {
                unsigned long kib = strtoul(cli_args[a], NULL, 10);
                if (kib >= 1UL) {
                    csize = (uint32_t)(kib * 1024UL);
                }
            }
        }

        /* Kommandozeilenmodus ohne UI: direkt den Pack-Kern aufrufen */
        if (kdp_pack_create_archive(cli_args[0], cli_args[1], csize, mode, NULL, NULL)) {
            return 0;
        }
        return 1;
    }

    InitCommonControls();

    memset(&wc, 0, sizeof(wc));
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = WndProc;
    wc.hInstance = hInstance;
    wc.hCursor = LoadCursorA(NULL, IDC_ARROW);
    wc.hbrBackground = (HBRUSH)(COLOR_BTNFACE + 1);
    wc.lpszClassName = "KDPACKWIN_CLASS";
    wc.hIcon = LoadIconA(hInstance, MAKEINTRESOURCEA(1));
    if (wc.hIcon == NULL) {
        wc.hIcon = LoadIconA(NULL, IDI_APPLICATION);
    }
    wc.hIconSm = (HICON)LoadImageA(hInstance, MAKEINTRESOURCEA(1), IMAGE_ICON,
                                   GetSystemMetrics(SM_CXSMICON),
                                   GetSystemMetrics(SM_CYSMICON),
                                   LR_DEFAULTCOLOR);
    if (wc.hIconSm == NULL) {
        wc.hIconSm = wc.hIcon;
    }

    if (!RegisterClassExA(&wc)) {
        return 1;
    }

    hwnd = CreateWindowExA(0, "KDPACKWIN_CLASS", "KLUTECH-DiskPack Packer (Win32) v0.2701",
                           WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX,
                           CW_USEDEFAULT, CW_USEDEFAULT, 526, 470,
                           NULL, NULL, hInstance, NULL);
    if (hwnd == NULL) {
        return 1;
    }

    ShowWindow(hwnd, nCmdShow);
    UpdateWindow(hwnd);

    while (GetMessageA(&msg, NULL, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageA(&msg);
    }

    return (int)msg.wParam;
}
