#include <mint/osbind.h>
#include <string.h>
#include <stdio.h>
#include <mad.h>

#include "player.h"
#include "playlist.h"
#include "mp3_engine.h"

long _stksize = 32768L;

static void print_usage(void)
{
    (void)Cconws("\033E");
    (void)Cconws("==============================================================================\r\n");
    (void)Cconws(" Atari 68k Real-Time MP3 Player (TT030/Falcon/STE/Milan) v" PLAYER_VERSION " (" PLAYER_BUILD ")\r\n");
    (void)Cconws("==============================================================================\r\n\r\n");
    (void)Cconws("Usage:   atarimp3.ttp [options] <file.mp3 | *.mp3 | list.m3u>\r\n\r\n");
    (void)Cconws("Options:\r\n");
    (void)Cconws("  -s          Shuffle playlist order\r\n");
    (void)Cconws("  -l          Loop file or playlist continuously\r\n\r\n");
    (void)Cconws("Examples:\r\n");
    (void)Cconws("  atarimp3.ttp song.mp3\r\n");
    (void)Cconws("  atarimp3.ttp -s D:\\MP3\\*.MP3\r\n");
    (void)Cconws("  atarimp3.ttp -l -s favorites.m3u\r\n\r\n");
    (void)Cconws("Playback Controls:\r\n");
    (void)Cconws("  [SPACE]     Pause / Resume\r\n");
    (void)Cconws("  [<-] / [->] Seek backward / forward 10 seconds\r\n");
    (void)Cconws("  [+]  / [-]  Increase / decrease active subbands (bandwidth)\r\n");
    (void)Cconws("  [F]         Toggle DMA output rate (12.5 kHz / 25.0 kHz)\r\n");
    (void)Cconws("  [S]         Toggle channel mode (Mono-Turbo / True Stereo)\r\n");
    (void)Cconws("  [N]  / [P]  Next / previous track in playlist\r\n");
    (void)Cconws("  [ESC]       Quit player\r\n\r\n");
    (void)Cconws("Press any key to exit...");
    (void)Cnecin();
    (void)Cconws("\r\n");
}

static void print_status_line(const Mp3Status *st)
{
    if (st->paused)
    {
        (void)Cconws("\r[PAUSE] Press SPACE to resume...                                           ");
        return;
    }

    unsigned int mins     = st->elapsed_sec / 60U;
    unsigned int secs     = st->elapsed_sec % 60U;
    unsigned int tot_mins = st->total_sec / 60U;
    unsigned int tot_secs = st->total_sec % 60U;

    const char *ch_str   = (st->stereo_mode && st->orig_mode != MAD_MODE_SINGLE_CHANNEL) ? "ST" : "MO";

    unsigned long bw_hz  = ((unsigned long)st->sample_rate / 2UL) * st->subbands / 32UL;
    unsigned int  bw_int = (unsigned int)(bw_hz / 1000UL);
    unsigned int  bw_dec = (unsigned int)((bw_hz % 1000UL) / 100UL);

    uint32_t out_hz    = audio_get_output_hz(st->is_25khz);
    unsigned int r_int = (unsigned int)(out_hz / 1000UL);
    unsigned int r_dec = (unsigned int)(((out_hz % 1000UL) + 50UL) / 100UL);
    char rate_str[12];
    sprintf(rate_str, "%u.%uk", r_int, r_dec);

    const char *bits_str = audio_is_16bit_xbios() ? "16b" : "8b";

    char msg[96];
    sprintf(msg, "\r%02u:%02u/%02u:%02u | %3luk | %s %s | %s | SB:%2u(%u.%uk) | %3ld/%3ldms ",
            mins, secs, tot_mins, tot_secs, st->bitrate_kbps, rate_str, bits_str, ch_str,
            st->subbands, bw_int, bw_dec, st->last_buf_ms, st->realtime_limit_ms);
    (void)Cconws(msg);
}

