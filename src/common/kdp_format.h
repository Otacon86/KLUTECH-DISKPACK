#ifndef KDP_FORMAT_H
#define KDP_FORMAT_H

#include <stdint.h>

#define KDP_MAGIC           "KDP1"
#define KDP_VERSION         2701U
#define KDP_MODE_RAW        0U
#define KDP_MODE_COMPRESSED 1U

#define KDP_CHUNK_720K      716800UL  /* 720 KB mit Puffer fuer FAT12 */
#define KDP_CHUNK_1200K     1200128UL /* 1.2 MB mit Puffer fuer FAT12 */
#define KDP_CHUNK_1440K     1433600UL /* 1.44 MB mit Puffer fuer FAT12 */
#define KDP_IO_BUF_SIZE     4096U
#define KDP_COMP_BLOCK_SIZE 4096U
#define KDP_MAX_PATH_83     108

#define KDP_FLAG_DIR        0x0001U

#if defined(_MSC_VER) || defined(__WATCOMC__) || defined(__GNUC__)
#pragma pack(push, 1)
#endif

typedef struct {
    char     magic[4];
    uint16_t version;
    uint16_t mode;        /* 0 = RAW, 1 = Komprimiert */
    uint32_t chunk_size;
    uint32_t total_size;  /* Unkomprimierte Gesamtnutzdaten */
    uint32_t total_crc;   /* CRC32 ueber unkomprimierte Nutzdaten */
    uint32_t entry_count;
} kdp_header_t;

typedef struct {
    uint32_t crc32;       /* CRC32 der unkomprimierten Datei */
    uint16_t flags;
    uint16_t name_len;
    char     name[KDP_MAX_PATH_83];
    uint32_t data_size;   /* Unkomprimierte Dateigroesse */
} kdp_entry_t;

typedef struct {
    uint16_t raw_len;     /* Unkomprimierte Blockgroesse (1..4096) */
    uint16_t comp_len;    /* Gespeicherte Blockgroesse (comp_len == raw_len => unkomprimiert) */
} kdp_comp_block_t;

#if defined(_MSC_VER) || defined(__WATCOMC__) || defined(__GNUC__)
#pragma pack(pop)
#endif

#endif

