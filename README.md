# Atari TT030 / 68k Real-Time MP3 Player (`atarimp3.ttp` v1.0.0)

A lightweight, hardware-tailored MPEG-1/2 Layer III (MP3) audio player for the **Atari TT030** (32 MHz 68030) and accelerated Motorola 68k machines (68020 STE boosters, 50 MHz 68030, 68040, 68060, CT60, Hatari).

Unlike general-purpose players that calculate all 32 frequency subbands and full stereo unconditionally, `tt_mp3.ttp` adapts its decoding workload directly to the capabilities of the 68030 CPU and the Atari TT STE/TT-compatible 8-bit DMA sound hardware.

---

## Features

- **Real-Time Playback on a Stock 32 MHz TT030:** Plays standard CBR and VBR MP3s (up to 320 kbit/s, 44.1 / 48 / 32 / 24 kHz) mostly smoothly without stuttering.
- **3-Stage Auto-Calibration:** Benchmarks the CPU before playback starts and automatically selects the highest sustainable quality tier:
  1. `25.033 kHz` Stereo (up to 14 subbands) — ideal for accelerated 68030 / 68040 / 68060 setups
  2. `25.033 kHz` Mono (11–14 subbands) — for lighter tracks on stock 32 MHz CPUs
  3. `12.517 kHz` Stereo or Mono (5–9 subbands) — guaranteed real-time playback for files on stock 32 MHz hardware
- **68030 Assembly DSP Pipeline:**
  - Sub-sample **linear interpolation** for clean sample-rate conversion (`22.05 / 24 kHz` → `12.517 / 25.033 kHz`).
  - **2-tap TPDF dithering** (Triangular Probability Density Function) with anti-phase stereo noise shaping to maximize dynamic range on 8-bit DMA hardware.
  - Hardware `muls.l` 32×32→64-bit fixed-point math (`FPM_68K`) and 68030 instruction/data cache burst mode activation.
- **ID3v2 & ID3v1 Metadata Support:** Parses UTF-8, UTF-16 (LE/BE), and ISO-8859-1 tags, maps European umlauts/accents (`ä, ö, ü, ß, é, ...`) to the native Atari ST character set, and safely skips large embedded album art (`APIC`).
- **Playlist & Wildcard Support:** Supports single files, multiple files, shell globbing (`*.mp3`), native TOS wildcards (`D:\MUSIC\*.MP3`), and `.m3u` playlists (with shuffle `-s` and loop `-l`).
- **Stream Validation:** Verifies valid MPEG Layer III sync headers before playback to skip non-MP3 files cleanly.

---

## Hardware Compatibility (TT030, STE 68020 Boosters, Falcon 030, 68040 & CT60/060)

`tt_mp3.ttp` detects the host processor via the Atari `_CPU` cookie at startup and adapts its low-level hardware handling automatically:

- **Atari TT030 (68030 @ 32 MHz / 50 MHz):**
  - Enables 68030 Instruction & Data Caches including **Burst Mode** (`CACR` bitmask `0x3919`).
  - Uses native 68030 `muls.l` 64-bit fixed-point math (`FPM_68K`) and `bfextu` bitfield instructions.
- **Atari STE with 68020 Accelerators (e.g., PAK68/2, MonSTer + 68020):**
  - Full instruction-set compatibility (`muls.l`, `bfextu`, scaled indexing) and identical STE/TT DMA sound hardware (`0xFFFF8900`–`0xFFFF8920`).
  - Automatically enables the 68020 Instruction Cache (`CACR` bitmask `0x0009`) when `_CPU == 20`.
  - Runs smoothly in `12.517 kHz` Mono (`5–7` subbands) on 32 MHz 68020 boosters equipped with 32-bit FastRAM (and supports lower-bitrate MP3s on 16 MHz / ST-RAM-only setups).
- **Atari Falcon 030 (Stock 16 MHz):**
  - Compatible with the Falcon SDMA hardware in STE/TT compatibility mode (`0xFFFF8900`–`0xFFFF8920`); automatically scales down to `12.517 kHz` Mono (`5` subbands) via the 3-stage auto-calibration.
- **68040 / 68060 Accelerators (Falcon CT60 / CT60e, Milan, Hades, Afterburner040):**
  - Leaves the `68040`/`68060` `CACR` configuration intact (preserving superscalar dispatch, branch cache, and copyback settings) and uses `cpusha dc` for DMA cache coherency.
  - Note on `68060`: The `68060` executes 64-bit `muls.l Dh:Dl` via the standard Motorola Integer Support Package (ISP) trap handler included in CT60 TOS/FreeMiNT. Because of the 68060's high clock speed (66–100 MHz), real-time playback in **25.033 kHz True Stereo (`SB:14`)** runs effortlessly with massive CPU headroom. *(For maximum native 68060 efficiency without ISP traps, a dedicated `-m68060` build can compile `libmad` with `FPM_64BIT` instead of `FPM_68K`.)*

