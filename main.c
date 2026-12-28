#include <mint/osbind.h>
#include <mint/mintbind.h>
#include <mint/cookie.h>
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include <mad.h>

#include "player.h"
#include "id3.h"
#include "playlist.h"

extern unsigned int mad_max_subbands;
extern unsigned int mad_stereo_mode;

static int is_25khz = 0;

static void boost_mint_priority(void)
{
    long cookie_val = 0;
    if (Getcookie(0x4D694E54L, &cookie_val) == 0)
    {
        Prenice(Pgetpid(), -15);
    }
}

long _stksize = 32768L;

typedef struct
{
    uint8_t *data;
    uint32_t read_pos;
    uint32_t write_pos;
    int16_t file_handle;
    int eof_reached;
} DiskRingBuffer;

typedef struct
{
    struct mad_stream stream;
    struct mad_frame frame;
    struct mad_synth synth;
    enum mad_mode orig_mode;
    mad_timer_t elapsed_time;
    uint8_t mad_buf[16384];
    uint32_t mad_buf_len;
    uint32_t dither_seed;
} Mp3DecoderState;

static long sup_get_hz200(void)
{
    return *(volatile long *)0x4baL;
}

static inline uint32_t ringbuf_available(const DiskRingBuffer *rb)
{
    return (rb->write_pos - rb->read_pos) & RINGBUF_MASK;
}

static void ringbuf_refill_if_needed(DiskRingBuffer *rb)
{
    if (rb->eof_reached)
        return;

    uint32_t free_space = RINGBUF_SIZE - 1 - ringbuf_available(rb);
    if (free_space < READ_CHUNK)
        return;

    uint32_t w_idx = rb->write_pos & RINGBUF_MASK;
    uint32_t contig = RINGBUF_SIZE - w_idx;

    if (contig >= READ_CHUNK)
    {
        long read = Fread(rb->file_handle, READ_CHUNK, &rb->data[w_idx]);
        if (read <= 0)
        {
            rb->eof_reached = 1;
        }
        else
        {
            rb->write_pos = (rb->write_pos + (uint32_t)read) & RINGBUF_MASK;
            sync_dma_buffer();
        }
    }
    else
    {
        long r1 = Fread(rb->file_handle, contig, &rb->data[w_idx]);
        if (r1 > 0)
            rb->write_pos = (rb->write_pos + (uint32_t)r1) & RINGBUF_MASK;
        if (r1 < (long)contig)
        {
            rb->eof_reached = 1;
        }
        else
        {
            long r2 = Fread(rb->file_handle, READ_CHUNK - contig, &rb->data[0]);
            if (r2 <= 0)
                rb->eof_reached = 1;
            else
                rb->write_pos = (rb->write_pos + (uint32_t)r2) & RINGBUF_MASK;
        }
        sync_dma_buffer();
    }
}

static uint32_t ringbuf_read_into(DiskRingBuffer *rb, uint8_t *dst, uint32_t max_len)
{
    uint32_t avail = ringbuf_available(rb);
    if (avail == 0)
        return 0;
    uint32_t to_read = (avail < max_len) ? avail : max_len;

    uint32_t r_idx = rb->read_pos & RINGBUF_MASK;
    uint32_t contig = RINGBUF_SIZE - r_idx;

    if (contig >= to_read)
    {
        memcpy(dst, &rb->data[r_idx], to_read);
    }
    else
    {
        memcpy(dst, &rb->data[r_idx], contig);
        memcpy(dst + contig, &rb->data[0], to_read - contig);
    }
    rb->read_pos = (rb->read_pos + to_read) & RINGBUF_MASK;
    return to_read;
}

