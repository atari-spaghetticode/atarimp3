# =========================================================================
# Makefile für Atari MP3-Player (m68k-atari-mint-gcc 4.x)
# =========================================================================

# Cross-Compiler Toolchain (unter MiNT nativ ggf. 'gcc' und 'strip' eintragen)
CC      = m68k-atari-mint-gcc
STRIP   = m68k-atari-mint-strip

# Name der ausführbaren TOS-Datei (.TTP = TOS Takes Parameters)
TARGET  = atarimp3.ttp

# Alle C- und Assembler-Quelldateien des Projekts
C_SRCS  = main.c dma_audio.c cache.c id3.c playlist.c
S_SRCS  = dither.s

# Automatische Ableitung der Objektdateien (.o)
OBJS    = $(C_SRCS:.c=.o) $(S_SRCS:.s=.o)

# =========================================================================
# Compiler- & Assembler-Flags für maximalen 68030-Speed
# =========================================================================
# -m68030             : Nutzt echte 68030-Instruktionen (MULS.L, BFEXTU, etc.)
# -O3                 : Maximale Geschwindigkeitsoptimierung & Loop-Unrolling
# -fomit-frame-pointer: Gibt Register A6 als allgemeines Adressregister frei!
# -msoft-float        : Vermeidet langsame 68882-FPU-Calls im Festkomma-Code
# -Wall -Wextra       : Zeigt hilfreiche Compiler-Warnungen an
CFLAGS  = -std=gnu99 -m68030 -msoft-float -O3 -fomit-frame-pointer -Wall -Wextra


# Flags für GNU AS (Assembler)
ASFLAGS = -m68030

# =========================================================================
# Linker-Flags & Atari TT Programm-Header-Flags
# =========================================================================
# --prg-flags,0x07 setzt die TOS-Header-Bits für den Atari TT:
#   Bit 0 (0x01) = Fastload (löscht beim Start nicht den gesamten freien RAM)
#   Bit 1 (0x02) = Load into TT-RAM (lädt Programmcode ins schnelle 32-Bit-RAM)
#   Bit 2 (0x04) = Malloc from TT-RAM (Standard-Malloc nutzt bevorzugt TT-RAM)
LDFLAGS = -m68030 -msoft-float -mprg-flags=0x07
LIBS    = -lmad

# =========================================================================
# Build-Regeln
# =========================================================================
.PHONY: all clean debug

all: $(TARGET)

$(TARGET): $(OBJS)
	$(CC) $(LDFLAGS) -o $@ $(OBJS) $(LIBS)
	$(STRIP) $@
	@echo "Build erfolgreich: $(TARGET) ist bereit fuer den Atari!"

# main.o bei jedem Build neu übersetzen, damit __DATE__ aktuell bleibt
.PHONY: main.o
main.o: main.c player.h id3.h playlist.h
	$(CC) $(CFLAGS) -c $< -o $@

# C-Dateien kompilieren
%.o: %.c player.h id3.h playlist.h
	$(CC) $(CFLAGS) -c $< -o $@

# 68030-Assembler-Dateien (.s) übersetzen
%.o: %.s
	$(CC) $(ASFLAGS) -c $< -o $@

# Debug-Build ohne Strip (falls mit GDB oder Hatari-Debugger geteste wird)
debug: CFLAGS = -m68030 -O1 -g -Wall
debug: $(OBJS)
	$(CC) $(LDFLAGS) -g -o $(TARGET) $(OBJS) $(LIBS)

# Aufräumen
clean:
	rm -f $(OBJS) $(TARGET)
