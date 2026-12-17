/* KLUTECH-DiskPack Entpacker (KDPACK.EXE)
 *
 * Voller Funktionsumfang: RAW-Modus (0) und KDP-LZSS-Kompression (1),
 * Multi-Chunk-Archive (.000, .001, ...), Fortschrittsbalken,
 * Ordner-Anlage, CRC32-Pruefung sowie ESC-Abbruch mit C:\DEBUG.TXT.
 *
 * Memory Model: Compact (-mc) – Code Near, Data Far.
 * DOS I/O via Watcom _dos_* Funktionen und segment-sicherem INT 21h.
 */

#include "crc32.h"
#include "kdp_format.h"
#include "kdp_comp.h"

#include <dos.h>
#include <stdlib.h>
#include <string.h>
#include <fcntl.h>
#include <sys/stat.h>

/* Far-Puffer fuer Compact Model (Data Far) */
static unsigned char far kdp_io_buf[KDP_IO_BUF_SIZE];
static unsigned char far kdp_decomp_buf[KDP_COMP_BLOCK_SIZE];

/* ========================================================================
 * MS-DOS I/O Layer (Compact-Model-sicher)
 * ======================================================================== */

#define KDP_DOS_MAX_FILES 4
#define KDP_DEBUG_PATH    "C:\\DEBUG.TXT"

static int kdp_dos_handle[KDP_DOS_MAX_FILES];
static int kdp_debug_enabled = 0;
static int kdp_debug_started = 0;

static void dos_init_handles(void) {
    int i;
    for (i = 0; i < KDP_DOS_MAX_FILES; i++) {
        kdp_dos_handle[i] = -1;
    }
}

static int dos_alloc_handle(void) {
    int i;
    for (i = 0; i < KDP_DOS_MAX_FILES; i++) {
        if (kdp_dos_handle[i] < 0) {
            kdp_dos_handle[i] = 0;
            return i;
        }
    }
    return -1;
}

static void dos_free_handle(int slot) {
    if (slot >= 0 && slot < KDP_DOS_MAX_FILES) {
        kdp_dos_handle[slot] = -1;
    }
}

/* Schreibt ein Zeichen auf stdout (Handle 1) */
static void dos_putc(char c) {
    unsigned written = 0;
    unsigned char ch = (unsigned char)c;
    _dos_write(1, (const void far *)&ch, 1, &written);
}

static void dos_puts(const char *s) {
    if (!s) {
        return;
    }
    while (*s) {
        dos_putc(*s++);
    }
}

/* Oeffnet Datei: write=0 -> Read Only, write=1 -> Write Only */
static int dos_fopen(const char far *path, int write) {
    unsigned int handle = 0;
    unsigned int mode = write ? O_WRONLY : O_RDONLY;
    int slot = dos_alloc_handle();
    if (slot < 0) {
        return -1;
    }
    if (_dos_open(path, mode, &handle) != 0) {
        dos_free_handle(slot);
        return -1;
    }
    kdp_dos_handle[slot] = (int)handle;
    return slot;
}

/* Erstellt neue Datei (trunciert falls vorhanden) */
static int dos_fcreate(const char far *path) {
    unsigned int handle = 0;
    int slot = dos_alloc_handle();
    if (slot < 0) {
        return -1;
    }
    if (_dos_creat(path, 0, &handle) != 0) {
        dos_free_handle(slot);
        return -1;
    }
    kdp_dos_handle[slot] = (int)handle;
    return slot;
}

/* Liest von Datei-Handle in Puffer (Far-Pointer sicher in Compact Model) */
static int dos_fread(int slot, void far *buf, unsigned len) {
    unsigned bytes_read = 0;
    if (slot < 0 || slot >= KDP_DOS_MAX_FILES || kdp_dos_handle[slot] < 0) {
        return -1;
    }
    if (_dos_read((unsigned int)kdp_dos_handle[slot], buf, len, &bytes_read) != 0) {
        return -1;
    }
    return (int)bytes_read;
}

/* Schreibt Puffer in Datei-Handle (Far-Pointer sicher in Compact Model) */
static int dos_fwrite(int slot, const void far *buf, unsigned len) {
    unsigned bytes_written = 0;
    if (slot < 0 || slot >= KDP_DOS_MAX_FILES || kdp_dos_handle[slot] < 0) {
        return -1;
    }
    if (_dos_write((unsigned int)kdp_dos_handle[slot], buf, len, &bytes_written) != 0) {
        return -1;
    }
    return (int)bytes_written;
}