/* Prüft ab audio_start_offset mithilfe von scratch_buf (mind. 16 KB), ob ein gültiger MP3-Header vorliegt */
static int is_valid_mp3_stream(int16_t fh, long audio_start_offset, uint8_t *scratch_buf, long scratch_size)
{
    long to_read = (scratch_size > 16384L) ? 16384L : scratch_size;

    (void)Fseek(audio_start_offset, fh, 0);
    long n = Fread(fh, to_read, scratch_buf);
    (void)Fseek(audio_start_offset, fh, 0);

    if (n < 4)
        return 0;

    for (long i = 0; i <= n - 4; ++i)
    {
        if (scratch_buf[i] == 0xFF && (scratch_buf[i + 1] & 0xE0) == 0xE0)
        {
            uint8_t version = (scratch_buf[i + 1] >> 3) & 0x03; /* 1 = reserviert */
            uint8_t layer = (scratch_buf[i + 1] >> 1) & 0x03;   /* 1 = Layer III */
            uint8_t br_idx = (scratch_buf[i + 2] >> 4) & 0x0F;  /* 15 = ungültig */
            uint8_t sr_idx = (scratch_buf[i + 2] >> 2) & 0x03;  /* 3 = reserviert */

            if (version != 1 && layer == 1 && br_idx != 0x0F && sr_idx != 0x03)
            {
                return 1;
            }
        }
    }
    return 0;
}

static int decode_next_mp3_frame(DiskRingBuffer *rb, Mp3DecoderState *dec, uint8_t *dst_dma)
{
    while (1)
    {
        if (dec->stream.buffer == NULL || dec->stream.error == MAD_ERROR_BUFLEN)
        {
            uint32_t remaining = 0;
            if (dec->stream.next_frame != NULL)
            {
                remaining = (uint32_t)(dec->stream.bufend - dec->stream.next_frame);
                memmove(dec->mad_buf, dec->stream.next_frame, remaining);
            }

            if (ringbuf_available(rb) < 16384)
            {
                ringbuf_refill_if_needed(rb);
            }

            uint32_t space = sizeof(dec->mad_buf) - remaining - MAD_BUFFER_GUARD;
            uint32_t added = ringbuf_read_into(rb, dec->mad_buf + remaining, space);

            if (added == 0 && remaining == 0)
                return -1;
            if (added == 0 && rb->eof_reached)
            {
                memset(dec->mad_buf + remaining, 0, MAD_BUFFER_GUARD);
                added = MAD_BUFFER_GUARD;
            }

            dec->mad_buf_len = remaining + added;
            mad_stream_buffer(&dec->stream, dec->mad_buf, dec->mad_buf_len);
            dec->stream.error = MAD_ERROR_NONE;
        }

        if (mad_frame_decode(&dec->frame, &dec->stream) == -1)
        {
            if (MAD_RECOVERABLE(dec->stream.error))
                continue;
            if (dec->stream.error == MAD_ERROR_BUFLEN)
            {
                if (rb->eof_reached)
                    return -1;
                continue;
            }
            return -1;
        }

        dec->orig_mode = dec->frame.header.mode;
        mad_timer_add(&dec->elapsed_time, dec->frame.header.duration);

        if (!mad_stereo_mode)
            dec->frame.header.mode = MAD_MODE_SINGLE_CHANNEL;

        mad_synth_frame(&dec->synth, &dec->frame);
        break;
    }

    int in_samples = dec->synth.pcm.length;
    uint32_t in_rate = dec->synth.pcm.samplerate;
    if (in_samples <= 0 || in_rate == 0)
        return 0;

    uint32_t target_hz = is_25khz ? 25033UL : 12517UL;

    int out_pairs = (int)(((uint32_t)in_samples * target_hz + (in_rate / 2UL)) / in_rate);
    if (out_pairs < 2)
        return 0;

    uint32_t step = (((uint32_t)in_samples - 1UL) << 16) / (uint32_t)out_pairs;

    if (mad_stereo_mode && dec->synth.pcm.channels == 2)
    {
        resample_and_dither_stereo(dec->synth.pcm.samples[0],
                                   dec->synth.pcm.samples[1],
                                   dst_dma,
                                   out_pairs - 1,
                                   step,
                                   &dec->dither_seed);
    }
    else
    {
        resample_and_dither_mono(dec->synth.pcm.samples[0],
                                 dst_dma,
                                 out_pairs - 1,
                                 step,
                                 &dec->dither_seed);
    }

    return out_pairs;
}

