        .globl  _resample_and_dither_mono

| =========================================================================
| void resample_and_dither_mono(const int32_t *src_mad,
|                               uint8_t       *dst_dma,
|                               int32_t        out_pairs_minus1,
|                               uint32_t       step_16_16,
|                               uint32_t      *dither_seed);
|
| Neu: Lineare Sub-Sample-Interpolation + echtes 2-Tap TPDF-Dithering!
| =========================================================================
_resample_and_dither_mono:
        movem.l %d2-%d7/%a2-%a3, -(%sp) | 8 Register sichern = 32 Bytes

        | Parameter vom Stack holen (Offset = 32 Bytes Reg + 4 Bytes RTS = 36)
        movea.l 36(%sp), %a0            | a0 = src_mad (mad_fixed_t *, 28-Bit)
        movea.l 40(%sp), %a1            | a1 = dst_dma (ST-RAM 8-Bit Stereo)
        move.l  44(%sp), %d7            | d7 = out_pairs - 1 (DBRA-Zähler)
        move.l  48(%sp), %d5            | d5 = step_16_16 (16.16 Schrittweite)
        movea.l 52(%sp), %a2            | a2 = Zeiger auf dither_seed

        move.l  (%a2), %d6              | d6 = LFSR Zufalls-Seed
        clr.l   %d4                     | d4 = aktuelle 16.16 Position (pos = 0)
        move.w  #32767, %d3             | d3 = Sättigungsgrenze +32767 ($7FFF)

.rd_loop:
        | 1. Ganzzahl-Index & 16-Bit Nachkommateil (frac) aus pos extrahieren
        move.l  %d4, %d0                | d0.w (unten) = frac (0..65535)
        move.l  %d4, %d2
        swap    %d2                     | d2.w (unten) = idx
        add.l   %d5, %d4                | pos += step

        | 2. Zwei benachbarte 28-Bit Samples lesen & auf 16-Bit bringen
        lea     0(%a0, %d2.w*4), %a3    | a3 = &src_mad[idx]
        move.l  (%a3)+, %d1             | d1 = s0 (28-Bit)
        move.l  (%a3), %d2              | d2 = s1 (28-Bit)

        asr.l   #8, %d1
        asr.l   #4, %d1                 | s0 in 16-Bit (mit Übersteuerungs-Headroom)
        asr.l   #8, %d2
        asr.l   #4, %d2                 | s1 in 16-Bit

        | 3. Lineare Interpolation: s0 + (((s1 - s0) * frac) >> 16)
        sub.l   %d1, %d2                | d2 = delta (s1 - s0)
        andi.l  #0x0000ffff, %d0        | d0 = frac (unsigned 0..65535)
        muls.l  %d0, %d2                | 68030 32x32->32 Mul: delta * frac
        swap    %d2                     | >> 16 (oberes Wort nach unten holen)
        ext.l   %d2                     | Vorzeichenerweiterung auf 32-Bit
        add.l   %d2, %d1                | d1 = interpoliertes 16-Bit Sample!

        | 4. Sättigung auf [-32768 .. +32767]
        cmp.l   #32767, %d1
        ble.s   .rd_no_hi
        move.w  #32767, %d1
.rd_no_hi:
        cmp.l   #-32768, %d1
        bge.s   .rd_no_lo
        move.w  #-32768, %d1
.rd_no_lo:

        | 5. Echtes TPDF-Rauschen (Dreiecksverteilung aus 2 LFSR-Schritten)
        lsr.l   #1, %d6
        bcc.s   .rd_no_tap1
        eori.l  #0xd0000001, %d6
.rd_no_tap1:
        move.b  %d6, %d0
        ext.w   %d0                     | d0.w = Rauschwert 1 (-128..+127)

        lsr.l   #1, %d6
        bcc.s   .rd_no_tap2
        eori.l  #0xd0000001, %d6
.rd_no_tap2:
        move.b  %d6, %d2
        ext.w   %d2                     | d2.w = Rauschwert 2 (-128..+127)
        add.w   %d2, %d0                | d0.w = TPDF-Dither (-256..+254)

        | 6. Linker Kanal: Sample + TPDF-Dither + Hardware-Sättigung
        move.w  %d1, %d2
        add.w   %d0, %d2
        bvc.s   .rd_left_ok
        spl     %d2
        ext.w   %d2
        eor.w   %d3, %d2
.rd_left_ok:
        asr.w   #8, %d2                 | 16-Bit -> 8-Bit Signed

        | 7. Rechter Kanal: Sample - TPDF-Dither (gegenphasig) + Hardware-Sättigung
        sub.w   %d0, %d1
        bvc.s   .rd_right_ok
        spl     %d1
        ext.w   %d1
        eor.w   %d3, %d1