static void dos_fclose(int slot) {
    if (slot >= 0 && slot < KDP_DOS_MAX_FILES && kdp_dos_handle[slot] >= 0) {
        _dos_close((unsigned int)kdp_dos_handle[slot]);
        kdp_dos_handle[slot] = -1;
    }
}

/* Erstellt Verzeichnis (INT 21h AH=39h – DS:DX explizit auf Far-Pointer gesetzt) */
static int dos_mkdir(const char far *path) {
    union REGS r;
    struct SREGS segregs;
    if (!path) {
        return -1;
    }
    segread(&segregs);
    segregs.ds = FP_SEG(path);
    r.h.ah = 0x39;
    r.x.dx = FP_OFF(path);
    int86x(0x21, &r, &r, &segregs);
    return (r.x.cflag) ? -1 : 0;
}

/* Tastatureingabe mit Echo (INT 21h AH=01h) */
static int dos_getch_echo(void) {
    union REGS r;
    r.h.ah = 0x01;
    int86(0x21, &r, &r);
    if (r.h.al == 0) {
        union REGS r2;
        r2.h.ah = 0x08;
        int86(0x21, &r2, &r2);
    }
    return (int)r.h.al;
}

/* ========================================================================
 * Sichere 32-Bit-Arithmetik fuer 16-Bit DOS
 * ======================================================================== */

static unsigned long safe_div32(unsigned long num, unsigned long den) {
    if (den == 0UL) {
        return 0UL;
    }
    return num / den;
}

/* ========================================================================
 * Debug-Log nach C:\DEBUG.TXT (nur aktiv, wenn aktiviert und kein Fehler)
 * ======================================================================== */

static void dbg_write_raw(const char *txt) {
    unsigned int handle = 0;
    unsigned int written = 0;
    unsigned int len = 0;
    union REGS r;

    if (!kdp_debug_enabled || !txt) {
        return;
    }
    while (txt[len] != '\0') {
        len++;
    }

    if (!kdp_debug_started) {
        if (_dos_creat((const char far *)KDP_DEBUG_PATH, 0, &handle) != 0) {
            kdp_debug_enabled = 0;
            return;
        }
        kdp_debug_started = 1;
    } else {
        if (_dos_open((const char far *)KDP_DEBUG_PATH, O_WRONLY, &handle) != 0) {
            kdp_debug_enabled = 0;
            return;
        }
        r.h.ah = 0x42;
        r.h.al = 0x02;
        r.x.bx = handle;
        r.x.cx = 0;
        r.x.dx = 0;
        int86(0x21, &r, &r);
    }

    if (len > 0U) {
        _dos_write(handle, (const void far *)txt, len, &written);
    }
    _dos_close(handle);
}

static void dbg_line(const char *msg) {
    dbg_write_raw(msg);
    dbg_write_raw("\r\n");
}

static void dbg_kv_str(const char *key, const char *val) {
    dbg_write_raw(key);
    dbg_write_raw(": ");
    dbg_write_raw(val ? val : "(null)");
    dbg_write_raw("\r\n");
}

static void dbg_kv_ulong(const char *key, unsigned long val) {
    char num[16];
    char rev[16];
    int i = 0;
    int j = 0;

    if (val == 0UL) {
        num[0] = '0';
        num[1] = '\0';
    } else {
        while (val > 0UL && i < 14) {
            rev[i++] = (char)('0' + (int)(val % 10UL));
            val = safe_div32(val, 10UL);
        }
        while (i > 0) {
            num[j++] = rev[--i];
        }
        num[j] = '\0';
    }

    dbg_write_raw(key);
    dbg_write_raw(": ");
    dbg_write_raw(num);
    dbg_write_raw("\r\n");
}

static void dbg_kv_hex(const char *key, uint32_t val) {
    static const char hex[17] = "0123456789ABCDEF";
    char buf[10];
    int i;
    int pos = 0;
    for (i = 28; i >= 0; i -= 4) {
        buf[pos++] = hex[(int)((val >> i) & 0xFUL)];
    }
    buf[pos] = '\0';

    dbg_write_raw(key);
    dbg_write_raw(": 0x");
    dbg_write_raw(buf);
    dbg_write_raw("\r\n");
}

/* Prueft ohne Blockieren via INT 21h AH=0Bh, ob ESC (0x1B) gedrueckt wurde */
static int dos_check_esc(void) {
    union REGS r;
    int guard = 0;

    while (guard < 16) {
        guard++;
        r.h.ah = 0x0B;
        int86(0x21, &r, &r);
        if (r.h.al == 0) {
            return 0;
        }
        r.h.ah = 0x08;
        int86(0x21, &r, &r);
        if (r.h.al == 0x1B) {
            return 1;
        }
        if (r.h.al == 0) {
            r.h.ah = 0x08;
            int86(0x21, &r, &r);
        }
    }
    return 0;
}

