#include <mint/osbind.h>
#include <mint/mintbind.h>
#include <mint/cookie.h>
#include <stdlib.h>
#include <string.h>
#include <mad.h>

#include "player.h"
#include "mp3_engine.h"

extern unsigned int mad_max_subbands;
extern unsigned int mad_stereo_mode;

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
    mad_timer_t elapsed_time;
    uint8_t mad_buf[16384];
    uint32_t mad_buf_len;
    uint32_t dither_seed;
} Mp3DecoderState;

static uint8_t *st_dma_mem = NULL;
static uint8_t *buf_a = NULL;
static uint8_t *buf_b = NULL;
static DiskRingBuffer rb;
static Mp3DecoderState *dec = NULL;
static Mp3Status status;

static long audio_start_offset = 0;
static long file_size = 0;
static uint32_t actual_buf_bytes = DMA_BUF_BYTES;
static long last_shown_sec = -1;

static long sup_get_hz200(void)
{
    return *(volatile long *)0x4baL;
}

static void boost_mint_priority(void)
{
    long cookie_val = 0;
    if (Getcookie(0x4D694E54L, &cookie_val) == 0)
    {
        Prenice(Pgetpid(), -15);
    }
}

static inline uint32_t ringbuf_available(const DiskRingBuffer *r)
{
    return (r->write_pos - r->read_pos) & RINGBUF_MASK;
}

static void ringbuf_refill_if_needed(DiskRingBuffer *r)
{
    if (r->eof_reached)
        return;

    uint32_t free_space = RINGBUF_SIZE - 1 - ringbuf_available(r);
    if (free_space < READ_CHUNK)
        return;

    uint32_t w_idx = r->write_pos & RINGBUF_MASK;
    uint32_t contig = RINGBUF_SIZE - w_idx;

    if (contig >= READ_CHUNK)
    {
        long read = Fread(r->file_handle, READ_CHUNK, &r->data[w_idx]);
        if (read <= 0)
            r->eof_reached = 1;
        else
        {
            r->write_pos = (r->write_pos + (uint32_t)read) & RINGBUF_MASK;
            sync_dma_buffer();
        }
    }
    else
    {
        long r1 = Fread(r->file_handle, contig, &r->data[w_idx]);
        if (r1 > 0)
            r->write_pos = (r->write_pos + (uint32_t)r1) & RINGBUF_MASK;
        if (r1 < (long)contig)
            r->eof_reached = 1;
        else
        {
            long r2 = Fread(r->file_handle, READ_CHUNK - contig, &r->data[0]);
            if (r2 <= 0)
                r->eof_reached = 1;
            else
                r->write_pos = (r->write_pos + (uint32_t)r2) & RINGBUF_MASK;
        }
        sync_dma_buffer();
    }
}

static uint32_t ringbuf_read_into(DiskRingBuffer *r, uint8_t *dst, uint32_t max_len)
{
    uint32_t avail = ringbuf_available(r);
    if (avail == 0)
        return 0;
    uint32_t to_read = (avail < max_len) ? avail : max_len;

    uint32_t r_idx = r->read_pos & RINGBUF_MASK;
    uint32_t contig = RINGBUF_SIZE - r_idx;

    if (contig >= to_read)
        memcpy(dst, &r->data[r_idx], to_read);
    else
    {
        memcpy(dst, &r->data[r_idx], contig);
        memcpy(dst + contig, &r->data[0], to_read - contig);
    }
    r->read_pos = (r->read_pos + to_read) & RINGBUF_MASK;
    return to_read;
}

static int is_valid_mp3_stream(int16_t fh, long start_off, uint8_t *scratch_buf, long scratch_size)
{
    long to_read = (scratch_size > 16384L) ? 16384L : scratch_size;

    (void)Fseek(start_off, fh, 0);
    long n = Fread(fh, to_read, scratch_buf);
    (void)Fseek(start_off, fh, 0);

    if (n < 4)
        return 0;

    for (long i = 0; i <= n - 4; ++i)
    {
        if (scratch_buf[i] == 0xFF && (scratch_buf[i + 1] & 0xE0) == 0xE0)
        {
            uint8_t version = (scratch_buf[i + 1] >> 3) & 0x03;
            uint8_t layer = (scratch_buf[i + 1] >> 1) & 0x03;
            uint8_t br_idx = (scratch_buf[i + 2] >> 4) & 0x0F;
            uint8_t sr_idx = (scratch_buf[i + 2] >> 2) & 0x03;

            if (version != 1 && layer == 1 && br_idx != 0x0F && sr_idx != 0x03)
                return 1;
        }
    }
    return 0;
}

