#ifndef PLAYER_H
#define PLAYER_H

#include <stdint.h>

/* Nur definieren, falls <mint/ostruct.h> noch nicht eingebunden wurde */
#ifndef MX_STRAM
#define MX_STRAM      0
#define MX_TTRAM      1
#define MX_PREFSTRAM  2
#define MX_PREFTTRAM  3
#endif

#define PLAYER_VERSION "1.0.0"
#define PLAYER_BUILD   __DATE__

#define RINGBUF_SIZE        65536L
#define RINGBUF_MASK        (RINGBUF_SIZE - 1)
#define READ_CHUNK          16384L

#define DMA_SAMPLES_PER_BUF 4578L   /* 14 Frames à 327 Paare (~365 ms @ 12.517 Hz) */
#define DMA_BUF_BYTES       (DMA_SAMPLES_PER_BUF * 2) /* 9156 Bytes */

/* =========================================================================
 * MP3 Frame Header & Side Information (MPEG-1 Layer III)
 * ========================================================================= */
typedef struct {
    int      valid;          /* 1 = gültiger MPEG-1 Layer III Header */
    int      bitrate_kbps;   /* z. B. 128, 192, 256, 320 */
    int      sample_rate;    /* z. B. 44100, 48000, 32000 */
    int      padding;        /* 0 oder 1 Byte */
    int      channels;       /* 1 = Mono, 2 = Stereo / Joint Stereo */
    int      mode;           /* 0=Stereo, 1=Joint Stereo, 2=Dual, 3=Mono */
    int      mode_ext;       /* Joint-Stereo Flags (Bit 0: Intensity, Bit 1: MS-Stereo) */
    int      has_crc;        /* 1 = 16-Bit CRC nach Header vorhanden */
    uint32_t frame_bytes;    /* Exakte Gesamtgröße dieses Frames in Bytes */
    uint32_t header_bytes;   /* 4 Bytes Header (+ 2 Bytes falls CRC) */
} Mp3FrameHeader;

typedef struct {
    uint32_t part2_3_length;     /* Anzahl Bits für Scalefactors + Huffman-Daten */
    uint32_t big_values;         /* Anzahl der Frequenzpaare im Big-Values-Bereich */
    uint32_t global_gain;        /* Basis-Verstärkung (8 Bit) */
    uint32_t scalefac_compress;  /* Index für Bitlängen der Scalefactors */
    int      win_switch_flag;    /* 1 = Wechsel auf Short/Start/Stop-Blocks */
    int      block_type;         /* 0=Normal, 1=Start, 2=Short (3x12), 3=Stop */
    int      mixed_block_flag;   /* 1 = Untere Bänder Long, obere Short */
    uint32_t table_select[3];    /* Huffman-Tabellen-IDs für die 3 Regionen */
    uint32_t subblock_gain[3];   /* Verstärkung für die 3 Short-Windows */
    uint32_t region0_count;      /* Grenze Region 0 -> 1 */
    uint32_t region1_count;      /* Grenze Region 1 -> 2 */
    int      preflag;            /* Hochton-Anhebung (Pre-Emphasis) */
    int      scalefac_scale;     /* Schrittweite der Skalierungsfaktoren (0.5 oder 1.0) */
    int      count1table_select; /* Huffman-Tabelle für Quadrupel (0 oder 1) */
} Mp3GranuleInfo;

typedef struct {
    uint32_t       main_data_begin; /* Rückwärts-Offset ins Bit-Reservoir (9 Bit, in Bytes) */
    uint32_t       scfsi[2][4];     /* ScaleFactor Selection Info (Wiederverwendung Gr1) */
    Mp3GranuleInfo gr[2][2];        /* [granule 0..1][channel 0..1] */
    uint32_t       side_info_bits;  /* Exakte Bitlänge der Side-Info (136 Mono / 256 Stereo) */
} Mp3SideInfo;

/* mp3_parse.c */
int mp3_parse_header(const uint8_t *hdr_bytes, Mp3FrameHeader *hdr);
int mp3_parse_side_info(const uint8_t *side_bytes, const Mp3FrameHeader *hdr, Mp3SideInfo *si);

extern volatile uint8_t *next_fill_buf;
extern volatile int32_t buffer_empty_flag;

void setup_cpu_caches(void);
void sync_dma_buffer(void);
void audio_set_25khz(int enable_25k);

void audio_start(uint8_t *buf_a, uint8_t *buf_b, uint32_t size);
void audio_stop(void);

void     convert_16_to_8_dither(const int16_t *src, uint8_t *dst, int32_t pairs_minus1, uint32_t *seed);
uint32_t bitreader_read(const uint8_t *buf, uint32_t *bit_pos, int num_bits);
uint32_t bitreader_peek(const uint8_t *buf, uint32_t bit_pos, int num_bits);
uint8_t *audio_get_free_buffer(void);

void resample_and_dither_mono(const int32_t *src_mad,
                              uint8_t       *dst_dma,
                              int32_t        out_pairs_minus1,
                              uint32_t       step_16_16,
                              uint32_t      *dither_seed);

void resample_and_dither_stereo(const int32_t *src_left,
                                const int32_t *src_right,
                                uint8_t       *dst_dma,
                                int32_t        out_pairs_minus1,
                                uint32_t       step_16_16,
                                uint32_t      *dither_seed);



/* =========================================================================
 * Huffman-Dekodierung & Festkomma-Dequantisierung (huffman.c)
 * ========================================================================= */
typedef struct {
    uint8_t scalefac_l[2][2][22];    /* [gr][ch][sfb 0..21] Long-Block Scalefactors */
    uint8_t scalefac_s[2][2][13][3]; /* [gr][ch][sfb 0..12][window 0..2] Short-Blocks */
    int32_t pow43_lut[8208];         /* Vorberechnetes x^(4/3) in 16.16 Fixed-Point */
    int32_t gain_lut[512];           /* Vorberechnetes 2^(-gain/4) in 16.16 Fixed-Point */
} Mp3HuffmanState;

/* huffman.c */
void mp3_init_dequant_tables(Mp3HuffmanState *hs);
void mp3_decode_granule(const uint8_t        *bitstream,
                        uint32_t             *bit_pos,
                        const Mp3FrameHeader *hdr,
                        const Mp3SideInfo    *si,
                        Mp3HuffmanState      *hs,
                        int                   gr,
                        int                   ch,
                        int32_t               freq_out[32][18]);


#endif /* PLAYER_H */