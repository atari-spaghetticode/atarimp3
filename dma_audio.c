#include <mint/osbind.h>
#include <mint/falcon.h>
#include <mint/cookie.h>
#include <stdint.h>
#include "player.h"

/* Atari TT / STE DMA Register */
#define DMA_CTRL (*(volatile uint8_t *)0xFFFF8901L)
#define DMA_START_H (*(volatile uint8_t *)0xFFFF8903L)
#define DMA_START_M (*(volatile uint8_t *)0xFFFF8905L)
#define DMA_START_L (*(volatile uint8_t *)0xFFFF8907L)
#define DMA_CURR_H (*(volatile uint8_t *)0xFFFF8909L)
#define DMA_CURR_M (*(volatile uint8_t *)0xFFFF890BL)
#define DMA_CURR_L (*(volatile uint8_t *)0xFFFF890DL)
#define DMA_END_H (*(volatile uint8_t *)0xFFFF890FL)
#define DMA_END_M (*(volatile uint8_t *)0xFFFF8911L)
#define DMA_END_L (*(volatile uint8_t *)0xFFFF8913L)
#define DMA_MODE (*(volatile uint8_t *)0xFFFF8921L)

static uint8_t *ring_base = 0;
static uint32_t half_size = DMA_BUF_BYTES;
static int current_play_buf = 0;
static int use_25khz = 1;

static int xbios_mode = 0; /* 0 = STE/TT 8-Bit DMA, 1 = Falcon/GSXB 16-Bit XBIOS */
static int snd_locked = 0;

int audio_init_hardware(void)
{
    long snd_cookie = 0;
    if (Getcookie(0x5F534E44L, &snd_cookie) == 0)
    {
        /* Bit 2 (0x04) = Falcon 16-Bit CODEC, Bit 5 (0x20) = GSXB / Milan / Hades XBIOS */
        if (snd_cookie & (0x04L | 0x20L))
        {
            if (Locksnd() == 1)
            {
                snd_locked = 1;
                xbios_mode = 1;
                return 1;
            }
        }
        /* Bit 1 (0x02) = STE / TT 8-Bit DMA Sound */
        if (snd_cookie & 0x02L)
        {
            xbios_mode = 0;
            return 1;
        }
    }
    xbios_mode = 0;
    return 1;
}

int audio_is_16bit_xbios(void)
{
    return xbios_mode;
}

uint32_t audio_get_output_hz(int high_rate)
{
    if (xbios_mode)
        return high_rate ? 49170UL : 24585UL;
    else
        return high_rate ? 25033UL : 12517UL;
}

static void sup_set_mode(void)
{
    DMA_MODE = use_25khz ? 0x02 : 0x01;
}

void audio_set_25khz(int enable)
{
    use_25khz = enable ? 1 : 0;

    /* In audio_set_25khz() */
    if (xbios_mode)
    {
        /* Soundcmd(6 = SETPRESCALE): 3 = 49170 Hz, 2 = 24585 Hz */
        (void)Soundcmd(6, use_25khz ? 3 : 2);
        (void)Devconnect(0, 8, 0, 0, 1);
    }

    else
    {
        Supexec(sup_set_mode);
    }
}

static void sup_dma_start(void)
{
    uint32_t start = (uint32_t)ring_base;
    uint32_t end = start + (half_size * 2UL);

    DMA_CTRL = 0x00;

    DMA_START_H = (start >> 16) & 0xff;
    DMA_START_M = (start >> 8) & 0xff;
    DMA_START_L = start & 0xff;

    DMA_END_H = (end >> 16) & 0xff;
    DMA_END_M = (end >> 8) & 0xff;
    DMA_END_L = end & 0xff;

    DMA_MODE = use_25khz ? 0x02 : 0x01;
    DMA_CTRL = 0x03;
}

static void sup_dma_stop(void)
{
    DMA_CTRL = 0x00;
}

static long sup_dma_get_pos(void)
{
    uint32_t h = DMA_CURR_H;
    uint32_t m = DMA_CURR_M;
    uint32_t l = DMA_CURR_L;
    return (long)((h << 16) | (m << 8) | l);
}

void audio_start(uint8_t *buf_a, uint8_t *buf_b, uint32_t buf_bytes)
{
    (void)buf_b;
    ring_base = buf_a;
    half_size = buf_bytes;
    current_play_buf = 0;

    sync_dma_buffer();

    if (xbios_mode)
    {
        (void)Buffoper(0);
        (void)Setmode(1); /* 1 = 16-Bit Stereo */
        (void)Soundcmd(6, use_25khz ? 3 : 2);
        (void)Devconnect(0, 8, 0, 0, 1);
        (void)Settracks(0, 0);
        (void)Setmontracks(0);
        (void)Setbuffer(0, ring_base, ring_base + (half_size * 2UL));
        (void)Buffoper(3);
    }

    else
    {
        Supexec(sup_dma_start);
    }
}

void audio_stop(void)
{
    if (xbios_mode)
    {
        (void)Buffoper(0);
    }
    else
    {
        Supexec(sup_dma_stop);
    }
}

void audio_shutdown(void)
{
    audio_stop();
    if (xbios_mode && snd_locked)
    {
        (void)Unlocksnd();
        snd_locked = 0;
    }
}

uint8_t *audio_get_free_buffer(void)
{
    if (!ring_base)
        return 0;

    uint32_t curr = 0;

    if (xbios_mode)
    {
        SndBufPtr sptr;
        if (Buffptr(&sptr) == 0)
            curr = (uint32_t)sptr.play;
        else
            return 0;
    }
    else
    {
        curr = (uint32_t)Supexec(sup_dma_get_pos);
    }

    uint32_t start = (uint32_t)ring_base;
    uint32_t mid = start + half_size;
    int hw_in_second_half = (curr >= mid) ? 1 : 0;

    if (hw_in_second_half != current_play_buf)
    {
        int finished_buf = current_play_buf;
        current_play_buf = hw_in_second_half;
        sync_dma_buffer();
        return (finished_buf == 0) ? ring_base : (ring_base + half_size);
    }

    return 0;
}