static void abort_with_esc_debug(const char *where, const char *detail,
                                 unsigned long idx, unsigned long offset,
                                 unsigned long done_bytes) {
    kdp_debug_enabled = 1;
    dbg_line("========================================");
    dbg_line("ABBRUCH DURCH ESC-TASTE!");
    dbg_kv_str("Stelle", where);
    dbg_kv_str("Detail", detail);
    dbg_kv_ulong("Index/Chunk", idx);
    dbg_kv_ulong("Offset", offset);
    dbg_kv_ulong("Entpackte Bytes", done_bytes);
    dbg_line("========================================");

    dos_puts("\r\nAbbruch durch ESC. Debug-Log gespeichert: ");
    dos_puts(KDP_DEBUG_PATH);
    dos_puts("\r\n");
}

/* ========================================================================
 * Zahlen- und Pfad-Hilfsfunktionen
 * ======================================================================== */

static void dos_putu(unsigned long n) {
    char buf[12];
    int i = 0;
    if (n == 0UL) {
        dos_putc('0');
        return;
    }
    while (n > 0UL) {
        buf[i++] = (char)('0' + (int)(n % 10UL));
        n = safe_div32(n, 10UL);
    }
    while (i > 0) {
        dos_putc(buf[--i]);
    }
}

static void dos_puthex(uint32_t v) {
    static const char hex[17] = "0123456789ABCDEF";
    int i;
    for (i = 28; i >= 0; i -= 4) {
        dos_putc(hex[(int)((v >> i) & 0xFUL)]);
    }
}

static void path_copy(char *dst, size_t cap, const char *src) {
    size_t i = 0;
    while (*src && i + 1 < cap) {
        dst[i] = *src++;
        i++;
    }
    dst[i] = '\0';
}

static void path_cat(char *dst, size_t cap, const char *src) {
    size_t o = 0;
    while (dst[o] && o + 1 < cap) {
        o++;
    }
    while (*src && o + 1 < cap) {
        dst[o] = *src++;
        o++;
    }
    dst[o] = '\0';
}

static void normalize_dest_root(char *dst, size_t cap, const char *src) {
    size_t len;
    path_copy(dst, cap, src);
    len = strlen(dst);
    while (len > 0) {
        char last = dst[len - 1];
        if (last == '\\' || last == '/') {
            if (len == 3 && dst[1] == ':') {
                dst[2] = '\\';
                dst[3] = '\0';
                break;
            }
            if (len == 1) {
                dst[0] = '\\';
                dst[1] = '\0';
                break;
            }
            dst[--len] = '\0';
        } else {
            break;
        }
    }
}

static void path_combine(char *out, size_t cap, const char *dest_root, const char *rel_path) {
    size_t i = 0;
    size_t j = 0;
    size_t rlen;

    while (*dest_root && i + 1 < cap) {
        char ch = *dest_root++;
        if (ch == '/') {
            ch = '\\';
        }
        out[i++] = ch;
    }
    out[i] = '\0';
    rlen = strlen(out);

    while (rel_path[j] == '\\' || rel_path[j] == '/') {
        j++;
    }

    if (rlen > 0 && rel_path[j] != '\0' && out[rlen - 1] != '\\' && i + 1 < cap) {
        out[i++] = '\\';
        out[i] = '\0';
    }

    while (rel_path[j] && i + 1 < cap) {
        char ch = rel_path[j++];
        if (ch == '/') {
            ch = '\\';
        }
        out[i++] = ch;
    }
    out[i] = '\0';
}

static void build_chunk_filename(const char *prefix, unsigned long idx, char *out, size_t cap) {
    char ext[6];
    unsigned int m = (unsigned int)(idx % 1000UL);

    ext[0] = '.';
    ext[1] = (char)('0' + (int)(safe_div32((unsigned long)m, 100UL) % 10UL));
    ext[2] = (char)('0' + (int)(safe_div32((unsigned long)m, 10UL) % 10UL));
    ext[3] = (char)('0' + (int)(m % 10UL));
    ext[4] = '\0';

    if (strlen(prefix) + 4U < cap) {
        path_copy(out, cap, prefix);
        path_cat(out, cap, ext);
    } else {
        out[0] = '\0';
    }
}

/* ========================================================================
 * Fortschrittsbalken
 * ======================================================================== */

