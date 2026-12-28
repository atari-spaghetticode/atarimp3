#ifndef PLAYLIST_H
#define PLAYLIST_H

#define MAX_PLAYLIST_ITEMS 256
#define MAX_PATH_LEN       256
#define MAX_LABEL_LEN      64

#define LOOP_NONE   0
#define LOOP_ALL    1
#define LOOP_SINGLE 2

typedef struct {
    char paths[MAX_PLAYLIST_ITEMS][MAX_PATH_LEN];
    char labels[MAX_PLAYLIST_ITEMS][MAX_LABEL_LEN];
    int  count;
    int  current;
    int  shuffle; /* 1 = -s aktiv */
    int  loop;    /* 1 = -l aktiv */
} Playlist;

/* Baut die Playlist aus argc/argv (inkl. -s / -l Flags, *.mp3-Wildcards und .m3u-Listen) */
void playlist_build(Playlist *pl, int argc, char *argv[]);

/* Mischt die Playlist zufällig (Fisher-Yates mit Atari XBIOS Random()) */
void playlist_shuffle(Playlist *pl);

/* Zerlegt einen VA_START / Drag&Drop-String mit mehreren Dateien in die Playlist */
void playlist_add_commandline(Playlist *pl, const char *cmdline);

#endif /* PLAYLIST_H */
