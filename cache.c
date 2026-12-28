#include <mint/osbind.h>
#include <mint/cookie.h>
#include "player.h"

static long detected_cpu = 0;

/* Ermittelt die CPU über den Atari '_CPU'-Cookie (20 = 68020, 30 = 68030, 40 = 68040, 60 = 68060) */
static void detect_cpu_type(void)
{
    long val = 0;
    if (Getcookie(0x5F435055L, &val) == 0)
    {
        detected_cpu = val;
    }
}

/* 68020 Supervisor-Helfer: Instruction-Cache aktivieren (kein Data-Cache/Burst auf 68020) */
static long sup_enable_caches_020(void)
{
    __asm__ __volatile__ (
        "movec  %%cacr, %%d0\n\t"
        "ori.l  #0x00000009, %%d0\n\t" /* EI(0) + CI(3) */
        "movec  %%d0, %%cacr"
        :
        :
        : "d0", "cc"
    );
    return 0;
}

/* 68030 Supervisor-Helfer: Instruction/Data-Cache + Burst-Modi aktivieren */
static long sup_enable_caches_030(void)
{
    __asm__ __volatile__ (
        "movec  %%cacr, %%d0\n\t"
        "ori.l  #0x00003919, %%d0\n\t" /* EI(0) + CI(3) + IBE(4) + ED(8) + CD(11) + DBE(12) */
        "movec  %%d0, %%cacr"
        :
        :
        : "d0", "cc"
    );
    return 0;
}

/* 68030 Supervisor-Helfer: Nur Data-Cache leeren (nach ACSI/SCSI-DMA) */
static long sup_flush_dcache_030(void)
{
    __asm__ __volatile__ (
        "movec  %%cacr, %%d0\n\t"
        "ori.l  #0x00000800, %%d0\n\t" /* Bit 11 (CD = Clear Data Cache) */
        "movec  %%d0, %%cacr"
        :
        :
        : "d0", "cc"
    );
    return 0;
}

/* 68040/68060 Supervisor-Helfer: Data-Cache sauber ins RAM zurückschreiben (cpusha dc) */
static long sup_flush_dcache_040_060(void)
{
    __asm__ __volatile__ (
        "nop\n\t"
        ".word  0xf478\n\t" /* cpusha dc */
        "nop"
        :
        :
        : "cc"
    );
    return 0;
}

void setup_cpu_caches(void)
{
    detect_cpu_type();

    if (detected_cpu == 30L)
    {
        Supexec(sup_enable_caches_030);
    }
    else if (detected_cpu == 20L)
    {
        Supexec(sup_enable_caches_020);
    }
}

void sync_dma_buffer(void)
{
    if (detected_cpu == 30L)
    {
        Supexec(sup_flush_dcache_030);
    }
    else if (detected_cpu >= 40L)
    {
        Supexec(sup_flush_dcache_040_060);
    }
}