static int decode_next_mp3_frame(uint8_t *dst_dma)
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

            if (ringbuf_available(&rb) < 16384)
                ringbuf_refill_if_needed(&rb);

            uint32_t space = sizeof(dec->mad_buf) - remaining - MAD_BUFFER_GUARD;
            uint32_t added = ringbuf_read_into(&rb, dec->mad_buf + remaining, space);

            if (added == 0 && remaining == 0)
                return -1;
            if (added == 0 && rb.eof_reached)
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
                if (rb.eof_reached)
                    return -1;
                continue;
            }
            return -1;
        }

        status.orig_mode = dec->frame.header.mode;
        status.bitrate_kbps = dec->frame.header.bitrate / 1000UL;
        status.sample_rate = dec->frame.header.samplerate;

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

    uint32_t target_hz = audio_get_output_hz(status.is_25khz);
    int out_pairs = (int)(((uint32_t)in_samples * target_hz + (in_rate / 2UL)) / in_rate);
    if (out_pairs < 2)
        return 0;

    uint32_t step = (((uint32_t)in_samples - 1UL) << 16) / (uint32_t)out_pairs;

    if (audio_is_16bit_xbios())
    {
        if (mad_stereo_mode && dec->synth.pcm.channels == 2)
        {
            resample_16bit_stereo(dec->synth.pcm.samples[0],
                                  dec->synth.pcm.samples[1],
                                  (int16_t *)dst_dma,
                                  out_pairs - 1,
                                  step);
        }
        else
        {
            resample_16bit_mono(dec->synth.pcm.samples[0],
                                (int16_t *)dst_dma,
                                out_pairs - 1,
                                step);
        }
        return out_pairs * 2;
    }
    else
    {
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
}

