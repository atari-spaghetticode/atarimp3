CC      = m68k-atari-mint-gcc
STRIP   = m68k-atari-mint-strip
VERSION = 1.2.1
ZIPNAME = atarimp3_v$(VERSION).zip
TARGET_TTP = atarimp3.ttp
TARGET_PRG = atarimp3.prg
COMMON_C = mp3_engine.c dma_audio.c cache.c id3.c playlist.c
COMMON_S = dither.s
OBJS_COMMON = $(COMMON_C:.c=.o) $(COMMON_S:.s=.o)
OBJS_TTP    = main.o $(OBJS_COMMON)
OBJS_PRG    = gem_main.o $(OBJS_COMMON)
CFLAGS   = -std=gnu99 -m68030 -msoft-float -O3 -fomit-frame-pointer -Wall -Wextra
ASFLAGS  = -m68030
LDFLAGS  = -m68030 -msoft-float -mprg-flags=0x07
LIBS_TTP = -lmad
LIBS_PRG = -lmad -lgem
.PHONY: all clean readme release main.o gem_main.o
all: $(TARGET_TTP) $(TARGET_PRG)
$(TARGET_TTP): $(OBJS_TTP)
	$(CC) $(LDFLAGS) -o $@ $(OBJS_TTP) $(LIBS_TTP)
	$(STRIP) $@
	@echo "Build erfolgreich: $(TARGET_TTP)"
$(TARGET_PRG): $(OBJS_PRG)
	$(CC) $(LDFLAGS) -o $@ $(OBJS_PRG) $(LIBS_PRG)
	$(STRIP) $@
	@echo "Build erfolgreich: $(TARGET_PRG)"
main.o: main.c player.h id3.h playlist.h mp3_engine.h
	$(CC) $(CFLAGS) -c $< -o $@
gem_main.o: gem_main.c player.h id3.h playlist.h mp3_engine.h
	$(CC) $(CFLAGS) -c $< -o $@
%.o: %.c player.h id3.h playlist.h mp3_engine.h
	$(CC) $(CFLAGS) -c $< -o $@
%.o: %.s
	$(CC) $(ASFLAGS) -c $< -o $@
readme: README.md
	@sed -e 's/```[a-z]*//g' -e 's/\*\*//g' -e 's/`//g' README.md | fold -s -w 78 | sed 's/$$/\r/' > README.TXT
	@echo "README.TXT (ST-High 80-Spalten / CRLF) erstellt."
release: all readme
	rm -f $(ZIPNAME)
	zip -q $(ZIPNAME) $(TARGET_TTP) $(TARGET_PRG) README.TXT LICENSE
	@echo "Release-Paket erstellt: $(ZIPNAME)"
clean:
	rm -f $(OBJS_TTP) $(OBJS_PRG) $(TARGET_TTP) $(TARGET_PRG) README.TXT $(ZIPNAME)