.rd_right_ok:
        asr.w   #8, %d1                 | 16-Bit -> 8-Bit Signed

        | 8. Beide 8-Bit-Kanäle in ein 16-Bit-Wort packen und ins ST-RAM schreiben
        lsl.w   #8, %d2                 | Linker Kanal ins High-Byte
        move.b  %d1, %d2                | Rechter Kanal ins Low-Byte
        move.w  %d2, (%a1)+             | 1x 16-Bit Buszugriff

        dbra    %d7, .rd_loop

        move.l  %d6, (%a2)              | Seed zurückschreiben
        movem.l (%sp)+, %d2-%d7/%a2-%a3
        rts

        .globl  _resample_and_dither_stereo

| =========================================================================
| void resample_and_dither_stereo(const int32_t *src_left,
|                                 const int32_t *src_right,
|                                 uint8_t       *dst_dma,
|                                 int32_t        out_pairs_minus1,
|                                 uint32_t       step_16_16,
|                                 uint32_t      *dither_seed);
| =========================================================================

_resample_and_dither_stereo:
        movem.l %d2-%d7/%a2-%a6, -(%sp) | 11 Register = 44 Bytes

        movea.l 48(%sp), %a0            | a0 = src_left
        movea.l 52(%sp), %a4            | a4 = src_right
        movea.l 56(%sp), %a1            | a1 = dst_dma
        move.l  60(%sp), %d7            | d7 = out_pairs - 1
        move.l  64(%sp), %d5            | d5 = step_16_16
        movea.l 68(%sp), %a2            | a2 = dither_seed

        move.l  (%a2), %d6              | d6 = LFSR Seed
        clr.l   %d4                     | d4 = pos (16.16)
        move.w  #32767, %d3             | d3 = +32767

.rds_loop:
        move.l  %d4, %d0                | d0.w = frac
        move.l  %d4, %d2
        swap    %d2                     | d2.w = idx
        add.l   %d5, %d4                | pos += step
        andi.l  #0x0000ffff, %d0        | frac unsigned

        | --- LINKER KANAL (idx liegt in d2.w) ---
        lea     0(%a0, %d2.w*4), %a3
        move.l  (%a3)+, %d1             | L0
        move.l  (%a3), %a6              | L1
        asr.l   #8, %d1
        asr.l   #4, %d1
        move.l  %d1, %a5                | L0 sichern in a5
        move.l  %a6, %d1                | L1 in d1
        asr.l   #8, %d1
        asr.l   #4, %d1
        sub.l   %a5, %d1                | L1 - L0
        muls.l  %d0, %d1
        swap    %d1
        ext.l   %d1
        add.l   %a5, %d1                | d1 = L interpoliert

        cmp.l   #32767, %d1
        ble.s   .rds_l_hi
        move.w  #32767, %d1
.rds_l_hi:
        cmp.l   #-32768, %d1
        bge.s   .rds_l_lo
        move.w  #-32768, %d1
.rds_l_lo:

        | --- RECHTER KANAL (idx steht noch unverändert in d2.w!) ---
        lea     0(%a4, %d2.w*4), %a3
        move.l  (%a3)+, %d2             | R0
        move.l  (%a3), %a6              | R1
        asr.l   #8, %d2
        asr.l   #4, %d2
        move.l  %d2, %a5                | R0 sichern in a5
        move.l  %a6, %d2                | R1 in d2
        asr.l   #8, %d2
        asr.l   #4, %d2
        sub.l   %a5, %d2                | R1 - R0
        muls.l  %d0, %d2
        swap    %d2
        ext.l   %d2
        add.l   %a5, %d2                | d2 = R interpoliert

        cmp.l   #32767, %d2
        ble.s   .rds_r_hi
        move.w  #32767, %d2
        bra.s   .rds_r_lo
.rds_r_hi:
        cmp.l   #-32768, %d2
        bge.s   .rds_r_lo
        move.w  #-32768, %d2
.rds_r_lo:

        | --- TPDF-DITHER ---
        lsr.l   #1, %d6
        bcc.s   .rds_t1
        eori.l  #0xd0000001, %d6
.rds_t1:
        move.b  %d6, %d0
        ext.w   %d0

        lsr.l   #1, %d6
        bcc.s   .rds_t2
        eori.l  #0xd0000001, %d6
.rds_t2:
        move.w  %d0, %a6
        move.b  %d6, %d0
        ext.w   %d0
        add.w   %a6, %d0                | d0.w = TPDF (-256..+254)

        | --- LINKS + DITHER + SÄTTIGUNG ---
        add.w   %d0, %d1
        bvc.s   .rds_lok
        spl     %d1
        ext.w   %d1
        eor.w   %d3, %d1
.rds_lok:
        asr.w   #8, %d1

        | --- RECHTS - DITHER + SÄTTIGUNG ---
        sub.w   %d0, %d2
        bvc.s   .rds_rok
        spl     %d2
        ext.w   %d2
        eor.w   %d3, %d2