static void kdp_progress_dos(const char *label, unsigned long done, unsigned long total, int *last_pct) {
    unsigned long pct = 0UL;
    unsigned long filled;
    unsigned long i;

    if (total > 0UL) {
        if (done >= total) {
            pct = 100UL;
        } else if (done <= 42949672UL) {
            pct = safe_div32(done * 100UL, total);
        } else {
            unsigned long d_kb = safe_div32(done, 1024UL);
            unsigned long t_kb = safe_div32(total, 1024UL);
            pct = (t_kb > 0UL) ? safe_div32(d_kb * 100UL, t_kb) : 100UL;
            if (pct > 100UL) {
                pct = 100UL;
            }
        }
    } else {
        pct = 100UL;
    }

    if (*last_pct >= 0 && (int)pct == *last_pct) {
        return;
    }
    *last_pct = (int)pct;

    dos_putc('\r');
    dos_puts(label);
    dos_puts(": [");
    filled = safe_div32(pct * 30UL, 100UL);
    for (i = 0UL; i < 30UL; i++) {
        dos_putc(i < filled ? '#' : '-');
    }
    dos_puts("] ");
    dos_putu(pct);
    dos_putc('%');
    if (pct == 100UL) {
        dos_puts("\r\n");
    }
}

/* ========================================================================
 * Chunk-Reader
 * ======================================================================== */

typedef struct {
    char          base_prefix[128];
    uint32_t      chunk_size;
    unsigned long chunk_index;
    unsigned long chunk_offset;
    int           fp;
} ChunkReader;

static int open_specific_chunk(ChunkReader *cr, unsigned long idx, int allow_prompt) {
    char path[160];

    if (cr->fp >= 0) {
        dos_fclose(cr->fp);
        cr->fp = -1;
    }

    build_chunk_filename(cr->base_prefix, idx, path, sizeof(path));
    if (path[0] == '\0') {
        dos_puts("\r\nFehler: Pfad zu lang fuer Teil ");
        dos_putu(idx);
        dos_puts(".\r\n");
        return 0;
    }

    for (;;) {
        if (dos_check_esc()) {
            abort_with_esc_debug("open_specific_chunk", path, idx, 0UL, 0UL);
            return 0;
        }

        cr->fp = dos_fopen((const char far *)path, 0);
        if (cr->fp >= 0) {
            cr->chunk_index = idx;
            cr->chunk_offset = 0UL;
            return 1;
        }

        if (!allow_prompt) {
            dos_puts("\r\nFehler: Kann Teil-Datei nicht oeffnen: ");
            dos_puts(path);
            dos_puts("\r\n");
            return 0;
        }

        dos_puts("\r\nBenoetige Teil ");
        dos_puts(path);
        dos_puts(". Bitte Diskette einlegen und Taste druecken (ESC/Q = Abbruch): ");
        {
            int ch = dos_getch_echo();
            dos_puts("\r\n");
            if (ch == 0x1B || ch == 'q' || ch == 'Q') {
                abort_with_esc_debug("open_specific_chunk_prompt", path, idx, 0UL, 0UL);
                return 0;
            }
        }
    }
}

static int cr_init(ChunkReader *cr, const char *first_chunk_path) {
    size_t len;
    const char *dot;
    const char *slash1;
    const char *slash2;
    const char *last_sep;

    memset(cr, 0, sizeof(*cr));
    cr->fp = -1;
    len = strlen(first_chunk_path);
    if (len == 0 || len >= sizeof(cr->base_prefix)) {
        return 0;
    }

    slash1 = strrchr(first_chunk_path, '\\');
    slash2 = strrchr(first_chunk_path, '/');
    if (slash1 != NULL && slash2 != NULL) {
        last_sep = (slash1 > slash2) ? slash1 : slash2;
    } else {
        last_sep = (slash1 != NULL) ? slash1 : slash2;
    }
    dot = strrchr(first_chunk_path, '.');
    if (dot != NULL && dot > first_chunk_path && (last_sep == NULL || dot > last_sep)) {
        size_t prefix_len = (size_t)(dot - first_chunk_path);
        if (prefix_len >= sizeof(cr->base_prefix)) {
            return 0;
        }
        path_copy(cr->base_prefix, sizeof(cr->base_prefix), first_chunk_path);
        cr->base_prefix[prefix_len] = '\0';
    } else {
        path_copy(cr->base_prefix, sizeof(cr->base_prefix), first_chunk_path);
    }

    cr->chunk_size = 0UL;
    return 1;
}

static void cr_close(ChunkReader *cr) {
    if (cr->fp >= 0) {
        dos_fclose(cr->fp);
        cr->fp = -1;
    }
}