static uint32_t fill_dma_buffer_exact(uint8_t *dst_dma, int *frames_decoded, int *eof_flag)
{
    uint32_t written        = 0;
    int      frames         = 0;
    uint32_t target_hz      = audio_get_output_hz(status.is_25khz);
    uint32_t bytes_per_pair = audio_is_16bit_xbios() ? 4UL : 2UL;
    uint32_t max_buf_bytes  = status.is_25khz ? (DMA_BUF_BYTES * 2UL) : DMA_BUF_BYTES;

    while (1)
    {
        uint32_t in_len    = (dec->synth.pcm.length > 0) ? (uint32_t)dec->synth.pcm.length : 576UL;
        uint32_t in_rate   = (dec->synth.pcm.samplerate > 0) ? dec->synth.pcm.samplerate : 22050UL;
        uint32_t est_bytes = (((in_len * target_hz + (in_rate / 2UL)) / in_rate)) * bytes_per_pair;

        if (written + est_bytes > max_buf_bytes)
            break;

        int pairs = decode_next_mp3_frame(dst_dma + written);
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


int mp3_engine_init(void)
{
    boost_mint_priority();
    setup_cpu_caches();
    audio_init_hardware();

    memset(&rb, 0, sizeof(rb));
    memset(&status, 0, sizeof(status));

    st_dma_mem = (uint8_t *)Mxalloc(DMA_BUF_BYTES * 4, MX_STRAM | 0x20);
    rb.data    = (uint8_t *)Mxalloc(RINGBUF_SIZE + 4, MX_PREFTTRAM);
    dec        = (Mp3DecoderState *)Mxalloc(sizeof(Mp3DecoderState), MX_PREFTTRAM);

    if (!st_dma_mem || !rb.data || !dec)
    {
        mp3_engine_shutdown();
        return 0;
    }
    atexit(audio_shutdown);
    return 1;
}

void mp3_engine_shutdown(void)
{
    mp3_engine_close_track();

    if (dec)
    {
        (void)Mfree(dec);
        dec = NULL;
    }
    if (rb.data)
    {
        (void)Mfree(rb.data);
        rb.data = NULL;
    }
    if (st_dma_mem)
    {
        (void)Mfree(st_dma_mem);
        st_dma_mem = NULL;
    }
}

void mp3_engine_close_track(void)
{
    if (!status.track_open)
        return;

    audio_stop();
    mad_synth_finish(&dec->synth);
    mad_frame_finish(&dec->frame);
    mad_stream_finish(&dec->stream);
    (void)Fclose(rb.file_handle);

    status.track_open = 0;
    status.playing = 0;
    status.paused = 0;
}

static long benchmark_n_frames(int target_frames, int *out_frames, long *out_audio_ms)
{
    int frames = 0;
    long total_samples = 0;
    long t_start = Supexec(sup_get_hz200);

    while (frames < target_frames)
    {
        int pairs = decode_next_mp3_frame(st_dma_mem);
        if (pairs < 0)
            break;
        if (pairs > 0)
        {
            frames++;
            total_samples += (dec->synth.pcm.length > 0) ? (long)dec->synth.pcm.length : 576L;
        }
    }

    long t_end = Supexec(sup_get_hz200);
    if (out_frames)
        *out_frames = frames;
    if (out_audio_ms)
    {
        uint32_t sr = (status.sample_rate > 0) ? status.sample_rate : 22050UL;
        *out_audio_ms = (long)((total_samples * 1000L) / (long)sr);
    }
    return (t_end - t_start) * 5;
}

int mp3_engine_open_track(Playlist *pl, int index)
{
    mp3_engine_close_track();

    if (!pl || index < 0 || index >= pl->count)
        return 0;

    const char *filename = pl->paths[index];
    long fh = Fopen(filename, 0);
    if (fh < 0)
        return 0;

    memset(&status, 0, sizeof(status));
    status.current_file = filename;
    status.track_index  = index;
    status.track_count  = pl->count;

    rb.file_handle = (int16_t)fh;
    rb.read_pos    = 0;
    rb.write_pos   = 0;
    rb.eof_reached = 0;

    parse_id3_tags(rb.file_handle, &status.id3);
    audio_start_offset = Fseek(0L, rb.file_handle, 1);

    if (!is_valid_mp3_stream(rb.file_handle, audio_start_offset, rb.data, RINGBUF_SIZE))
    {
        (void)Fclose(rb.file_handle);
        return 0;
    }

    file_size = Fseek(0L, rb.file_handle, 2);
    (void)Fseek(audio_start_offset, rb.file_handle, 0);

    memset(dec, 0, sizeof(Mp3DecoderState));
    dec->dither_seed = 0x12345678UL;

    mad_stream_init(&dec->stream);
    mad_frame_init(&dec->frame);
    mad_synth_init(&dec->synth);
    mad_stream_options(&dec->stream, MAD_OPTION_HALFSAMPLERATE);

    memset(st_dma_mem, 0, DMA_BUF_BYTES * 4);

    int      is_16bit = audio_is_16bit_xbios();
    uint32_t bpf      = is_16bit ? 4UL : 2UL;
    uint32_t high_hz  = audio_get_output_hz(1);
    uint32_t low_hz   = audio_get_output_hz(0);

    /* === PHASE 1: SCHNELLE 8-FRAME AUTO-KALIBRIERUNG === */
    const int BENCH_FRAMES = 8;
    status.is_25khz  = 1;
    audio_set_25khz(1);
    mad_stereo_mode  = 1;
    mad_max_subbands = 14;

    /* 1 Frame vorab dekodieren, um Kanalmodus & Samplerate zu ermitteln */
    (void)decode_next_mp3_frame(st_dma_mem);
    int has_two_channels = (status.orig_mode != MAD_MODE_SINGLE_CHANNEL);
    if (!has_two_channels)
        mad_stereo_mode = 0;

    int  measured_frames = 0;
    long bench_audio_ms  = 200L;
    long bench_ms        = 0;

    while (1)
    {
        bench_ms = benchmark_n_frames(BENCH_FRAMES, &measured_frames, &bench_audio_ms);
        long safe_bench_ms = (bench_audio_ms * 90L) / 100L; /* 90% Echtzeit-Budget */

        if (bench_ms <= safe_bench_ms || mad_max_subbands <= 11)
            break;

        /* Wenn > 125% über Budget, Zwischenschritte sofort überspringen */
        if (bench_ms > (bench_audio_ms * 125L) / 100L)
            mad_max_subbands = 11;
        else
            mad_max_subbands--;
    }

    long safe_bench_ms = (bench_audio_ms * 90L) / 100L;

    if (bench_ms > safe_bench_ms && mad_stereo_mode)
    {
        mad_stereo_mode  = 0;
        mad_max_subbands = 14;

        while (1)
        {
            bench_ms = benchmark_n_frames(BENCH_FRAMES, &measured_frames, &bench_audio_ms);
            safe_bench_ms = (bench_audio_ms * 90L) / 100L;

            if (bench_ms <= safe_bench_ms || mad_max_subbands <= 11)
                break;

            if (bench_ms > (bench_audio_ms * 125L) / 100L)
                mad_max_subbands = 11;
            else
                mad_max_subbands--;
        }
    }

    if (bench_ms > safe_bench_ms)
    {
        status.is_25khz = 0;
        audio_set_25khz(0);
        mad_stereo_mode  = 0;
        mad_max_subbands = (status.sample_rate >= 48000U) ? 6 : 8;

        while (1)
        {
            bench_ms = benchmark_n_frames(BENCH_FRAMES, &measured_frames, &bench_audio_ms);
            safe_bench_ms = (bench_audio_ms * 92L) / 100L;

            if (bench_ms <= safe_bench_ms || mad_max_subbands <= 5)
                break;
            mad_max_subbands--;
        }

        if (has_two_channels && bench_ms + 30L <= safe_bench_ms && mad_max_subbands >= 6)
        {
            mad_stereo_mode = 1;
            long st_ms = benchmark_n_frames(BENCH_FRAMES, &measured_frames, &bench_audio_ms);
            if (st_ms <= safe_bench_ms)
                bench_ms = st_ms;
            else
                mad_stereo_mode = 0;
        }
    }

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

    rb.read_pos    = 0;
    rb.write_pos   = 0;
    rb.eof_reached = 0;
    (void)Fseek(audio_start_offset, rb.file_handle, 0);

    uint32_t target_max = status.is_25khz ? (DMA_BUF_BYTES * 2UL) : DMA_BUF_BYTES;
    buf_a = st_dma_mem;
    memset(st_dma_mem, 0, DMA_BUF_BYTES * 4);

    long t0 = Supexec(sup_get_hz200);
    actual_buf_bytes = fill_dma_buffer_exact(buf_a, &measured_frames, NULL);
    long t1 = Supexec(sup_get_hz200);

    if (actual_buf_bytes < 600UL)
        actual_buf_bytes = target_max;

    buf_b = st_dma_mem + actual_buf_bytes;
    fill_dma_buffer_exact(buf_b, NULL, NULL);

    uint32_t cur_hz = status.is_25khz ? high_hz : low_hz;
    status.realtime_limit_ms = (long)(((actual_buf_bytes / bpf) * 1000UL) / cur_hz);
    status.last_buf_ms       = (t1 - t0) * 5;
    status.measured_frames   = measured_frames;
    status.per_frame_us      = (measured_frames > 0) ? ((status.last_buf_ms * 1000L) / measured_frames) : 0;
    status.stereo_mode       = (int)mad_stereo_mode;
    status.subbands          = mad_max_subbands;

    long audio_bytes = (file_size > audio_start_offset) ? (file_size - audio_start_offset) : 0;
    unsigned long avg_bps = dec->frame.header.bitrate / 8UL;
    status.total_sec = (avg_bps > 0) ? (unsigned int)((unsigned long)audio_bytes / avg_bps) : 0;
    status.elapsed_sec = 0;
    last_shown_sec = -1;

    status.track_open = 1;
    status.playing    = 1;
    status.paused     = 0;

    audio_start(buf_a, buf_b, actual_buf_bytes);
    return 1;
}

int mp3_engine_tick(void)
{
    if (!status.track_open || !status.playing || status.paused)
        return 0;
    uint8_t *target_dma = audio_get_free_buffer();
    if (target_dma == 0)
        return 0;
    int eof = 0;
    long t0 = Supexec(sup_get_hz200);
    uint32_t w = fill_dma_buffer_exact(target_dma, NULL, &eof);
    long t1 = Supexec(sup_get_hz200);
    status.last_buf_ms = (t1 - t0) * 5;
    if (w < actual_buf_bytes)
        memset(target_dma + w, 0, actual_buf_bytes - w);
    if (eof)
    {
        status.playing = 0;
        return 2;
    }
    long cur_sec = mad_timer_count(dec->elapsed_time, MAD_UNITS_SECONDS);
    if (cur_sec != last_shown_sec)
    {
        last_shown_sec = cur_sec;
        status.elapsed_sec = (unsigned int)cur_sec;
        return 1;
    }
    return 0;
}
void mp3_engine_toggle_pause(void)
{
    if (!status.track_open)
        return;
    status.paused = !status.paused;
    if (status.paused)
        audio_stop();
    else
        audio_start(buf_a, buf_b, actual_buf_bytes);
}
void mp3_engine_seek(long delta_sec)
{
    if (!status.track_open)
        return;
    unsigned long bps = dec->frame.header.bitrate / 8UL;
    if (bps == 0)
        bps = 16000UL;
    long disk_pos = Fseek(0L, rb.file_handle, 1);
    uint32_t unconsumed_rb = ringbuf_available(&rb);
    uint32_t unconsumed_mad = (dec->stream.next_frame != NULL && dec->stream.bufend >= dec->stream.next_frame)
                                  ? (uint32_t)(dec->stream.bufend - dec->stream.next_frame)
                                  : 0;
    long cur_pos = disk_pos - (long)unconsumed_rb - (long)unconsumed_mad;
    long target_pos = cur_pos + (delta_sec * (long)bps);
    if (target_pos < audio_start_offset)
        target_pos = audio_start_offset;
    if (file_size > 2048L && target_pos > file_size - 2048L)
        target_pos = file_size - 2048L;
    rb.read_pos = 0;
    rb.write_pos = 0;
    rb.eof_reached = 0;
    (void)Fseek(target_pos, rb.file_handle, 0);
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
    status.elapsed_sec = (unsigned int)new_sec;
    last_shown_sec = -1;
}
void mp3_engine_set_subbands(unsigned int sb)
{
    if (sb < 4)  sb = 4;
    if (sb > 16) sb = 16;
    mad_max_subbands = sb;
    status.subbands  = sb;

    if (status.track_open && dec)
    {
        mad_frame_mute(&dec->frame);
        mad_synth_mute(&dec->synth);
    }
}

void mp3_engine_toggle_rate(void)
{
    if (!status.track_open)
        return;

    status.is_25khz = !status.is_25khz;
    if (!status.paused)
        audio_stop();

    audio_set_25khz(status.is_25khz);

    if (status.is_25khz && mad_max_subbands < 14)
        mad_max_subbands = 14;
    else if (!status.is_25khz && mad_max_subbands > 9)
        mad_max_subbands = 9;

    status.subbands = mad_max_subbands;

    memset(st_dma_mem, 0, DMA_BUF_BYTES * 4);
    actual_buf_bytes = fill_dma_buffer_exact(buf_a, NULL, NULL);
    if (actual_buf_bytes < 600UL)
        actual_buf_bytes = status.is_25khz ? (DMA_BUF_BYTES * 2UL) : DMA_BUF_BYTES;

    buf_b = st_dma_mem + actual_buf_bytes;
    fill_dma_buffer_exact(buf_b, NULL, NULL);

    uint32_t cur_hz = audio_get_output_hz(status.is_25khz);
    uint32_t bpf    = audio_is_16bit_xbios() ? 4UL : 2UL;
    status.realtime_limit_ms = (long)(((actual_buf_bytes / bpf) * 1000UL) / cur_hz);

    if (!status.paused)
        audio_start(buf_a, buf_b, actual_buf_bytes);
}

void mp3_engine_toggle_stereo(void)
{
    mad_stereo_mode = !mad_stereo_mode;
    status.stereo_mode = (int)mad_stereo_mode;
    if (status.track_open && dec)
    {
        mad_frame_mute(&dec->frame);
        mad_synth_mute(&dec->synth);
    }
}
const Mp3Status *mp3_engine_get_status(void)
{
    return &status;
}