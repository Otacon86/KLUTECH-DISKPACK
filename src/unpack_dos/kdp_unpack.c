#include "crc32.h"
#include "kdp_format.h"
#include "kdp_comp.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>

static unsigned char kdp_io_buf[KDP_IO_BUF_SIZE];
static unsigned char kdp_decomp_buf[KDP_COMP_BLOCK_SIZE];

#if defined(_MSC_VER) || defined(__WATCOMC__) || defined(__MINGW32__)
#include <direct.h>
#define kdp_mkdir(p) _mkdir(p)
#else
#include <sys/stat.h>
#define kdp_mkdir(p) mkdir(p, 0755)
#endif

typedef struct {
    char     rel_path[KDP_MAX_PATH_83];
    uint32_t file_size;
    uint32_t file_crc;
    uint16_t flags;
} UnpackRecord;

typedef struct {
    char          base_prefix[128];
    uint32_t      chunk_size;
    unsigned long chunk_index;
    unsigned long chunk_offset;
    FILE         *fp;
} ChunkReader;

static void kdp_progress_dos(const char *label, unsigned long done, unsigned long total, int *last_pct) {
    unsigned long pct = 0UL;
    unsigned long filled = 0UL;
    unsigned long i;

    if (total > 0UL) {
        if (done >= total) {
            pct = 100UL;
        } else if (done <= 42949672UL) {
            pct = (done * 100UL) / total;
        } else {
            unsigned long d_kb = done / 1024UL;
            unsigned long t_kb = total / 1024UL;
            pct = (t_kb > 0UL) ? ((d_kb * 100UL) / t_kb) : 100UL;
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

    filled = (pct * 30UL) / 100UL;
    printf("\r%s: [", label);
    for (i = 0UL; i < 30UL; i++) {
        putchar(i < filled ? '#' : '-');
    }
    printf("] %3lu%%", pct);
    fflush(stdout);
}

static void build_chunk_filename(const char *prefix, unsigned long idx, char *out, size_t cap) {
    char ext[8];
    unsigned long n = idx % 1000UL;
    sprintf(ext, ".%03lu", n);
    if (strlen(prefix) + strlen(ext) < cap) {
        sprintf(out, "%s%s", prefix, ext);
    } else {
        out[0] = '\0';
    }
}

static int open_specific_chunk(ChunkReader *cr, unsigned long idx, int allow_prompt) {
    char path[160];

    if (cr->fp != NULL) {
        fclose(cr->fp);
        cr->fp = NULL;
    }

    build_chunk_filename(cr->base_prefix, idx, path, sizeof(path));
    if (path[0] == '\0') {
        printf("\nFehler: Pfad zu lang fuer Teil %lu.\n", idx);
        return 0;
    }

    for (;;) {
        cr->fp = fopen(path, "rb");
        if (cr->fp != NULL) {
            cr->chunk_index = idx;
            cr->chunk_offset = 0UL;
            return 1;
        }

        if (!allow_prompt) {
            printf("\nFehler: Kann Teil-Datei nicht oeffnen: %s\n", path);
            return 0;
        }

        printf("\nBenoetige Teil %s. Bitte Diskette einlegen und ENTER druecken (oder Q fuer Abbruch): ", path);
        fflush(stdout);
        {
            char line[64];
            if (fgets(line, sizeof(line), stdin) == NULL) {
                return 0;
            }
            if (line[0] == 'q' || line[0] == 'Q') {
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
    len = strlen(first_chunk_path);
    if (len == 0 || len >= sizeof(cr->base_prefix)) {
        return 0;
    }

    slash1 = strrchr(first_chunk_path, '\\');
    slash2 = strrchr(first_chunk_path, '/');
    last_sep = (slash1 > slash2) ? slash1 : slash2;
    dot = strrchr(first_chunk_path, '.');
    if (dot != NULL && dot > first_chunk_path && (last_sep == NULL || dot > last_sep)) {
        size_t prefix_len = (size_t)(dot - first_chunk_path);
        if (prefix_len >= sizeof(cr->base_prefix)) {
            return 0;
        }
        memcpy(cr->base_prefix, first_chunk_path, prefix_len);
        cr->base_prefix[prefix_len] = '\0';
    } else {
        strcpy(cr->base_prefix, first_chunk_path);
    }

    cr->chunk_size = KDP_CHUNK_1440K;
    return open_specific_chunk(cr, 0UL, 0);
}

static void cr_close(ChunkReader *cr) {
    if (cr->fp != NULL) {
        fclose(cr->fp);
        cr->fp = NULL;
    }
}

static size_t cr_read_bytes(ChunkReader *cr, unsigned char *dst, size_t len) {
    size_t total_read = 0;

    while (total_read < len) {
        unsigned long avail_in_chunk;
        unsigned long rem_req;
        size_t want;
        size_t got;

        if (cr->fp == NULL || cr->chunk_offset >= cr->chunk_size) {
            if (!open_specific_chunk(cr, cr->chunk_index + 1UL, 1)) {
                break;
            }
        }

        avail_in_chunk = cr->chunk_size - cr->chunk_offset;
        rem_req = (unsigned long)(len - total_read);
        if (rem_req > (unsigned long)KDP_IO_BUF_SIZE) {
            rem_req = (unsigned long)KDP_IO_BUF_SIZE;
        }
        if (rem_req > avail_in_chunk) {
            rem_req = avail_in_chunk;
        }
        want = (size_t)rem_req;
        if (want == 0) {
            if (!open_specific_chunk(cr, cr->chunk_index + 1UL, 1)) {
                break;
            }
            continue;
        }

        got = fread(dst + total_read, 1, want, cr->fp);
        if (got == 0) {
            if (!open_specific_chunk(cr, cr->chunk_index + 1UL, 1)) {
                break;
            }
            continue;
        }

        cr->chunk_offset += (unsigned long)got;
        total_read += got;
    }

    return total_read;
}

static int ensure_dirs_for_path(const char *dest_root, const char *rel_path, int is_dir_itself) {
    char full[196];
    char tmp[196];
    size_t i, len;

    if (dest_root[0] != '\0') {
        size_t rlen = strlen(dest_root);
        if (dest_root[rlen - 1] == '\\' || dest_root[rlen - 1] == '/') {
            sprintf(full, "%s%s", dest_root, rel_path);
        } else {
            sprintf(full, "%s\\%s", dest_root, rel_path);
        }
    } else {
        strcpy(full, rel_path);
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
            if (!(i == 2 && tmp[1] == ':')) {
                if (tmp[0] != '\0' && !(i == 1 && tmp[1] == ':')) {
                    kdp_mkdir(tmp);
                }
            }
        }
    }

    if (is_dir_itself && len > 0) {
        if (!(len == 3 && full[1] == ':' && full[2] == '\\')) {
            kdp_mkdir(full);
        }
    }

    return 1;
}

static void build_dest_file_path(const char *dest_root, const char *rel_path, char *out, size_t cap) {
    size_t rlen = strlen(dest_root);
    if (rlen > 0 && (dest_root[rlen - 1] == '\\' || dest_root[rlen - 1] == '/')) {
        sprintf(out, "%s%s", dest_root, rel_path);
    } else {
        sprintf(out, "%s\\%s", dest_root, rel_path);
    }
    (void)cap;
}

static int verify_unpacked_data(const char *dest_root, const UnpackRecord *recs,
                                unsigned long rec_count, uint32_t expected_total_crc) {
    unsigned long i;
    uint32_t running_total_crc = kdp_crc32_init();
    int all_ok = 1;

    printf("\nPruefe entpackte Daten (CRC32)...\n");

    for (i = 0UL; i < rec_count; i++) {
        char fpath[196];
        FILE *fp;
        uint32_t fcrc;
        unsigned long bytes_read = 0UL;
        size_t n;

        if (recs[i].flags & KDP_FLAG_DIR) {
            continue;
        }

        build_dest_file_path(dest_root, recs[i].rel_path, fpath, sizeof(fpath));
        fp = fopen(fpath, "rb");
        if (fp == NULL) {
            printf("FEHLER: Datei fehlt beim Pruefen: %s\n", fpath);
            all_ok = 0;
            continue;
        }

        fcrc = kdp_crc32_init();
        while ((n = fread(kdp_io_buf, 1, sizeof(kdp_io_buf), fp)) > 0) {
            fcrc = kdp_crc32_update(fcrc, kdp_io_buf, n);
            running_total_crc = kdp_crc32_update(running_total_crc, kdp_io_buf, n);
            bytes_read += (unsigned long)n;
        }
        fclose(fp);
        fcrc = kdp_crc32_final(fcrc);

        if (bytes_read != (unsigned long)recs[i].file_size) {
            printf("FEHLER: Groesse weicht ab bei %s (ist %lu, soll %lu)\n",
                   recs[i].rel_path, bytes_read, (unsigned long)recs[i].file_size);
            all_ok = 0;
        } else if (fcrc != recs[i].file_crc) {
            printf("FEHLER: CRC32 falsch bei %s (ist %08lX, soll %08lX)\n",
                   recs[i].rel_path, (unsigned long)fcrc, (unsigned long)recs[i].file_crc);
            all_ok = 0;
        }
    }

    running_total_crc = kdp_crc32_final(running_total_crc);
    if (running_total_crc != expected_total_crc) {
        printf("FEHLER: Gesamt-CRC32 stimmt nicht (ist %08lX, soll %08lX)\n",
               (unsigned long)running_total_crc, (unsigned long)expected_total_crc);
        all_ok = 0;
    }

    if (all_ok) {
        printf("OK: Alle Dateien und CRC32-Pruefsummen stimmen (%08lX).\n",
               (unsigned long)expected_total_crc);
        return 1;
    }

    printf("WARNUNG: Pruefung fehlgeschlagen! Daten koennen beschaedigt sein.\n");
    return 0;
}

int main(int argc, char **argv) {
    ChunkReader cr;
    kdp_header_t hdr;
    UnpackRecord *recs = NULL;
    unsigned long i;
    unsigned long done_raw = 0UL;
    int last_pct = -1;

    if (argc < 3) {
        printf("KLUTECH-DiskPack MS-DOS 6.00 Entpacker (Autor: Otacon86, Open Source) v0.2701\n");
        printf("Nutzung: KDPACK.EXE <Startdatei .000> <Zielordner>\n");
        printf("Beispiel: KDPACK.EXE A:\\PAKET1.000 C:\\PAKET1\n");
        return 1;
    }

    if (!cr_init(&cr, argv[1])) {
        return 1;
    }

    if (cr_read_bytes(&cr, (unsigned char *)&hdr, sizeof(hdr)) != sizeof(hdr)) {
        printf("Fehler: Konnte Header nicht vollstaendig lesen.\n");
        cr_close(&cr);
        return 1;
    }

    if (memcmp(hdr.magic, KDP_MAGIC, 4) != 0 || (hdr.version != (uint16_t)KDP_VERSION && hdr.version != 2U)) {
        printf("Fehler: Ungueltiges KDP-Format oder falsche Version.\n");
        cr_close(&cr);
        return 1;
    }

    if (hdr.mode != (uint16_t)KDP_MODE_RAW && hdr.mode != (uint16_t)KDP_MODE_COMPRESSED) {
        printf("Fehler: Unbekannter Archiv-Modus (%u).\n", (unsigned int)hdr.mode);
        cr_close(&cr);
        return 1;
    }

    printf("Archiv-Modus: %s\n",
           (hdr.mode == (uint16_t)KDP_MODE_COMPRESSED) ? "Datenkompression (KDP-LZSS)" : "RAW (unkomprimiert)");

    if (hdr.chunk_size >= 4096UL) {
        cr.chunk_size = hdr.chunk_size;
    }

    if (hdr.entry_count > 0UL) {
        recs = (UnpackRecord *)calloc((size_t)hdr.entry_count, sizeof(UnpackRecord));
        if (recs == NULL) {
            printf("Fehler: Nicht genug DOS-Speicher fuer %lu Eintraege.\n", (unsigned long)hdr.entry_count);
            cr_close(&cr);
            return 1;
        }
    }

    ensure_dirs_for_path(argv[2], "", 1);

    for (i = 0UL; i < (unsigned long)hdr.entry_count; i++) {
        kdp_entry_t ent;
        if (cr_read_bytes(&cr, (unsigned char *)&ent, sizeof(ent)) != sizeof(ent)) {
            printf("\nFehler: Eintrag %lu unvollstaendig.\n", i);
            if (recs) free(recs);
            cr_close(&cr);
            return 1;
        }

        ent.name[KDP_MAX_PATH_83 - 1] = '\0';
        strcpy(recs[i].rel_path, ent.name);
        recs[i].file_size = ent.data_size;
        recs[i].file_crc = ent.crc32;
        recs[i].flags = ent.flags;

        if (ent.flags & KDP_FLAG_DIR) {
            ensure_dirs_for_path(argv[2], ent.name, 1);
        } else {
            char out_path[196];
            FILE *out_fp;
            unsigned long rem_file = (unsigned long)ent.data_size;

            ensure_dirs_for_path(argv[2], ent.name, 0);
            build_dest_file_path(argv[2], ent.name, out_path, sizeof(out_path));
            out_fp = fopen(out_path, "wb");
            if (out_fp == NULL) {
                printf("\nFehler: Kann Zieldatei nicht anlegen: %s\n", out_path);
                if (recs) free(recs);
                cr_close(&cr);
                return 1;
            }

            if (hdr.mode == (uint16_t)KDP_MODE_COMPRESSED) {
                while (rem_file > 0UL) {
                    kdp_comp_block_t blk;
                    if (cr_read_bytes(&cr, (unsigned char *)&blk, sizeof(blk)) != sizeof(blk)) {
                        printf("\nFehler: Unerwartetes Ende beim Block-Header von %s\n", ent.name);
                        fclose(out_fp);
                        if (recs) free(recs);
                        cr_close(&cr);
                        return 1;
                    }
                    if (blk.raw_len == 0U || blk.raw_len > KDP_COMP_BLOCK_SIZE ||
                        (unsigned long)blk.raw_len > rem_file ||
                        blk.comp_len == 0U || blk.comp_len > blk.raw_len) {
                        printf("\nFehler: Ungueltiger Kompressionsblock bei %s\n", ent.name);
                        fclose(out_fp);
                        if (recs) free(recs);
                        cr_close(&cr);
                        return 1;
                    }
                    if (cr_read_bytes(&cr, kdp_io_buf, (size_t)blk.comp_len) != (size_t)blk.comp_len) {
                        printf("\nFehler: Unerwartetes Ende bei Kompressionsdaten von %s\n", ent.name);
                        fclose(out_fp);
                        if (recs) free(recs);
                        cr_close(&cr);
                        return 1;
                    }
                    if (blk.comp_len == blk.raw_len) {
                        if (fwrite(kdp_io_buf, 1, (size_t)blk.raw_len, out_fp) != (size_t)blk.raw_len) {
                            printf("\nFehler: Schreibfehler bei %s\n", ent.name);
                            fclose(out_fp);
                            if (recs) free(recs);
                            cr_close(&cr);
                            return 1;
                        }
                    } else {
                        if (!kdp_comp_decompress_block(kdp_io_buf, blk.comp_len, kdp_decomp_buf, blk.raw_len)) {
                            printf("\nFehler: Dekompression fehlgeschlagen bei %s\n", ent.name);
                            fclose(out_fp);
                            if (recs) free(recs);
                            cr_close(&cr);
                            return 1;
                        }
                        if (fwrite(kdp_decomp_buf, 1, (size_t)blk.raw_len, out_fp) != (size_t)blk.raw_len) {
                            printf("\nFehler: Schreibfehler bei %s\n", ent.name);
                            fclose(out_fp);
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
                    if ((unsigned long)want > rem_file) {
                        want = (size_t)rem_file;
                    }
                    got = cr_read_bytes(&cr, kdp_io_buf, want);
                    if (got == 0) {
                        printf("\nFehler: Unerwartetes Ende beim Lesen von %s\n", ent.name);
                        fclose(out_fp);
                        if (recs) free(recs);
                        cr_close(&cr);
                        return 1;
                    }
                    if (fwrite(kdp_io_buf, 1, got, out_fp) != got) {
                        printf("\nFehler: Schreibfehler bei %s\n", ent.name);
                        fclose(out_fp);
                        if (recs) free(recs);
                        cr_close(&cr);
                        return 1;
                    }
                    rem_file -= (unsigned long)got;
                    done_raw += (unsigned long)got;
                    kdp_progress_dos("Entpacken", done_raw, (unsigned long)hdr.total_size, &last_pct);
                }
            }
            fclose(out_fp);
        }
    }

    cr_close(&cr);
    kdp_progress_dos("Entpacken", done_raw, (unsigned long)hdr.total_size, &last_pct);

    {
        int verify_ok = verify_unpacked_data(argv[2], recs, (unsigned long)hdr.entry_count, (uint32_t)hdr.total_crc);
        if (recs) free(recs);
        printf("\nFertig.\n");
        return verify_ok ? 0 : 1;
    }


}