static size_t cr_read_bytes(ChunkReader *cr, unsigned char far *dst, size_t len) {
    size_t total_read = 0;

    while (total_read < len) {
        unsigned long avail_in_chunk;
        unsigned long rem_req;
        size_t want;
        size_t got;

        if (dos_check_esc()) {
            abort_with_esc_debug("cr_read_bytes", cr->base_prefix, cr->chunk_index, cr->chunk_offset, (unsigned long)total_read);
            break;
        }

        if (cr->fp < 0 || (cr->chunk_size > 0UL && cr->chunk_offset >= cr->chunk_size)) {
            if (!open_specific_chunk(cr, cr->chunk_index + 1UL, 0)) {
                return total_read;
            }
        }

        rem_req = (unsigned long)(len - total_read);
        if (rem_req > (unsigned long)KDP_IO_BUF_SIZE) {
            rem_req = (unsigned long)KDP_IO_BUF_SIZE;
        }
        if (cr->chunk_size > 0UL) {
            avail_in_chunk = cr->chunk_size - cr->chunk_offset;
            if (rem_req > avail_in_chunk) {
                rem_req = avail_in_chunk;
            }
        }
        want = (size_t)rem_req;
        if (want == 0) {
            if (!open_specific_chunk(cr, cr->chunk_index + 1UL, 0)) {
                return total_read;
            }
            continue;
        }

        {
            int got_raw = dos_fread(cr->fp, dst + total_read, (unsigned)want);
            if (got_raw < 0) {
                dos_puts("\r\nFehler: Lesefehler in Chunk-Datei.\r\n");
                break;
            }
            if (got_raw == 0) {
                if (!open_specific_chunk(cr, cr->chunk_index + 1UL, 0)) {
                    break;
                }
                continue;
            }
            got = (size_t)got_raw;
        }

        cr->chunk_offset += (unsigned long)got;
        total_read += got;
    }

    return total_read;
}

/* ========================================================================
 * Verzeichnisse & CRC32-Pruefung
 * ======================================================================== */

static int ensure_dirs_for_path(const char *dest_root, const char *rel_path, int is_dir_itself) {
    char full[196];
    char tmp[196];
    size_t i, len;

    if (dest_root[0] != '\0' && rel_path[0] != '\0') {
        path_combine(full, sizeof(full), dest_root, rel_path);
    } else if (dest_root[0] != '\0') {
        path_copy(full, sizeof(full), dest_root);
    } else {
        path_copy(full, sizeof(full), rel_path);
    }

    len = strlen(full);
    tmp[0] = '\0';

    for (i = 0; i < len; i++) {
        char ch = full[i];
        if (ch == '/') {
            ch = '\\';
        }
        tmp[i] = ch;
        tmp[i + 1] = '\0';

        if (ch == '\\') {
            if (!(i == 2 && tmp[1] == ':') && !(i == 1 && tmp[1] == ':') && tmp[0] != '\0') {
                dos_mkdir((const char far *)tmp);
            }
        }
    }

    if (is_dir_itself && len > 0) {
        int is_drive_root = (len == 3 && full[1] == ':' && full[2] == '\\');
        int is_slash_root = (len == 1 && full[0] == '\\');
        if (!is_drive_root && !is_slash_root) {
            dos_mkdir((const char far *)full);
        }
    }

    return 1;
}

typedef struct {
    char     rel_path[KDP_MAX_PATH_83];
    uint32_t file_size;
    uint32_t file_crc;
    uint16_t flags;
} UnpackRecord;