---

## Usage

Run `tt_mp3.ttp` from a shell (FreeMiNT, Bash, Mupfel) or install it as a `.TTP` application on the TOS/MagScreen/Thing/TeraDesk desktop:

```text
tt_mp3.ttp [options] <file.mp3 | *.mp3 | playlist.m3u> [...]
```

### Command-Line Options

| Option | Description |
| :--- | :--- |
| `-s` | **Shuffle:** Randomizes the playlist order (re-shuffles on each repeat when combined with `-l`). |
| `-l` | **Loop:** Repeats the file or playlist continuously until `[ESC]` is pressed. |

### Examples

```text
tt_mp3.ttp song.mp3
tt_mp3.ttp -s D:\MP3\*.MP3
tt_mp3.ttp -l -s favorites.m3u
```

*(If started without arguments, it defaults to `TEST.MP3` in the current directory.)*

---

## Keyboard Controls

| Key | Action |
| :--- | :--- |
| **`[SPACE]`** | Pause / Resume DMA playback |
| **`[←]` / `[→]`** | Seek backward / forward by 10 seconds |
| **`[+]` / `[-]`** | Increase / decrease active frequency subbands (`4` to `15`) live |
| **`[F]`** | Toggle DMA output sample rate between `12.517 kHz` and `25.033 kHz` |
| **`[S]`** | Toggle between Mono-Turbo (`MO`) and True Stereo (`ST`) |
| **`[N]`** | Skip to next track in playlist |
| **`[P]`** | Return to previous track in playlist |
| **`[ESC]`** | Stop playback and exit immediately |

---

## Status Line Explained

During playback, the player displays a compact single-line status bar:

```text
01:24/03:45 | 192k | 25.0k | ST | SB:14(9.6k) | 150/360ms
```

- **`01:24/03:45`**: Elapsed time / estimated total track duration
- **`192k`**: Current frame bitrate in kbit/s (updates live on VBR tracks)
- **`25.0k` / `12.5k`**: Active TT DMA hardware playback rate
- **`ST` / `MO`**: Active channel mode (`ST` = True Stereo, `MO` = Mono-Turbo)
- **`SB:14(9.6k)`**: Active subbands out of 32 and resulting audio bandwidth in kHz
- **`150/360ms`**: Decoding time per DMA buffer vs. real-time deadline (must stay below the deadline for drop-free audio)

---

## Building from Source

### Prerequisites

- `m68k-atari-mint-gcc` cross-compiler toolchain (or native GCC under FreeMiNT)
- Customized `libmad-0.15.1b` built with `-DFPM_68K -m68030 -msoft-float -O3` (including dynamic `mad_max_subbands`, `mad_stereo_mode`, and 16-band `dct32` optimization)
- cp libmad_patches/* /path/to/libmad-0.15.1b/

### Compile

```bash
make clean && make
```

This produces `atarimp3.ttp` with TT-RAM flags (`-mprg-flags=0x07`) so both program code and decoding buffers reside in fast 32-bit TT-RAM while the double-buffered DMA ring sits in FreeMiNT-compatible global ST-RAM.

---

## Project Structure

- `main.c` — Main loop, 3-stage auto-calibration, ring buffer, seeking, and keyboard UI
- `dma_audio.c` — Atari TT/STE DMA sound hardware driver (`0xFFFF8900` registers, lock-free ring polling)
- `dither.s` — Hand-optimized 68030 assembly linear resampler and 2-tap TPDF ditherer (mono & stereo)
- `cache.c` — Host CPU detection (`_CPU` cookie) and 68020/68030/68040/68060 cache & DMA coherency helpers
- `id3.c` / `id3.h` — ID3v2 (UTF-8/UTF-16/Latin-1) & ID3v1 parser with Atari ST character mapping
- `playlist.c` / `playlist.h` — `.m3u` parser, TOS wildcard expander (`Fsfirst`/`Fsnext`), and Fisher-Yates shuffle
- `player.h` — Shared version info, memory flags, and assembly prototypes

## License

This project is licensed under the **GNU General Public License v2.0 (GPL-2.0)** — see the [LICENSE](LICENSE) file for details.
It statically links against a modified version of [libmad](https://www.underbit.com/products/mad/) (Copyright © 2000–2004 Underbit Technologies, Inc., GPL-2.0).