int main(int argc, char *argv[])
{
    (void)Cursconf(1, 0);
    while (Cconis() != 0)
        (void)Cnecin();

    if (argc < 2 || strcmp(argv[1], "-h") == 0 || strcmp(argv[1], "--help") == 0 || strcmp(argv[1], "/?") == 0)
    {
        print_usage();
        return 0;
    }

    if (!mp3_engine_init())
    {
        (void)Cconws("Error: Not enough ST- or TT-RAM!\r\n");
        (void)Cnecin();
        return 1;
    }

    Playlist *pl = (Playlist *)Mxalloc(sizeof(Playlist), MX_PREFTTRAM);
    if (!pl)
    {
        mp3_engine_shutdown();
        return 1;
    }

    playlist_build(pl, argc, argv);
    if (pl->count == 0)
    {
        (void)Mfree(pl);
        mp3_engine_shutdown();
        print_usage();
        return 0;
    }

    int quit_all = 0;
    pl->current = 0;

    while (pl->current < pl->count && !quit_all)
    {
        const char *filename = pl->paths[pl->current];

        (void)Cconws("\033E");
        char hdr_msg[360];
        sprintf(hdr_msg, "Atari 68k Real-Time MP3 Player v%s (%s) [%s]%s%s\r\nTrack %d/%d: %s\r\n",
                PLAYER_VERSION, PLAYER_BUILD, get_machine_name(),
                pl->shuffle ? " [SHUFFLE]" : "",
                pl->loop    ? " [LOOP]"    : "",
                pl->current + 1, pl->count, filename);
        (void)Cconws(hdr_msg);
        (void)Cconws("Calculating settings for playback...\r\n");

        if (!mp3_engine_open_track(pl, pl->current))
        {
            (void)Cconws("Skipping invalid or missing MP3 file...\r\n");
            pl->current++;
            continue;
        }

        const Mp3Status *st = mp3_engine_get_status();

        if (st->id3.artist[0] != '\0' || st->id3.title[0] != '\0')
        {
            char tag_msg[160];
            sprintf(tag_msg, "ID3:    %s - %s\r\n",
                    st->id3.artist[0] ? st->id3.artist : "Unknown",
                    st->id3.title[0]  ? st->id3.title  : "Unknown");
            (void)Cconws(tag_msg);

            if (st->id3.album[0] != '\0')
            {
                sprintf(tag_msg, "Album:  %s (%s)\r\n",
                        st->id3.album, st->id3.year[0] ? st->id3.year : "----");
                (void)Cconws(tag_msg);
            }
        }

        const char *mode_str = "Unknown";
        switch (st->orig_mode)
        {
        case MAD_MODE_SINGLE_CHANNEL: mode_str = "Mono";         break;
        case MAD_MODE_DUAL_CHANNEL:   mode_str = "Dual Channel"; break;
        case MAD_MODE_JOINT_STEREO:   mode_str = "Joint Stereo"; break;
        case MAD_MODE_STEREO:         mode_str = "Stereo";       break;
        }

        unsigned int  orig_khz_int = st->sample_rate / 1000U;
        unsigned int  orig_khz_dec = (st->sample_rate % 1000U) / 100U;
        unsigned int  active_lines = st->subbands * 18U;
        unsigned long bw_hz        = ((unsigned long)st->sample_rate / 2UL) * st->subbands / 32UL;
        unsigned int  bw_khz_int   = (unsigned int)(bw_hz / 1000UL);
        unsigned int  bw_khz_dec   = (unsigned int)((bw_hz % 1000UL) / 100UL);

        uint32_t out_hz    = audio_get_output_hz(st->is_25khz);
        unsigned int r_int = (unsigned int)(out_hz / 1000UL);
        unsigned int r_dec = (unsigned int)(((out_hz % 1000UL) + 50UL) / 100UL);

        char info_msg[128];
        sprintf(info_msg, "Format: %s (%lu kbit/s, %u.%u kHz) -> Start: %s %u.%u kHz%s\r\n",
                mode_str, st->bitrate_kbps, orig_khz_int, orig_khz_dec,
                st->stereo_mode ? "Stereo" : "Mono",
                r_int, r_dec,
                audio_is_16bit_xbios() ? " (16-bit)" : "");
        (void)Cconws(info_msg);

        sprintf(info_msg, "Start-Subbands: %u/32 (%u/576 lines, ~%u.%u kHz bandwidth)\r\n",
                st->subbands, active_lines, bw_khz_int, bw_khz_dec);
        (void)Cconws(info_msg);

        sprintf(info_msg, "%d Frames (1 buffer): %ld ms (limit: %ld ms) | 1 Frame: ~%ld us\r\n",
                st->measured_frames, st->last_buf_ms, st->realtime_limit_ms, st->per_frame_us);
        (void)Cconws(info_msg);

        (void)Cconws("[<-/->]Seek|[+/-]SB|[F]kHz|[S]St/Mo|[N/P]Track|[SPC]Pause|[ESC]Quit\r\n");
        print_status_line(st);

        int track_active = 1;
        while (track_active)
        {
            int ev = mp3_engine_tick();
            if (ev == 2)
            {
                track_active = 0;
            }
            else if (ev == 1)
            {
                print_status_line(st);
            }

            if (Cconis() != 0)
            {
                long raw_key  = Cnecin();
                long ascii    = raw_key & 0xff;
                long scancode = (raw_key >> 16) & 0xff;

                if (ascii == 27)
                {
                    quit_all     = 1;
                    track_active = 0;
                }
                else if (ascii == 32)
                {
                    mp3_engine_toggle_pause();
                    print_status_line(st);
                }
                else if (ascii == 'n' || ascii == 'N')
                {
                    track_active = 0;
                }
                else if (ascii == 'p' || ascii == 'P')
                {
                    if (pl->current > 0)
                        pl->current -= 2;
                    else
                        pl->current = -1;
                    track_active = 0;
                }
                else if (scancode == 0x4B)
                {
                    mp3_engine_seek(-10L);
                    print_status_line(st);
                }
                else if (scancode == 0x4D)
                {
                    mp3_engine_seek(10L);
                    print_status_line(st);
                }
                else if (ascii == '+')
                {
                    mp3_engine_set_subbands(st->subbands + 1);
                    print_status_line(st);
                }
                else if (ascii == '-')
                {
                    mp3_engine_set_subbands(st->subbands - 1);
                    print_status_line(st);
                }
                else if (ascii == 's' || ascii == 'S')
                {
                    mp3_engine_toggle_stereo();
                    print_status_line(st);
                }
                else if (ascii == 'f' || ascii == 'F')
                {
                    mp3_engine_toggle_rate();
                    print_status_line(st);
                }
            }
        }

        mp3_engine_close_track();

        pl->current++;
        if (pl->current >= pl->count && pl->loop && !quit_all)
        {
            pl->current = 0;
            if (pl->shuffle)
                playlist_shuffle(pl);
        }
        else
        {
            pl->current++;
            if (pl->current >= pl->count && pl->loop == LOOP_ALL && !quit_all)
            {
                pl->current = 0;
                if (pl->shuffle && pl->count > 1)
                    playlist_shuffle(pl);
            }
        }
    }

    (void)Cconws("\r\nDone.\r\n");
    (void)Mfree(pl);
    mp3_engine_shutdown();
    return 0;
}