static int verify_unpacked_data(const char *dest_root, const UnpackRecord *recs,
                                unsigned long rec_count, uint32_t expected_total_crc) {
    unsigned long i;
    uint32_t running_total_crc = kdp_crc32_init();
    int all_ok = 1;

    dos_puts("Pruefe entpackte Daten (CRC32)...\r\n");

    for (i = 0UL; i < rec_count; i++) {
        char fpath[196];
        int fp;
        uint32_t fcrc;
        unsigned long bytes_read = 0UL;

        if (dos_check_esc()) {
            abort_with_esc_debug("verify_unpacked_data", recs[i].rel_path, i, bytes_read, 0UL);
            return 0;
        }

        if (recs[i].flags & KDP_FLAG_DIR) {
            continue;
        }

        path_combine(fpath, sizeof(fpath), dest_root, recs[i].rel_path);
        fp = dos_fopen((const char far *)fpath, 0);
        if (fp < 0) {
            dos_puts("FEHLER: Datei fehlt beim Pruefen: ");
            dos_puts(fpath);
            dos_puts("\r\n");
            all_ok = 0;
            continue;
        }

        fcrc = kdp_crc32_init();
        for (;;) {
            int n_raw;
            size_t n;
            if (dos_check_esc()) {
                dos_fclose(fp);
                abort_with_esc_debug("verify_read_loop", fpath, i, bytes_read, 0UL);
                return 0;
            }
            n_raw = dos_fread(fp, kdp_io_buf, sizeof(kdp_io_buf));
            if (n_raw <= 0) {
                break;
            }
            n = (size_t)n_raw;
            fcrc = kdp_crc32_update(fcrc, kdp_io_buf, n);
            running_total_crc = kdp_crc32_update(running_total_crc, kdp_io_buf, n);
            bytes_read += (unsigned long)n;
        }
        dos_fclose(fp);
        fcrc = kdp_crc32_final(fcrc);

        if (bytes_read != (unsigned long)recs[i].file_size) {
            dos_puts("FEHLER: Groesse weicht ab bei ");
            dos_puts(recs[i].rel_path);
            dos_puts(" (ist ");
            dos_putu(bytes_read);
            dos_puts(", soll ");
            dos_putu((unsigned long)recs[i].file_size);
            dos_puts(")\r\n");
            all_ok = 0;
        } else if (fcrc != recs[i].file_crc) {
            dos_puts("FEHLER: CRC32 falsch bei ");
            dos_puts(recs[i].rel_path);
            dos_puts(" (ist ");
            dos_puthex(fcrc);
            dos_puts(", soll ");
            dos_puthex(recs[i].file_crc);
            dos_puts(")\r\n");
            all_ok = 0;
        }
    }

    running_total_crc = kdp_crc32_final(running_total_crc);
    if (running_total_crc != expected_total_crc) {
        dos_puts("FEHLER: Gesamt-CRC32 stimmt nicht (ist ");
        dos_puthex(running_total_crc);
        dos_puts(", soll ");
        dos_puthex(expected_total_crc);
        dos_puts(")\r\n");
        all_ok = 0;
    }

    if (all_ok) {
        dos_puts("OK: Alle Dateien und CRC32-Pruefsummen stimmen (");
        dos_puthex(expected_total_crc);
        dos_puts(").\r\n");
        return 1;
    }

    dos_puts("WARNUNG: Pruefung fehlgeschlagen! Daten koennen beschaedigt sein.\r\n");
    return 0;
}

/* ========================================================================
 * main
 * ======================================================================== */