static uint32_t fill_dma_buffer_exact(DiskRingBuffer *rb, Mp3DecoderState *dec, uint8_t *dst_dma, int *frames_decoded, int *eof_flag)
{
    uint32_t written = 0;
    int frames = 0;
    uint32_t target_hz = is_25khz ? 25033UL : 12517UL;
    uint32_t max_buf_bytes = is_25khz ? (DMA_BUF_BYTES * 2UL) : DMA_BUF_BYTES;

    while (1)
    {
        uint32_t in_len = (dec->synth.pcm.length > 0) ? (uint32_t)dec->synth.pcm.length : 576UL;
        uint32_t in_rate = (dec->synth.pcm.samplerate > 0) ? dec->synth.pcm.samplerate : 22050UL;
        uint32_t est_bytes = (((in_len * target_hz + (in_rate / 2UL)) / in_rate)) * 2UL;

        if (written + est_bytes > max_buf_bytes)
            break;

        int pairs = decode_next_mp3_frame(rb, dec, dst_dma + written);
        if (pairs < 0)
        {
            if (eof_flag)
                *eof_flag = 1;
            break;
        }
        if (pairs > 0)
        {
            written += (uint32_t)pairs * 2UL;
            frames++;
        }
    }

    if (frames_decoded)
        *frames_decoded = frames;
    return written;
}

static void seek_mp3_seconds(DiskRingBuffer *rb, Mp3DecoderState *dec,
                             long delta_sec, long audio_start_offset, long file_size)
{
    unsigned long bps = dec->frame.header.bitrate / 8UL;
    if (bps == 0)
        bps = 16000UL;

    long disk_pos = Fseek(0L, rb->file_handle, 1);
    uint32_t unconsumed_rb = ringbuf_available(rb);
    uint32_t unconsumed_mad = (dec->stream.next_frame != NULL && dec->stream.bufend >= dec->stream.next_frame)
                                  ? (uint32_t)(dec->stream.bufend - dec->stream.next_frame)
                                  : 0;

    long cur_pos = disk_pos - (long)unconsumed_rb - (long)unconsumed_mad;
    long target_pos = cur_pos + (delta_sec * (long)bps);

    if (target_pos < audio_start_offset)
        target_pos = audio_start_offset;
    if (file_size > 2048L && target_pos > file_size - 2048L)
        target_pos = file_size - 2048L;

    rb->read_pos = 0;
    rb->write_pos = 0;
    rb->eof_reached = 0;
    (void)Fseek(target_pos, rb->file_handle, 0);

    mad_stream_finish(&dec->stream);
    mad_stream_init(&dec->stream);
    mad_stream_options(&dec->stream, MAD_OPTION_HALFSAMPLERATE);
    mad_frame_mute(&dec->frame);
    mad_synth_mute(&dec->synth);

    long cur_sec = mad_timer_count(dec->elapsed_time, MAD_UNITS_SECONDS);
    long new_sec = cur_sec + delta_sec;
    if (new_sec < 0 || target_pos == audio_start_offset)
        new_sec = 0;

    mad_timer_set(&dec->elapsed_time, (unsigned long)new_sec, 0, 1);
}

