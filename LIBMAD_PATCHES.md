# Technical Deep-Dive: Custom `libmad-0.15.1b` Optimizations

Stock `libmad` is designed for general-purpose CPUs and computes all 32 frequency subbands and both stereo channels at full precision. To achieve real-time decoding on a **32 MHz Motorola 68030** (Atari TT030), four targeted modifications were applied to `libmad-0.15.1b`:

---

## 1. Hardware 64-Bit Fixed-Point Math (`fixed.h` / `-DFPM_68K`)

Stock `libmad` falls back to `FPM_DEFAULT` on m68k targets, which approximates 28-bit fixed-point multiplication via coarse shifts (`((x >> 12) * (y >> 16))`), losing dynamic range and still requiring multi-cycle shifts.

Enabling `-DFPM_68K` activates native 68020/68030 `32×32 → 64-bit` signed multiplication (`muls.l`) and 64-bit accumulate (`add.l` / `addx.l`) directly in registers:

```c
# elif defined(FPM_68K)

#  define MAD_F_MLX(hi, lo, x, y)  \
    asm ("muls.l %3,%1:%0"  \
   : "=d" (lo), "=d" (hi)  \
   : "%0" (x), "dmi" (y)  \
   : "cc")

#  define MAD_F_MLA(hi, lo, x, y)  \
    ({ mad_fixed64hi_t __hi;  \
       mad_fixed64lo_t __lo;  \
       MAD_F_MLX(__hi, __lo, (x), (y));  \
       asm ("add.l %2,%0\n\t"  \
      "addx.l %3,%1"  \
      : "=d" (lo), "=d" (hi)  \
      : "d" (__lo), "d" (__hi), "0" (lo), "1" (hi)  \
: "cc");  \
    })

#  define MAD_F_SCALEBITS  MAD_F_FRACBITS
```

*(Note: In GNU GAS syntax for `m68k-atari-mint-gcc`, `muls.l %3,%1:%0` places the upper 32 bits in `hi` (`%1`) and lower 32 bits in `lo` (`%0`), allowing `libmad`'s standard `mad_f_scale64()` macro to extract full 28-bit precision cleanly.)*

---

## 2. Dynamic Subband Pruning (`layer3.c` — `mad_max_subbands`)

The Atari TT DMA sound hardware operates at **12.517 kHz** (Nyquist limit `6.258 kHz`) or **25.033 kHz** (Nyquist limit `12.516 kHz`). Computing all 32 subbands (up to `22.05 / 24 kHz`) wastes over half the CPU budget on ultrasonic frequencies that cannot be reproduced and would only cause Nyquist aliasing.

A global runtime variable `unsigned int mad_max_subbands` (range `4..15`, corresponding to `max_lines = mad_max_subbands * 18`) limits work across the entire Layer III pipeline:

- **`III_exponents()`**: Stops computing scalefactor exponents once `l >= max_lines`.
- **`III_huffdecode()`**:
  - Reads all `big_values` Huffman symbols cleanly to keep the bitstream pointer aligned, then stops `count1` quad decoding at `xrptr <= &xr[max_lines - 4]`.
  - Zero-fills (`rzero`) only up to `xr_end = &xr[max_lines]`.
- **`III_reorder()`**: Reorders short-block frequency lines only up to `max_lines`.
- **`III_stereo()`**: Limits Joint-Stereo (MS-Stereo and Intensity-Stereo) matrixing loops to `l < max_lines`.
- **`III_decode()`**:
  - Runs `III_aliasreduce()` only up to `max_lines`.
  - Caps `sblimit` at `max_sb` (`mad_max_subbands`) and runs the 36-point IMDCT (`III_imdct_l` / `III_imdct_s`) and overlap-add (`III_overlap` / `III_overlap_z`) only for subbands `0 .. max_sb - 1`.

---

## 3. Switchable Mono-Turbo & Joint-Stereo Gain Compensation (`layer3.c` — `mad_stereo_mode`)

In Joint-Stereo MP3s (which make up the vast majority of MP3 files), **Channel 0** carries the `Mid` signal `(L + R) / √2`, while **Channel 1** carries the `Side` difference `(L - R) / √2`.

A second global control variable `unsigned int mad_stereo_mode` (`0` = Mono-Turbo, `1` = True Stereo) toggles channel decoding on the fly:

- **Mono-Turbo (`mad_stereo_mode == 0`)**:
  - Skips Channel 1 (`ch == 1`) completely via `mad_bit_skip(ptr, channel->part2_3_length)`—eliminating Huffman decoding, IMDCT, and polyphase synthesis for the second channel (~45% CPU savings).
  - **+3 dB Clipping Prevention:** Because `Mid = (L + R) / √2` can reach `+3 dB` (`1.414 × 0 dBFS`) on centered bass/snare hits when not divided by `√2` in `III_stereo()`, `channel->global_gain` is reduced by `2` steps (`2 × 1.5 dB = -3.0 dB`) whenever `header->mode == MAD_MODE_JOINT_STEREO`. This normalizes peak levels at zero CPU cost before requantization.
- **True Stereo (`mad_stereo_mode == 1`)**:
  - Decodes both channels, disables the `-3 dB` `global_gain` offset, runs `III_stereo()` to reconstruct discrete Left and Right channels, and synthesizes both PCM buffers.

---

## 4. Half-Band Polyphase Synthesis Optimization (`synth.c` — `dct32`)

The player initializes `libmad` with `MAD_OPTION_HALFSAMPLERATE`, which replaces `synth_full()` (32 output samples per subband slot) with `synth_half()` (16 output samples per slot, yielding `22.05 kHz` or `24 kHz` intermediate PCM).

Inside `dct32()` in `synth.c`:

- Because `mad_max_subbands` is capped at `<= 15`, inputs `in[16]` through `in[31]` are guaranteed to be zero.
- All butterfly additions, subtractions, and `MUL()` cosine products involving `in[16..31]` are removed from `dct32()`, eliminating 16 fixed-point multiplications per subband slot (288 multiplications per granule).

---

### Reproducing the `libmad` Build

```bash
cd libmad-0.15.1b
./configure --host=m68k-atari-mint \
            --enable-speed \
            --enable-fpm=68k \
            --disable-shared \
            CFLAGS="-m68030 -msoft-float -O3 -DFPM_68K"
make clean && make && make install
```

*(Ensure `/usr/m68k-atari-mint/include/mad.h` defines `#define FPM_68K` at the top so the player's `mad_fixed_t` types match the compiled library.)*
