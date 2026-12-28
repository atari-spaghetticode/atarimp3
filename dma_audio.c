#include <mint/osbind.h>
#include "player.h"

#define DMA_CTRL        (*(volatile uint8_t  *)0xffff8901L)
#define DMA_START_H     (*(volatile uint8_t  *)0xffff8903L)
#define DMA_START_M     (*(volatile uint8_t  *)0xffff8905L)
#define DMA_START_L     (*(volatile uint8_t  *)0xffff8907L)

/* Aktuelle Leseposition des DMA-Chips in Echtzeit! */
#define DMA_CURR_H      (*(volatile uint8_t  *)0xffff8909L)
#define DMA_CURR_M      (*(volatile uint8_t  *)0xffff890bL)
#define DMA_CURR_L      (*(volatile uint8_t  *)0xffff890dL)

#define DMA_END_H       (*(volatile uint8_t  *)0xffff890fL)
#define DMA_END_M       (*(volatile uint8_t  *)0xffff8911L)
#define DMA_END_L       (*(volatile uint8_t  *)0xffff8913L)

#define DMA_MODE        (*(volatile uint16_t *)0xffff8920L)

static uint8_t *ring_base = 0;
static uint32_t half_size = 0;
static int      last_half = -1;

static uint16_t current_dma_mode = 0x0001; /* 0x0001 = 12.5 kHz, 0x0002 = 25.033 kHz */

static long sup_start_dma_ring(void) {
    DMA_CTRL = 0x00;

    uint32_t s = (uint32_t)ring_base;
    uint32_t e = s + (half_size * 2);

    DMA_START_H = (s >> 16) & 0xff;
    DMA_START_M = (s >>  8) & 0xff;
    DMA_START_L =  s        & 0xff;

    DMA_END_H   = (e >> 16) & 0xff;
    DMA_END_M   = (e >>  8) & 0xff;
    DMA_END_L   =  e        & 0xff;

    DMA_MODE    = current_dma_mode;
    DMA_CTRL    = 0x03;
    return 0;
}

void audio_set_25khz(int enable_25k) {
    current_dma_mode = enable_25k ? 0x0002 : 0x0001;
}

static long sup_stop_dma_ring(void) {
    DMA_CTRL = 0x00;
    return 0;
}

/* Liest im Supervisor-Modus die aktuelle DMA-Leseposition aus */
static long sup_get_dma_pos(void) {
    uint32_t pos1, pos2;
    do {
        pos1 = ((uint32_t)DMA_CURR_H << 16) | ((uint32_t)DMA_CURR_M << 8) | (uint32_t)DMA_CURR_L;
        pos2 = ((uint32_t)DMA_CURR_H << 16) | ((uint32_t)DMA_CURR_M << 8) | (uint32_t)DMA_CURR_L;
    } while (pos1 != pos2); /* Verhindert Carry-Glitch beim Byte-Übertrag! */
    return (long)pos1;
}

void audio_start(uint8_t *buf_a, uint8_t *buf_b, uint32_t size) {
    (void)buf_b; /* Liegt direkt hinter buf_a im selben Block */
    ring_base = buf_a;
    half_size = size;
    last_half = 0;
    Supexec(sup_start_dma_ring);
}

void audio_stop(void) {
    Supexec(sup_stop_dma_ring);
}

/* Gibt den Zeiger auf die gerade NICHT abgespielte Pufferhälfte zurück (oder NULL) */
uint8_t *audio_get_free_buffer(void) {
    uint32_t curr_addr = (uint32_t)Supexec(sup_get_dma_pos);
    uint32_t offset    = curr_addr - (uint32_t)ring_base;

    /* 0 = DMA spielt gerade Puffer A (untere Hälfte) -> Puffer B ist frei!
       1 = DMA spielt gerade Puffer B (obere Hälfte)  -> Puffer A ist frei! */
    int current_half = (offset >= half_size) ? 1 : 0;

    if (current_half != last_half) {
        last_half = current_half;
        return (current_half == 0) ? (ring_base + half_size) : ring_base;
    }
    return 0; /* Noch kein Pufferwechsel erfolgt */
}