static void print_usage(void)
{
    (void)Cconws("\033E");
    (void)Cconws("==============================================================\r\n");
    (void)Cconws("  Atari TT030 / 68k Real-Time MP3 Player v" PLAYER_VERSION " (" PLAYER_BUILD ")\r\n");
    (void)Cconws("==============================================================\r\n\r\n");
    (void)Cconws("Usage:   atarimp3.ttp [options] <file.mp3 | *.mp3 | list.m3u>\r\n\r\n");
    (void)Cconws("Options:\r\n");
    (void)Cconws("  -s          Shuffle playlist order\r\n");
    (void)Cconws("  -l          Loop file or playlist continuously\r\n\r\n");
    (void)Cconws("Examples:\r\n");
    (void)Cconws("  atarimp3.ttp song.mp3\r\n");
    (void)Cconws("  atarimp3.ttp -s D:\\MP3\\*.MP3\r\n");
    (void)Cconws("  atarimp3.ttp -l -s favorites.m3u\r\n\r\n");
    (void)Cconws("Playback Controls:\r\n");
    (void)Cconws("  [SPACE]     Pause / Resume\r\n");
    (void)Cconws("  [<-] / [->] Seek backward / forward 10 seconds\r\n");
    (void)Cconws("  [+]  / [-]  Increase / decrease active subbands (bandwidth)\r\n");
    (void)Cconws("  [F]         Toggle DMA output rate (12.5 kHz / 25.0 kHz)\r\n");
    (void)Cconws("  [S]         Toggle channel mode (Mono-Turbo / True Stereo)\r\n");
    (void)Cconws("  [N]  / [P]  Next / previous track in playlist\r\n");
    (void)Cconws("  [ESC]       Quit player\r\n\r\n");
    (void)Cconws("Press any key to exit...");
    (void)Cnecin();
    (void)Cconws("\r\n");
}

