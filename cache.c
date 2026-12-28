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

const char *get_machine_name(void)
{
    static char mch_name[24] = "";
    if (mch_name[0] != '\0')
        return mch_name;

    long mch = 0;
    long cpu = 0;
    long ct60 = 0;
    (void)Getcookie(0x5F4D4348L, &mch);  /* _MCH */
    (void)Getcookie(0x5F435055L, &cpu);  /* _CPU */
    int has_ct60 = (Getcookie(0x43543630L, &ct60) == 0); /* CT60 */

    uint16_t hi = (uint16_t)((uint32_t)mch >> 16);
    uint16_t lo = (uint16_t)((uint32_t)mch & 0xFFFFU);

    switch (hi)
    {
    case 0:
        strcpy(mch_name, "Atari ST");
        break;
    case 1:
        strcpy(mch_name, (lo == 0x0010U) ? "Atari Mega STE" : "Atari STE");
        break;
    case 2:
        strcpy(mch_name, "Atari TT030");
        break;
    case 3:
        if (has_ct60 || cpu >= 60)
            strcpy(mch_name, "Falcon CT60");
        else if (cpu >= 40)
            strcpy(mch_name, "Falcon 040");
        else
            strcpy(mch_name, "Atari Falcon");
        break;
    case 4:
        strcpy(mch_name, "Milan");
        break;
    case 5:
        strcpy(mch_name, "Hades");
        break;
    default:
        strcpy(mch_name, "Atari 68k");
        break;
    }

    return mch_name;
}