int main(int argc, char **argv) {
    ChunkReader cr;
    kdp_header_t hdr;
    UnpackRecord *recs = NULL;
    char dest_root[160];
    unsigned long i;
    unsigned long done_raw = 0UL;
    int last_pct = -1;

    dos_init_handles();

    if (argc < 3 || argv == NULL || argv[1] == NULL || argv[2] == NULL ||
        argv[1][0] == '\0' || argv[2][0] == '\0') {
        dos_puts("KLUTECH-DiskPack Entpacker (Autor: Otacon86, Open Source) v0.2701\r\n");
        dos_puts("Nutzung: KDPACK.EXE <Startdatei .000> <Zielordner>\r\n");
        dos_puts("Hinweis: ESC bricht ab und schreibt C:\\DEBUG.TXT\r\n");
        return 1;
    }

    normalize_dest_root(dest_root, sizeof(dest_root), argv[2]);
    if (dest_root[0] == '\0') {
        dos_puts("Fehler: Ungueltiger Zielordner.\r\n");
        return 1;
    }

    if (!cr_init(&cr, argv[1])) {
        dos_puts("Fehler: Ungueltiger Startpfad.\r\n");
        return 1;
    }

    cr.chunk_size = KDP_CHUNK_1440K;
    {
        char path[160];
        build_chunk_filename(cr.base_prefix, 0UL, path, sizeof(path));
        cr.fp = dos_fopen((const char far *)path, 0);
        if (cr.fp < 0) {
            dos_puts("Fehler: Konnte ersten Chunk nicht oeffnen: ");
            dos_puts(path);
            dos_puts("\r\n");
            cr_close(&cr);
            return 1;
        }
        cr.chunk_index = 0UL;
        cr.chunk_offset = 0UL;
    }

    if (cr_read_bytes(&cr, (unsigned char far *)&hdr, sizeof(hdr)) != sizeof(hdr)) {
        dos_puts("Fehler: Konnte Header nicht vollstaendig lesen.\r\n");
        cr_close(&cr);
        return 1;
    }

    if (memcmp(hdr.magic, KDP_MAGIC, 4) != 0 ||
        (hdr.version != (uint16_t)KDP_VERSION && hdr.version != 2U)) {
        dos_puts("Fehler: Ungueltiges KDP-Format oder falsche Version.\r\n");
        cr_close(&cr);
        return 1;
    }

    if (hdr.mode != (uint16_t)KDP_MODE_RAW && hdr.mode != (uint16_t)KDP_MODE_COMPRESSED) {
        dos_puts("Fehler: Unbekannter Archiv-Modus (");
        dos_putu((unsigned int)hdr.mode);
        dos_puts(").\r\n");
        cr_close(&cr);
        return 1;
    }

    dos_puts("Archiv-Modus: ");
    dos_puts((hdr.mode == (uint16_t)KDP_MODE_COMPRESSED) ? "Datenkompression (KDP-LZSS)" : "RAW (unkomprimiert)");
    dos_puts("\r\n");

    if (hdr.chunk_size >= 4096UL) {
        cr.chunk_size = hdr.chunk_size;
    }

    if (hdr.entry_count > 0UL) {
        unsigned long max_recs_16 = safe_div32(60000UL, (unsigned long)sizeof(UnpackRecord));
        if (hdr.entry_count > max_recs_16) {
            dos_puts("Fehler: Zu viele Eintraege fuer 16-Bit DOS-Speicher (max. ");
            dos_putu(max_recs_16);
            dos_puts(").\r\n");
            cr_close(&cr);
            return 1;
        }
        recs = (UnpackRecord *)calloc((size_t)hdr.entry_count, sizeof(UnpackRecord));
        if (recs == NULL) {
            dos_puts("Fehler: Nicht genug DOS-Speicher fuer ");
            dos_putu((unsigned long)hdr.entry_count);
            dos_puts(" Eintraege.\r\n");
            cr_close(&cr);
            return 1;
        }
    }

    ensure_dirs_for_path(dest_root, "", 1);
    kdp_progress_dos("Entpacken", 0UL, (unsigned long)hdr.total_size, &last_pct);

    for (i = 0UL; i < (unsigned long)hdr.entry_count; i++) {
        kdp_entry_t ent;

        if (dos_check_esc()) {
            abort_with_esc_debug("entry_loop", dest_root, i, cr.chunk_offset, done_raw);
            if (recs) free(recs);
            cr_close(&cr);
            return 1;
        }

        if (cr_read_bytes(&cr, (unsigned char far *)&ent, sizeof(ent)) != sizeof(ent)) {
            dos_puts("\r\nFehler: Eintrag ");
            dos_putu(i);
            dos_puts(" unvollstaendig.\r\n");
            if (recs) free(recs);
            cr_close(&cr);
            return 1;
        }

        ent.name[KDP_MAX_PATH_83 - 1] = '\0';
        path_copy(recs[i].rel_path, sizeof(recs[i].rel_path), ent.name);
        recs[i].file_size = ent.data_size;
        recs[i].file_crc = ent.crc32;
        recs[i].flags = ent.flags;

        if (ent.flags & KDP_FLAG_DIR) {
            ensure_dirs_for_path(dest_root, ent.name, 1);
        } else {
            char out_path[196];
            int out_fp;
            unsigned long rem_file = (unsigned long)ent.data_size;

            ensure_dirs_for_path(dest_root, ent.name, 0);
            path_combine(out_path, sizeof(out_path), dest_root, ent.name);
            out_fp = dos_fcreate((const char far *)out_path);
            if (out_fp < 0) {
                dos_puts("\r\nFehler: Kann Zieldatei nicht anlegen: ");
                dos_puts(out_path);
                dos_puts("\r\n");
                if (recs) free(recs);
                cr_close(&cr);
                return 1;
            }

            if (hdr.mode == (uint16_t)KDP_MODE_COMPRESSED) {
                while (rem_file > 0UL) {
                    kdp_comp_block_t blk;
                    if (dos_check_esc()) {
                        abort_with_esc_debug("compressed_loop", ent.name, i, rem_file, done_raw);
                        dos_fclose(out_fp);
                        if (recs) free(recs);
                        cr_close(&cr);
                        return 1;
                    }
                    if (cr_read_bytes(&cr, (unsigned char far *)&blk, sizeof(blk)) != sizeof(blk)) {
                        dos_puts("\r\nFehler: Unerwartetes Ende beim Block-Header von ");
                        dos_puts(ent.name);
                        dos_puts("\r\n");
                        dos_fclose(out_fp);
                        if (recs) free(recs);
                        cr_close(&cr);
                        return 1;
                    }
                    if (blk.raw_len == 0U || blk.raw_len > KDP_COMP_BLOCK_SIZE ||
                        (unsigned long)blk.raw_len > rem_file ||
                        blk.comp_len == 0U || blk.comp_len > blk.raw_len) {
                        dos_puts("\r\nFehler: Ungueltiger Kompressionsblock bei ");
                        dos_puts(ent.name);
                        dos_puts("\r\n");
                        dos_fclose(out_fp);
                        if (recs) free(recs);
                        cr_close(&cr);
                        return 1;
                    }
                    if (cr_read_bytes(&cr, kdp_io_buf, (size_t)blk.comp_len) != (size_t)blk.comp_len) {
                        dos_puts("\r\nFehler: Unerwartetes Ende bei Kompressionsdaten von ");
                        dos_puts(ent.name);
                        dos_puts("\r\n");
                        dos_fclose(out_fp);
                        if (recs) free(recs);
                        cr_close(&cr);
                        return 1;
                    }
                    if (blk.comp_len == blk.raw_len) {
                        if (dos_fwrite(out_fp, kdp_io_buf, (unsigned)blk.raw_len) != (int)blk.raw_len) {
                            dos_puts("\r\nFehler: Schreibfehler bei ");
                            dos_puts(ent.name);
                            dos_puts("\r\n");
                            dos_fclose(out_fp);
                            if (recs) free(recs);
                            cr_close(&cr);
                            return 1;
                        }
                    } else {
                        if (!kdp_comp_decompress_block(kdp_io_buf, blk.comp_len, kdp_decomp_buf, blk.raw_len)) {
                            dos_puts("\r\nFehler: Dekompression fehlgeschlagen bei ");
                            dos_puts(ent.name);
                            dos_puts("\r\n");
                            dos_fclose(out_fp);
                            if (recs) free(recs);
                            cr_close(&cr);
                            return 1;
                        }
                        if (dos_fwrite(out_fp, kdp_decomp_buf, (unsigned)blk.raw_len) != (int)blk.raw_len) {
                            dos_puts("\r\nFehler: Schreibfehler bei ");
                            dos_puts(ent.name);
                            dos_puts("\r\n");
                            dos_fclose(out_fp);
                            if (recs) free(recs);
                            cr_close(&cr);
                            return 1;
                        }
                    }
                    rem_file -= (unsigned long)blk.raw_len;
                    done_raw += (unsigned long)blk.raw_len;
                    kdp_progress_dos("Entpacken", done_raw, (unsigned long)hdr.total_size, &last_pct);
                }
            } else {
                while (rem_file > 0UL) {
                    size_t want = sizeof(kdp_io_buf);
                    size_t got;
                    if (dos_check_esc()) {
                        abort_with_esc_debug("raw_loop", ent.name, i, rem_file, done_raw);
                        dos_fclose(out_fp);
                        if (recs) free(recs);
                        cr_close(&cr);
                        return 1;
                    }
                    if ((unsigned long)want > rem_file) {
                        want = (size_t)rem_file;
                    }
                    got = cr_read_bytes(&cr, kdp_io_buf, want);
                    if (got == 0) {
                        dos_puts("\r\nFehler: Unerwartetes Ende beim Lesen von ");
                        dos_puts(ent.name);
                        dos_puts("\r\n");
                        dos_fclose(out_fp);
                        if (recs) free(recs);
                        cr_close(&cr);
                        return 1;
                    }
                    if (dos_fwrite(out_fp, kdp_io_buf, (unsigned)got) != (int)got) {
                        dos_puts("\r\nFehler: Schreibfehler bei ");
                        dos_puts(ent.name);
                        dos_puts("\r\n");
                        dos_fclose(out_fp);
                        if (recs) free(recs);
                        cr_close(&cr);
                        return 1;
                    }
                    rem_file -= (unsigned long)got;
                    done_raw += (unsigned long)got;
                    kdp_progress_dos("Entpacken", done_raw, (unsigned long)hdr.total_size, &last_pct);
                }
            }
            dos_fclose(out_fp);
        }
    }

    cr_close(&cr);
    kdp_progress_dos("Entpacken", done_raw, (unsigned long)hdr.total_size, &last_pct);

    {
        int verify_ok = verify_unpacked_data(dest_root, recs, (unsigned long)hdr.entry_count, (uint32_t)hdr.total_crc);
        if (recs) free(recs);
        dos_puts("Fertig.\r\n");
        return verify_ok ? 0 : 1;
    }
}