int main(int argc, char *argv[])
{
    if (argc < 2 || strcmp(argv[1], "-h") == 0 || strcmp(argv[1], "--help") == 0 || strcmp(argv[1], "/?") == 0)
    {
        print_usage();
        return 0;
    }
    (void)Cursconf(1, 0);
    while (Cconis() != 0)
    {
        (void)Cnecin();
    }
    boost_mint_priority();
    setup_cpu_caches();

    /* Playlist im TT-RAM anlegen und aus argc/argv (inkl. *.mp3 & .m3u) füllen */
    Playlist *pl = (Playlist *)Mxalloc(sizeof(Playlist), MX_PREFTTRAM);
    uint8_t *st_dma_mem = (uint8_t *)Mxalloc(DMA_BUF_BYTES * 4, MX_STRAM | 0x20);
    DiskRingBuffer rb;
    memset(&rb, 0, sizeof(rb));
    rb.data = (uint8_t *)Mxalloc(RINGBUF_SIZE + 4, MX_PREFTTRAM);
    Mp3DecoderState *dec = (Mp3DecoderState *)Mxalloc(sizeof(Mp3DecoderState), MX_PREFTTRAM);
    if (!pl || !st_dma_mem || !rb.data || !dec)
    {
        (void)Cconws("Fehler: Nicht genug ST- oder TT-RAM!\r\n");
        (void)Cnecin();
        return 1;
    }
    playlist_build(pl, argc, argv);
    if (pl->count == 0)
    {
        (void)Cconws("Keine MP3-Dateien gefunden!\r\n");
        (void)Mfree(dec);
        (void)Mfree(rb.data);
        (void)Mfree(st_dma_mem);
        (void)Mfree(pl);
        (void)Cnecin();
        return 1;
    }
    atexit(audio_stop);
    int quit_all = 0;
    pl->current = 0;
    while (pl->current < pl->count && !quit_all)
    {
        const char *filename = pl->paths[pl->current];
        (void)Cconws("\033E");
        char hdr_msg[340];
        sprintf(hdr_msg, "Atari TT030 / 68k Real-Time MP3 Player v%s (%s)%s%s\r\nTrack %d/%d: %s\r\n",
        PLAYER_VERSION, PLAYER_BUILD,
        pl->shuffle ? " [SHUFFLE]" : "",
        pl->loop    ? " [LOOP]"    : "",
        pl->current + 1, pl->count, filename);
        (void)Cconws(hdr_msg);

        long fh = Fopen(filename, 0);
        if (fh < 0)
        {
            (void)Cconws("Error: File not found! Skip...\r\n");
            continue;
        }
        rb.file_handle = (int16_t)fh;
        rb.read_pos = 0;
        rb.write_pos = 0;
        rb.eof_reached = 0;
        parse_id3_tags(rb.file_handle);
        char wait_msg[128];
        sprintf(wait_msg, "Calculating optimal player settings ....\r\n");
        (void)Cconws(wait_msg);
        long audio_start_offset = Fseek(0L, rb.file_handle, 1);
        if (!is_valid_mp3_stream(rb.file_handle, audio_start_offset, rb.data, RINGBUF_SIZE))
        {
            (void)Cconws("Skip: No valid MP3-File!\r\n");
            (void)Fclose(rb.file_handle);
            continue;
        }
        long file_size = Fseek(0L, rb.file_handle, 2);
        (void)Fseek(audio_start_offset, rb.file_handle, 0);
        memset(dec, 0, sizeof(Mp3DecoderState));
        dec->dither_seed = 0x12345678UL;
        mad_stream_init(&dec->stream);
        mad_frame_init(&dec->frame);
        mad_synth_init(&dec->synth);
        mad_stream_options(&dec->stream, MAD_OPTION_HALFSAMPLERATE);
        memset(st_dma_mem, 0, DMA_BUF_BYTES * 4);
        /* === PHASE 1: AUTO-KALIBRIERUNG (25/12.5 kHz + Auto-Stereo) === */
        is_25khz = 1;
        audio_set_25khz(1);
        mad_stereo_mode = 1;
        mad_max_subbands = 14;
        uint32_t actual_buf_bytes = fill_dma_buffer_exact(&rb, dec, st_dma_mem, NULL, NULL);
        /* Gesamtlaufzeit aus Audiodaten-Größe und Bitrate schätzen */
        long audio_bytes = (file_size > audio_start_offset) ? (file_size - audio_start_offset) : 0;
        unsigned long avg_bps = dec->frame.header.bitrate / 8UL;
        unsigned long track_total_sec = (avg_bps > 0) ? ((unsigned long)audio_bytes / avg_bps) : 0;
        unsigned int tot_mins = (unsigned int)(track_total_sec / 60UL);
        unsigned int tot_secs = (unsigned int)(track_total_sec % 60UL);

        if (actual_buf_bytes < 600UL)
            actual_buf_bytes = DMA_BUF_BYTES * 2UL;
        int has_two_channels = (dec->orig_mode != MAD_MODE_SINGLE_CHANNEL);
        if (!has_two_channels)
        {
            mad_stereo_mode = 0;
        }
        long realtime_limit_ms = (long)(((actual_buf_bytes / 2UL) * 1000UL) / 25033UL);
        long safe_limit_ms = realtime_limit_ms - 25L;
        int measured_frames = 0;
        long total_ms = 0;
        /* Stufe 1: 25 kHz (Stereo, falls 2-kanalig) */
        while (1)
        {
            long t_start = Supexec(sup_get_hz200);
            fill_dma_buffer_exact(&rb, dec, st_dma_mem, &measured_frames, NULL);
            long t_end = Supexec(sup_get_hz200);
            total_ms = (t_end - t_start) * 5;
            if (total_ms <= safe_limit_ms || mad_max_subbands <= 11)
                break;
            mad_max_subbands--;
        }
        /* Stufe 2: Fallback 25 kHz Mono */
        if (total_ms > safe_limit_ms && mad_stereo_mode)
        {
            mad_stereo_mode = 0;
            mad_max_subbands = 14;
            while (1)
            {
                long t_start = Supexec(sup_get_hz200);
                fill_dma_buffer_exact(&rb, dec, st_dma_mem, &measured_frames, NULL);
                long t_end = Supexec(sup_get_hz200);
                total_ms = (t_end - t_start) * 5;
                if (total_ms <= safe_limit_ms || mad_max_subbands <= 11)
                    break;
                mad_max_subbands--;
            }
        }
        /* Stufe 3: Fallback 12.5 kHz */
        if (total_ms > safe_limit_ms)
        {
            is_25khz = 0;
            audio_set_25khz(0);
            mad_stereo_mode = 0;
            mad_max_subbands = (dec->frame.header.samplerate >= 48000U) ? 6 : 8;
            actual_buf_bytes = fill_dma_buffer_exact(&rb, dec, st_dma_mem, NULL, NULL);
            if (actual_buf_bytes < 600UL)
                actual_buf_bytes = DMA_BUF_BYTES;
            realtime_limit_ms = (long)(((actual_buf_bytes / 2UL) * 1000UL) / 12517UL);
            safe_limit_ms = realtime_limit_ms - 15L;
            while (1)
            {
                long t_start = Supexec(sup_get_hz200);
                fill_dma_buffer_exact(&rb, dec, st_dma_mem, &measured_frames, NULL);
                long t_end = Supexec(sup_get_hz200);
                total_ms = (t_end - t_start) * 5;
                if (total_ms <= safe_limit_ms || mad_max_subbands <= 5)
                    break;
                mad_max_subbands--;
            }
            /* Bonus-Check 12.5 kHz Stereo bei ausreichend Reserve */
            if (has_two_channels && total_ms + 110L <= safe_limit_ms && mad_max_subbands >= 6)
            {
                mad_stereo_mode = 1;
                long t_start = Supexec(sup_get_hz200);
                fill_dma_buffer_exact(&rb, dec, st_dma_mem, &measured_frames, NULL);
                long t_end = Supexec(sup_get_hz200);
                total_ms = (t_end - t_start) * 5;
                if (total_ms > safe_limit_ms)
                    mad_stereo_mode = 0;
            }
        }
        long per_frame_us = (measured_frames > 0) ? ((total_ms * 1000L) / measured_frames) : 0;
        /* === PHASE 2: ZURÜCK AUF LIEDANFANG & VORPUFFERN === */
        mad_synth_finish(&dec->synth);
        mad_frame_finish(&dec->frame);
        mad_stream_finish(&dec->stream);
        memset(dec, 0, sizeof(Mp3DecoderState));
        dec->dither_seed = 0x12345678UL;
        mad_stream_init(&dec->stream);
        mad_frame_init(&dec->frame);
        mad_synth_init(&dec->synth);
        mad_stream_options(&dec->stream, MAD_OPTION_HALFSAMPLERATE);
        rb.read_pos = 0;
        rb.write_pos = 0;
        rb.eof_reached = 0;
        (void)Fseek(audio_start_offset, rb.file_handle, 0);
        uint8_t *buf_a = st_dma_mem;
        uint8_t *buf_b = st_dma_mem + actual_buf_bytes;
        memset(st_dma_mem, 0, DMA_BUF_BYTES * 4);
        fill_dma_buffer_exact(&rb, dec, buf_a, NULL, NULL);
        fill_dma_buffer_exact(&rb, dec, buf_b, NULL, NULL);
        const char *mode_str = "Unbekannt";
        switch (dec->orig_mode)
        {
        case MAD_MODE_SINGLE_CHANNEL:
            mode_str = "Mono";
            break;
        case MAD_MODE_DUAL_CHANNEL:
            mode_str = "Dual Channel";
            break;
        case MAD_MODE_JOINT_STEREO:
            mode_str = "Joint Stereo";
            break;
        case MAD_MODE_STEREO:
            mode_str = "Stereo";
            break;
        }
        unsigned long bitrate_kbps = dec->frame.header.bitrate / 1000UL;
        unsigned int orig_khz_int = dec->frame.header.samplerate / 1000U;
        unsigned int orig_khz_dec = (dec->frame.header.samplerate % 1000U) / 100U;
        unsigned int active_lines = mad_max_subbands * 18U;
        unsigned long bw_hz = ((unsigned long)dec->frame.header.samplerate / 2UL) * mad_max_subbands / 32UL;
        unsigned int bw_khz_int = (unsigned int)(bw_hz / 1000UL);
        unsigned int bw_khz_dec = (unsigned int)((bw_hz % 1000UL) / 100UL);
        char info_msg[128];
        sprintf(info_msg, "Format: %s (%lu kbit/s, %u.%u kHz) -> Start: %s %s\r\n",
                mode_str, bitrate_kbps, orig_khz_int, orig_khz_dec,
                mad_stereo_mode ? "Stereo" : "Mono",
                is_25khz ? "25.0 kHz" : "12.5 kHz");
        (void)Cconws(info_msg);
        sprintf(info_msg, "Start-Subbands: %u/32 (%u/576 Lines, ~%u.%u kHz Bandwidth)\r\n",
                mad_max_subbands, active_lines, bw_khz_int, bw_khz_dec);
        (void)Cconws(info_msg);
        sprintf(info_msg, "%d Frames (1 Puffer): %ld ms (Realtime-Limit: %ld ms) | 1 Frame: ~%ld us\r\n",
                measured_frames, total_ms, realtime_limit_ms, per_frame_us);
        (void)Cconws(info_msg);
        audio_start(buf_a, buf_b, actual_buf_bytes);
        (void)Cconws("[<-/->]Seek|[+/-]SB|[F]kHz|[S]St/Mo|[N/P]Track|[SPC]Pause|[ESC]Quit\r\n");
        int playing = 1;
        long last_shown_sec = -1;
        long last_buf_ms = total_ms;
        int force_status_redraw = 1;
        int paused = 0;
        while (playing)
        {
            if (!paused)
            {
                uint8_t *target_dma = audio_get_free_buffer();
                if (target_dma != 0)
                {
                    int eof = 0;
                    long t0 = Supexec(sup_get_hz200);
                    uint32_t w = fill_dma_buffer_exact(&rb, dec, target_dma, NULL, &eof);
                    long t1 = Supexec(sup_get_hz200);
                    last_buf_ms = (t1 - t0) * 5;

                    if (w < actual_buf_bytes)
                        memset(target_dma + w, 0, actual_buf_bytes - w);
                    if (eof)
                        playing = 0;

                    long total_sec = mad_timer_count(dec->elapsed_time, MAD_UNITS_SECONDS);
                    if (total_sec != last_shown_sec || force_status_redraw)
                    {
                        last_shown_sec = total_sec;
                        force_status_redraw = 0;

                        unsigned int mins = (unsigned int)(total_sec / 60L);
                        unsigned int secs = (unsigned int)(total_sec % 60L);
                        unsigned long cur_kbps = dec->frame.header.bitrate / 1000UL;
                        const char *rate_str = is_25khz ? "25.0k" : "12.5k";
                        const char *ch_str = (mad_stereo_mode && dec->orig_mode != MAD_MODE_SINGLE_CHANNEL) ? "ST" : "MO";

                        unsigned long cur_bw_hz = ((unsigned long)dec->frame.header.samplerate / 2UL) * mad_max_subbands / 32UL;
                        unsigned int cur_bw_int = (unsigned int)(cur_bw_hz / 1000UL);
                        unsigned int cur_bw_dec = (unsigned int)((cur_bw_hz % 1000UL) / 100UL);

                        char status_msg[96];
                        sprintf(status_msg, "\r%02u:%02u/%02u:%02u | %3luk | %s | %s | SB:%2u(%u.%uk) | %3ld/%3ldms ",
                                mins, secs, tot_mins, tot_secs, cur_kbps, rate_str, ch_str,
                                mad_max_subbands, cur_bw_int, cur_bw_dec, last_buf_ms, realtime_limit_ms);
                        (void)Cconws(status_msg);
                    }
                }
            }

            if (Cconis() != 0)
            {
                long raw_key = Cnecin();
                long ascii = raw_key & 0xff;
                long scancode = (raw_key >> 16) & 0xff;

                if (ascii == 27) /* [ESC] beendet sofort */
                {
                    quit_all = 1;
                    playing = 0;
                }
                else if (ascii == 32) /* [SPACE] schaltet Pause um */
                {
                    paused = !paused;
                    if (paused)
                    {
                        audio_stop();
                        (void)Cconws("\r[PAUSE] Leertaste zum Fortsetzen...                                      ");
                    }
                    else
                    {
                        audio_start(buf_a, buf_b, actual_buf_bytes);
                        force_status_redraw = 1;
                    }
                }
                else if (ascii == 'n' || ascii == 'N')
                {
                    playing = 0; /* Nächster Track in Playlist */
                }
                else if (ascii == 'p' || ascii == 'P')
                {
                    if (pl->current > 0)
                        pl->current -= 2;
                    else
                        pl->current = -1;
                    playing = 0; /* Vorheriger Track in Playlist */
                }
                else if (scancode == 0x4B)
                {
                    seek_mp3_seconds(&rb, dec, -10L, audio_start_offset, file_size);
                    force_status_redraw = 1;
                }
                else if (scancode == 0x4D)
                {
                    seek_mp3_seconds(&rb, dec, 10L, audio_start_offset, file_size);
                    force_status_redraw = 1;
                }
                else if (ascii == '+' && mad_max_subbands < 16)
                {
                    mad_max_subbands++;
                    force_status_redraw = 1;
                }
                else if (ascii == '-' && mad_max_subbands > 4)
                {
                    mad_max_subbands--;
                    force_status_redraw = 1;
                }
                else if (ascii == 's' || ascii == 'S')
                {
                    mad_stereo_mode = !mad_stereo_mode;
                    force_status_redraw = 1;
                }
                else if (ascii == 'f' || ascii == 'F')
                {
                    is_25khz = !is_25khz;
                    audio_stop();
                    audio_set_25khz(is_25khz);
                    if (is_25khz && mad_max_subbands < 14)
                        mad_max_subbands = 14;
                    else if (!is_25khz && mad_max_subbands > 9)
                        mad_max_subbands = 9;
                    memset(st_dma_mem, 0, DMA_BUF_BYTES * 4);
                    actual_buf_bytes = fill_dma_buffer_exact(&rb, dec, buf_a, NULL, NULL);
                    if (actual_buf_bytes < 600UL)
                        actual_buf_bytes = is_25khz ? (DMA_BUF_BYTES * 2UL) : DMA_BUF_BYTES;
                    buf_b = st_dma_mem + actual_buf_bytes;
                    fill_dma_buffer_exact(&rb, dec, buf_b, NULL, NULL);
                    uint32_t cur_hz = is_25khz ? 25033UL : 12517UL;
                    realtime_limit_ms = (long)(((actual_buf_bytes / 2UL) * 1000UL) / cur_hz);
                    audio_start(buf_a, buf_b, actual_buf_bytes);
                    force_status_redraw = 1;
                }
            }
        }
        audio_stop();
        mad_synth_finish(&dec->synth);
        mad_frame_finish(&dec->frame);
        mad_stream_finish(&dec->stream);
        (void)Fclose(rb.file_handle);
        pl->current++;
        if (pl->current >= pl->count && pl->loop && !quit_all)
        {
            pl->current = 0;
            if (pl->shuffle)
                playlist_shuffle(pl);
        }
    }
    (void)Cconws("\r\nBeendet.\r\n");
    (void)Mfree(dec);
    (void)Mfree(rb.data);
    (void)Mfree(st_dma_mem);
    (void)Mfree(pl);
    return 0;
}