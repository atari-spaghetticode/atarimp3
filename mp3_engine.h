#ifndef MP3_ENGINE_H
#define MP3_ENGINE_H

#include <stdint.h>
#include "id3.h"
#include "playlist.h"

typedef struct {
    Id3Info       id3;
    const char   *current_file;
    int           track_index;
    int           track_count;
    int           track_open;
    int           playing;
    int           paused;

    int           orig_mode;
    unsigned long bitrate_kbps;
    unsigned int  sample_rate;
    unsigned int  elapsed_sec;
    unsigned int  total_sec;
    long          last_buf_ms;
    long          realtime_limit_ms;
    int           measured_frames;
    long          per_frame_us;

    int           is_25khz;
    int           stereo_mode;
    unsigned int  subbands;
} Mp3Status;

/* Initialisiert Speicher & Caches einmalig beim Start (1 = OK, 0 = RAM-Fehler) */
int  mp3_engine_init(void);
void mp3_engine_shutdown(void);

/* Lädt & kalibriert einen Track aus der Playlist (1 = bereit, 0 = ungültig/Fehler) */
int  mp3_engine_open_track(Playlist *pl, int index);
void mp3_engine_close_track(void);

/* Muss zyklisch aufgerufen werden (füllt DMA-Puffer nach).
 * Rückgabe: 0 = läuft, 1 = UI-Update (neue Sekunde), 2 = Track zu Ende (EOF) */
int  mp3_engine_tick(void);

/* Live-Steuerung für TTP & GEM */
void mp3_engine_toggle_pause(void);
void mp3_engine_seek(long delta_sec);
void mp3_engine_set_subbands(unsigned int sb);
void mp3_engine_toggle_rate(void);
void mp3_engine_toggle_stereo(void);

const Mp3Status *mp3_engine_get_status(void);

#endif /* MP3_ENGINE_H */