.rds_rok:
        asr.w   #8, %d2

        | --- L:R WORT SCHREIBEN ---
        lsl.w   #8, %d1
        move.b  %d2, %d1
        move.w  %d1, (%a1)+

        dbra    %d7, .rds_loop

        move.l  %d6, (%a2)
        movem.l (%sp)+, %d2-%d7/%a2-%a6
        rts
        
        .globl  _resample_16bit_mono
        .globl  _resample_16bit_stereo

| void resample_16bit_mono(const mad_fixed_t *src, int16_t *dst, int count_minus_1, uint32_t step)
_resample_16bit_mono:
        movem.l %d2-%d7/%a2, -(%sp)
        movea.l 32(%sp), %a0            | src
        movea.l 36(%sp), %a1            | dst (16-Bit Stereo-Paare L/R)
        move.l  40(%sp), %d7            | count_minus_1
        move.l  44(%sp), %d6            | step (16.16)
        moveq   #0, %d5                 | phase = 0
        move.l  #32767, %d3
        move.l  #-32768, %d4

.r16m_loop:
        move.l  %d5, %d0
        swap    %d0
        andi.l  #0xFFFF, %d0
        lsl.l   #2, %d0
        move.l  (%a0, %d0.l), %d1       | s0
        move.l  4(%a0, %d0.l), %d2      | s1

        sub.l   %d1, %d2                | s1 - s0
        asr.l   #8, %d2
        move.w  %d5, %d0                | frac (0..65535)
        muls.l  %d0, %d2
        asr.l   #8, %d2
        add.l   %d2, %d1                | interpoliertes 28-Bit-Sample

        asr.l   #8, %d1
        asr.l   #5, %d1                 | 28-Bit -> 16-Bit (-32768..+32767)

        cmp.l   %d3, %d1
        ble.s   .r16m_chk_min
        move.l  %d3, %d1
        bra.s   .r16m_store
.r16m_chk_min:
        cmp.l   %d4, %d1
        bge.s   .r16m_store
        move.l  %d4, %d1
.r16m_store:
        move.w  %d1, (%a1)+             | Links
        move.w  %d1, (%a1)+             | Rechts
        add.l   %d6, %d5
        dbra    %d7, .r16m_loop

        movem.l (%sp)+, %d2-%d7/%a2
        rts

| void resample_16bit_stereo(const mad_fixed_t *src_l, const mad_fixed_t *src_r,
|                            int16_t *dst, int count_minus_1, uint32_t step)
_resample_16bit_stereo:
        movem.l %d2-%d7/%a2, -(%sp)
        movea.l 32(%sp), %a0            | src_l
        movea.l 36(%sp), %a2            | src_r
        movea.l 40(%sp), %a1            | dst (16-Bit Stereo-Paare L/R)
        move.l  44(%sp), %d7            | count_minus_1
        move.l  48(%sp), %d6            | step (16.16)
        moveq   #0, %d5                 | phase = 0
        move.l  #32767, %d3
        move.l  #-32768, %d4

.r16s_loop:
        move.l  %d5, %d0
        swap    %d0
        andi.l  #0xFFFF, %d0
        lsl.l   #2, %d0                 | Byte-Offset in src_l / src_r

        | --- Linker Kanal ---
        move.l  (%a0, %d0.l), %d1
        move.l  4(%a0, %d0.l), %d2
        sub.l   %d1, %d2
        asr.l   #8, %d2
        moveq   #0, %d0
        move.w  %d5, %d0
        muls.l  %d0, %d2
        asr.l   #8, %d2
        add.l   %d2, %d1
        asr.l   #8, %d1
        asr.l   #5, %d1
        cmp.l   %d3, %d1
        ble.s   .r16s_l_min
        move.l  %d3, %d1
        bra.s   .r16s_l_ok
.r16s_l_min:
        cmp.l   %d4, %d1
        bge.s   .r16s_l_ok
        move.l  %d4, %d1
.r16s_l_ok:
        move.w  %d1, (%a1)+

        | --- Rechter Kanal ---
        move.l  %d5, %d0
        swap    %d0
        andi.l  #0xFFFF, %d0
        lsl.l   #2, %d0
        move.l  (%a2, %d0.l), %d1
        move.l  4(%a2, %d0.l), %d2
        sub.l   %d1, %d2
        asr.l   #8, %d2
        moveq   #0, %d0
        move.w  %d5, %d0
        muls.l  %d0, %d2
        asr.l   #8, %d2
        add.l   %d2, %d1
        asr.l   #8, %d1
        asr.l   #5, %d1
        cmp.l   %d3, %d1
        ble.s   .r16s_r_min
        move.l  %d3, %d1
        bra.s   .r16s_r_ok
.r16s_r_min:
        cmp.l   %d4, %d1
        bge.s   .r16s_r_ok
        move.l  %d4, %d1
.r16s_r_ok:
        move.w  %d1, (%a1)+

        add.l   %d6, %d5
        dbra    %d7, .r16s_loop

        movem.l (%sp)+, %d2-%d7/%a2
        rts
