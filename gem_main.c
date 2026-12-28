#include <gem.h>
#include <osbind.h>
#include <string.h>
#include <stdio.h>
#include <stdlib.h>
#include <mad.h>

#include "player.h"
#include "playlist.h"
#include "mp3_engine.h"

long _stksize = 32768L;

/* --- Hauptfenster Objekte --- */
enum
{
    OBJ_ROOT = 0,
    OBJ_TITLE_BAR,
    OBJ_TRACK_INFO,
    OBJ_ID3_ARTIST,
    OBJ_ID3_TITLE,
    OBJ_TIME_STR,
    OBJ_TECH_STR,
    OBJ_BTN_PREV,
    OBJ_BTN_REW,
    OBJ_BTN_PLAY,
    OBJ_BTN_FWD,
    OBJ_BTN_NEXT,
    OBJ_BTN_OPEN,
    OBJ_BTN_RATE,
    OBJ_BTN_STEREO,
    OBJ_BTN_SBM,
    OBJ_BTN_SBP,
    OBJ_BTN_SHUF,
    OBJ_BTN_LOOP,
    OBJ_BTN_LIST,
    OBJ_COUNT
};

/* --- Playlist-Fenster Objekte --- */
#define PL_VISIBLE_ROWS 10

enum
{
    PL_ROOT = 0,
    PL_ROW_FIRST,
    PL_ROW_LAST = PL_ROW_FIRST + PL_VISIBLE_ROWS - 1,
    PL_BTN_UP,
    PL_BTN_DOWN,
    PL_BTN_ADD,
    PL_BTN_REM,
    PL_BTN_MVUP,
    PL_BTN_MVDN,
    PL_BTN_SAVE,
    PL_OBJ_COUNT
};

static OBJECT ui_tree[OBJ_COUNT];
static TEDINFO ted_title, ted_track, ted_artist, ted_song, ted_time, ted_tech;

static char buf_title[64];
static char buf_track[64];
static char buf_artist[64];
static char buf_song[64];
static char buf_time[64];
static char buf_tech[64];

static char lbl_play[12] = "Pause";
static char lbl_rate[12] = "";
static char lbl_stereo[12] = "Stereo";
static char lbl_shuf[12] = "Shuf";
static char lbl_loop[12] = "Loop";

/* Playlist-Fenster Strukturen */
static OBJECT pl_tree[PL_OBJ_COUNT];
static char pl_row_text[PL_VISIBLE_ROWS][56];
static int pl_scroll_top = 0;
static int pl_selected = 0;

static int16_t ap_id = -1;
static int16_t win_hdl = -1;
static int16_t win_pl_hdl = -1;
static GRECT win_work;
static GRECT win_pl_work;
static Playlist *pl = NULL;
static int quit_app = 0;

static const char *extract_basename(const char *path)
{
    if (!path)
        return "";
    const char *s1 = strrchr(path, '\\');
    const char *s2 = strrchr(path, '/');
    if (s1 && s1 > path)
        path = s1 + 1;
    if (s2 && s2 > path)
        path = s2 + 1;
    return path;
}

static void init_ted(TEDINFO *ted, char *txt, int16_t maxlen, int16_t font, int16_t just)
{
    memset(ted, 0, sizeof(TEDINFO));
    ted->te_ptext = txt;
    ted->te_ptmplt = "";
    ted->te_pvalid = "";
    ted->te_font = font;
    ted->te_just = just;
    ted->te_color = 0x1180;
    ted->te_thickness = 0;
    ted->te_txtlen = maxlen;
    ted->te_tmplen = 1;
}

static void ui_build_tree(void)
{
    memset(ui_tree, 0, sizeof(ui_tree));

    int16_t w = 468;
    int16_t h = 196;

    ui_tree[OBJ_ROOT].ob_next = -1;
    ui_tree[OBJ_ROOT].ob_head = OBJ_TITLE_BAR;
    ui_tree[OBJ_ROOT].ob_tail = OBJ_BTN_LIST;
    ui_tree[OBJ_ROOT].ob_type = G_BOX;
    ui_tree[OBJ_ROOT].ob_flags = OF_NONE;
    ui_tree[OBJ_ROOT].ob_state = OS_NORMAL;
    ui_tree[OBJ_ROOT].ob_spec.index = 0x00001100L;
    ui_tree[OBJ_ROOT].ob_x = 0;
    ui_tree[OBJ_ROOT].ob_y = 0;
    ui_tree[OBJ_ROOT].ob_width = w;
    ui_tree[OBJ_ROOT].ob_height = h;

    snprintf(buf_title, sizeof(buf_title), "Atari 68k MP3 v%s [%s]",
             PLAYER_VERSION, get_machine_name());
    init_ted(&ted_title, buf_title, 63, IBM, TE_LEFT);
    init_ted(&ted_track, buf_track, 63, SMALL, TE_LEFT);
    init_ted(&ted_artist, buf_artist, 63, IBM, TE_LEFT);
    init_ted(&ted_song, buf_song, 63, IBM, TE_LEFT);
    init_ted(&ted_time, buf_time, 63, IBM, TE_LEFT);
    init_ted(&ted_tech, buf_tech, 63, SMALL, TE_LEFT);

    struct
    {
        int idx;
        TEDINFO *ted;
        int16_t x, y, w, h;
    } texts[] = {
        {OBJ_TITLE_BAR, &ted_title, 12, 8, w - 24, 16},
        {OBJ_TRACK_INFO, &ted_track, 12, 26, w - 24, 14},
        {OBJ_ID3_ARTIST, &ted_artist, 12, 44, w - 24, 16},
        {OBJ_ID3_TITLE, &ted_song, 12, 62, w - 24, 16},
        {OBJ_TIME_STR, &ted_time, 12, 86, w - 24, 16},
        {OBJ_TECH_STR, &ted_tech, 12, 104, w - 24, 14}};

    for (int i = 0; i < 6; ++i)
    {
        int id = texts[i].idx;
        ui_tree[id].ob_next = id + 1;
        ui_tree[id].ob_head = -1;
        ui_tree[id].ob_tail = -1;
        ui_tree[id].ob_type = G_TEXT;
        ui_tree[id].ob_flags = OF_NONE;
        ui_tree[id].ob_state = OS_NORMAL;
        ui_tree[id].ob_spec.tedinfo = texts[i].ted;
        ui_tree[id].ob_x = texts[i].x;
        ui_tree[id].ob_y = texts[i].y;
        ui_tree[id].ob_width = texts[i].w;
        ui_tree[id].ob_height = texts[i].h;
    }

    struct
    {
        int idx;
        char *label;
        int16_t x, y, w, h;
        uint16_t flags;
    } btns[] = {
        {OBJ_BTN_PREV, "|<<", 12, 128, 48, 24, OF_SELECTABLE | OF_EXIT},
        {OBJ_BTN_REW, "<<", 66, 128, 48, 24, OF_SELECTABLE | OF_EXIT},
        {OBJ_BTN_PLAY, lbl_play, 120, 128, 84, 24, OF_SELECTABLE | OF_EXIT | OF_DEFAULT},
        {OBJ_BTN_FWD, ">>", 210, 128, 48, 24, OF_SELECTABLE | OF_EXIT},
        {OBJ_BTN_NEXT, ">>|", 264, 128, 48, 24, OF_SELECTABLE | OF_EXIT},
        {OBJ_BTN_OPEN, "Open...", 328, 128, 128, 24, OF_SELECTABLE | OF_EXIT},

        {OBJ_BTN_RATE, lbl_rate, 12, 160, 62, 24, OF_SELECTABLE | OF_EXIT},
        {OBJ_BTN_STEREO, lbl_stereo, 80, 160, 62, 24, OF_SELECTABLE | OF_EXIT},
        {OBJ_BTN_SBM, "SB -", 148, 160, 48, 24, OF_SELECTABLE | OF_EXIT},
        {OBJ_BTN_SBP, "SB +", 202, 160, 48, 24, OF_SELECTABLE | OF_EXIT},
        {OBJ_BTN_SHUF, lbl_shuf, 260, 160, 60, 24, OF_SELECTABLE | OF_EXIT},
        {OBJ_BTN_LOOP, lbl_loop, 326, 160, 60, 24, OF_SELECTABLE | OF_EXIT},
        {OBJ_BTN_LIST, "List", 396, 160, 60, 24, OF_SELECTABLE | OF_EXIT}};

    for (int i = 0; i < 13; ++i)
    {
        int id = btns[i].idx;
        ui_tree[id].ob_next = (id == OBJ_BTN_LIST) ? OBJ_ROOT : (id + 1);
        ui_tree[id].ob_head = -1;
        ui_tree[id].ob_tail = -1;
        ui_tree[id].ob_type = G_BUTTON;
        ui_tree[id].ob_flags = btns[i].flags;
        ui_tree[id].ob_state = OS_NORMAL;
        ui_tree[id].ob_spec.free_string = btns[i].label;
        ui_tree[id].ob_x = btns[i].x;
        ui_tree[id].ob_y = btns[i].y;
        ui_tree[id].ob_width = btns[i].w;
        ui_tree[id].ob_height = btns[i].h;
    }
    ui_tree[OBJ_BTN_LIST].ob_flags |= OF_LASTOB;
}

static void pl_build_tree(void)
{
    memset(pl_tree, 0, sizeof(pl_tree));

    int16_t row_h = 16;
    int16_t list_w = 420;
    int16_t sb_w = 28;
    int16_t total_w = list_w + sb_w + 16;
    int16_t total_h = PL_VISIBLE_ROWS * row_h + 42;

    pl_tree[PL_ROOT].ob_next = -1;
    pl_tree[PL_ROOT].ob_head = PL_ROW_FIRST;
    pl_tree[PL_ROOT].ob_tail = PL_BTN_SAVE;
    pl_tree[PL_ROOT].ob_type = G_BOX;
    pl_tree[PL_ROOT].ob_flags = OF_NONE;
    pl_tree[PL_ROOT].ob_state = OS_NORMAL;
    pl_tree[PL_ROOT].ob_spec.index = 0x00001100L;
    pl_tree[PL_ROOT].ob_x = 0;
    pl_tree[PL_ROOT].ob_y = 0;
    pl_tree[PL_ROOT].ob_width = total_w;
    pl_tree[PL_ROOT].ob_height = total_h;

    for (int i = 0; i < PL_VISIBLE_ROWS; ++i)
    {
        int id = PL_ROW_FIRST + i;
        pl_tree[id].ob_next = id + 1;
        pl_tree[id].ob_head = -1;
        pl_tree[id].ob_tail = -1;
        pl_tree[id].ob_type = G_STRING;
        pl_tree[id].ob_flags = OF_SELECTABLE | OF_EXIT;
        pl_tree[id].ob_state = OS_NORMAL;
        pl_tree[id].ob_spec.free_string = pl_row_text[i];
        pl_tree[id].ob_x = 8;
        pl_tree[id].ob_y = 6 + (int16_t)(i * row_h);
        pl_tree[id].ob_width = list_w;
        pl_tree[id].ob_height = row_h;
    }

    int16_t half_h = (PL_VISIBLE_ROWS * row_h) / 2;

    pl_tree[PL_BTN_UP].ob_next = PL_BTN_DOWN;
    pl_tree[PL_BTN_UP].ob_head = -1;
    pl_tree[PL_BTN_UP].ob_tail = -1;
    pl_tree[PL_BTN_UP].ob_type = G_BUTTON;
    pl_tree[PL_BTN_UP].ob_flags = OF_SELECTABLE | OF_EXIT;
    pl_tree[PL_BTN_UP].ob_state = OS_NORMAL;
    pl_tree[PL_BTN_UP].ob_spec.free_string = "\001"; /* Atari Pfeil hoch */
    pl_tree[PL_BTN_UP].ob_x = 8 + list_w + 4;
    pl_tree[PL_BTN_UP].ob_y = 6;
    pl_tree[PL_BTN_UP].ob_width = sb_w;
    pl_tree[PL_BTN_UP].ob_height = half_h - 2;

    pl_tree[PL_BTN_DOWN].ob_next = PL_BTN_ADD;
    pl_tree[PL_BTN_DOWN].ob_head = -1;
    pl_tree[PL_BTN_DOWN].ob_tail = -1;
    pl_tree[PL_BTN_DOWN].ob_type = G_BUTTON;
    pl_tree[PL_BTN_DOWN].ob_flags = OF_SELECTABLE | OF_EXIT;
    pl_tree[PL_BTN_DOWN].ob_state = OS_NORMAL;
    pl_tree[PL_BTN_DOWN].ob_spec.free_string = "\002"; /* Atari Pfeil runter */
    pl_tree[PL_BTN_DOWN].ob_x = 8 + list_w + 4;
    pl_tree[PL_BTN_DOWN].ob_y = 6 + half_h + 2;
    pl_tree[PL_BTN_DOWN].ob_width = sb_w;
    pl_tree[PL_BTN_DOWN].ob_height = half_h - 2;

    int16_t bar_y = 6 + PL_VISIBLE_ROWS * row_h + 6;
    struct
    {
        int idx;
        char *label;
        int16_t x, w;
    } pl_btns[] = {
        {PL_BTN_ADD, "+", 8, 48},
        {PL_BTN_REM, "-", 62, 48},
        {PL_BTN_MVUP, "Up", 124, 56},
        {PL_BTN_MVDN, "Dn", 186, 56},
        {PL_BTN_SAVE, "Save", 356, 72}};

    for (int i = 0; i < 5; ++i)
    {
        int id = pl_btns[i].idx;
        pl_tree[id].ob_next = (id == PL_BTN_SAVE) ? PL_ROOT : (id + 1);
        pl_tree[id].ob_head = -1;
        pl_tree[id].ob_tail = -1;
        pl_tree[id].ob_type = G_BUTTON;
        pl_tree[id].ob_flags = OF_SELECTABLE | OF_EXIT | ((id == PL_BTN_SAVE) ? OF_LASTOB : 0);
        pl_tree[id].ob_state = OS_NORMAL;
        pl_tree[id].ob_spec.free_string = pl_btns[i].label;
        pl_tree[id].ob_x = pl_btns[i].x;
        pl_tree[id].ob_y = bar_y;
        pl_tree[id].ob_width = pl_btns[i].w;
        pl_tree[id].ob_height = 24;
    }
}

static void redraw_tree_window(int16_t hdl, OBJECT *tree, int16_t start_obj, const GRECT *clip)
{
    if (hdl < 0)
        return;

    GRECT r, box;
    wind_update(BEG_UPDATE);
    graf_mouse(M_OFF, NULL);

    wind_get_grect(hdl, WF_FIRSTXYWH, &box);
    while (box.g_w > 0 && box.g_h > 0)
    {
        if (rc_intersect(clip, &box))
        {
            r = box;
            objc_draw(tree, start_obj, MAX_DEPTH, r.g_x, r.g_y, r.g_w, r.g_h);
        }
        wind_get_grect(hdl, WF_NEXTXYWH, &box);
    }

    graf_mouse(M_ON, NULL);
    wind_update(END_UPDATE);
}

static void pl_sync_and_redraw(int ensure_current_visible)
{
    if (ensure_current_visible && pl->count > 0)
    {
        if (pl->current < pl_scroll_top)
            pl_scroll_top = pl->current;
        else if (pl->current >= pl_scroll_top + PL_VISIBLE_ROWS)
            pl_scroll_top = pl->current - PL_VISIBLE_ROWS + 1;
    }

    if (pl_scroll_top > pl->count - PL_VISIBLE_ROWS)
        pl_scroll_top = pl->count - PL_VISIBLE_ROWS;
    if (pl_scroll_top < 0)
        pl_scroll_top = 0;

    for (int i = 0; i < PL_VISIBLE_ROWS; ++i)
    {
        int idx = pl_scroll_top + i;
        int obj = PL_ROW_FIRST + i;

        if (idx < pl->count)
        {
            const char *display_name = pl->labels[idx];
            int is_playing = (idx == pl->current);
            int is_sel = (idx == pl_selected);

            snprintf(pl_row_text[i], sizeof(pl_row_text[i]), "%c%03d. %-45.45s",
                     is_playing ? '>' : ' ', idx + 1, display_name);
            pl_tree[obj].ob_state = is_sel ? OS_SELECTED : OS_NORMAL;
            pl_tree[obj].ob_flags = OF_SELECTABLE | OF_EXIT;
        }

        else
        {
            snprintf(pl_row_text[i], sizeof(pl_row_text[i]), "%-52s", "");
            pl_tree[obj].ob_state = OS_NORMAL;
            pl_tree[obj].ob_flags = OF_NONE;
        }
    }
    if (win_pl_hdl >= 0)
    {
        redraw_tree_window(win_pl_hdl, pl_tree, PL_ROOT, &win_pl_work);
    }
}
static void toggle_playlist_window(void)
{
    if (win_pl_hdl >= 0)
    {
        wind_close(win_pl_hdl);
        wind_delete(win_pl_hdl);
        win_pl_hdl = -1;
        ui_tree[OBJ_BTN_LIST].ob_state = OS_NORMAL;
        redraw_tree_window(win_hdl, ui_tree, OBJ_BTN_LIST, &win_work);
        return;
    }
    GRECT desk, outer, inner;
    wind_get_grect(0, WF_WORKXYWH, &desk);
    inner.g_x = 0;
    inner.g_y = 0;
    inner.g_w = pl_tree[PL_ROOT].ob_width;
    inner.g_h = pl_tree[PL_ROOT].ob_height;
    int16_t kind = NAME | CLOSER | MOVER;
    wind_calc_grect(WC_BORDER, kind, &inner, &outer);
    /* Direkt unter dem Hauptfenster platzieren (oder zentriert, falls zu tief) */
    GRECT main_outer;
    wind_get_grect(win_hdl, WF_CURRXYWH, &main_outer);
    outer.g_x = main_outer.g_x;
    outer.g_y = main_outer.g_y + main_outer.g_h + 6;
    if (outer.g_y + outer.g_h > desk.g_y + desk.g_h)
        outer.g_y = desk.g_y + (desk.g_h - outer.g_h) / 2;
    win_pl_hdl = wind_create_grect(kind, &outer);
    if (win_pl_hdl < 0)
        return;
    wind_set_str(win_pl_hdl, WF_NAME, " Playlist ");
    wind_open_grect(win_pl_hdl, &outer);
    wind_get_grect(win_pl_hdl, WF_WORKXYWH, &win_pl_work);
    pl_tree[PL_ROOT].ob_x = win_pl_work.g_x;
    pl_tree[PL_ROOT].ob_y = win_pl_work.g_y;
    ui_tree[OBJ_BTN_LIST].ob_state = OS_SELECTED;
    redraw_tree_window(win_hdl, ui_tree, OBJ_BTN_LIST, &win_work);
    pl_sync_and_redraw(1);
}
static void ui_sync_and_redraw(int full_redraw)
{
    const Mp3Status *st = mp3_engine_get_status();

    if (!st->track_open)
    {
        snprintf(buf_track, sizeof(buf_track), "%-56s", "No track loaded");
        snprintf(buf_artist, sizeof(buf_artist), "%-56s", "Click [Open...] or drop MP3/M3U");
        snprintf(buf_song, sizeof(buf_song), "%-56s", "");
        snprintf(buf_time, sizeof(buf_time), "%-56s", "00:00 / 00:00");
        snprintf(buf_tech, sizeof(buf_tech), "%-56s", "Ready");
        strcpy(lbl_play, "Play");
    }
    else
    {
        const char *fname = extract_basename(st->current_file);

        snprintf(buf_track, sizeof(buf_track), "Track %d/%d: %-44.44s",
                 st->track_index + 1, st->track_count, fname);

        snprintf(buf_artist, sizeof(buf_artist), "Artist: %-48.48s",
                 st->id3.artist[0] ? st->id3.artist : "Unknown");
        snprintf(buf_song, sizeof(buf_song), "Title:  %-48.48s",
                 st->id3.title[0] ? st->id3.title : fname);

        unsigned int m = st->elapsed_sec / 60U;
        unsigned int s = st->elapsed_sec % 60U;
        unsigned int tm = st->total_sec / 60U;
        unsigned int ts = st->total_sec % 60U;

        snprintf(buf_time, sizeof(buf_time), "Time: %02u:%02u / %02u:%02u   %-20s",
                 m, s, tm, ts, st->paused ? "[PAUSED]" : "");

        unsigned long bw_hz = ((unsigned long)st->sample_rate / 2UL) * st->subbands / 32UL;
        unsigned int bw_int = (unsigned int)(bw_hz / 1000UL);
        unsigned int bw_dec = (unsigned int)((bw_hz % 1000UL) / 100UL);
        const char *ch_str = (st->stereo_mode && st->orig_mode != MAD_MODE_SINGLE_CHANNEL) ? "Stereo" : "Mono";

        uint32_t out_hz    = audio_get_output_hz(st->is_25khz);
        unsigned int r_int = (unsigned int)(out_hz / 1000UL);
        unsigned int r_dec = (unsigned int)(((out_hz % 1000UL) + 50UL) / 100UL);

        char tech_tmp[64];
        snprintf(tech_tmp, sizeof(tech_tmp), "%lu kbps | %u.%u kHz%s | %s | SB:%u (%u.%uk) | %ld/%ld ms",
                 st->bitrate_kbps, r_int, r_dec,
                 audio_is_16bit_xbios() ? " 16b" : "(8b)",
                 ch_str, st->subbands, bw_int, bw_dec,
                 st->last_buf_ms, st->realtime_limit_ms);
        snprintf(buf_tech, sizeof(buf_tech), "%-58s", tech_tmp);

        strcpy(lbl_play,   st->paused ? "Resume" : "Pause");
        snprintf(lbl_rate, sizeof(lbl_rate), "%u.%uk", r_int, r_dec);
        strcpy(lbl_stereo, st->stereo_mode ? "Stereo" : "Mono");
    }

    ui_tree[OBJ_BTN_SHUF].ob_state = pl->shuffle ? OS_SELECTED : OS_NORMAL;

    if (pl->loop == LOOP_ALL)
    {
        strcpy(lbl_loop, "Lp:All");
        ui_tree[OBJ_BTN_LOOP].ob_state = OS_SELECTED;
    }
    else if (pl->loop == LOOP_SINGLE)
    {
        strcpy(lbl_loop, "Lp:One");
        ui_tree[OBJ_BTN_LOOP].ob_state = OS_SELECTED;
    }
    else
    {
        strcpy(lbl_loop, "Loop");
        ui_tree[OBJ_BTN_LOOP].ob_state = OS_NORMAL;
    }

    ui_tree[OBJ_BTN_LIST].ob_state = (win_pl_hdl >= 0) ? OS_SELECTED : OS_NORMAL;

    if (full_redraw)
    {
        redraw_tree_window(win_hdl, ui_tree, OBJ_ROOT, &win_work);
    }
    else
    {
        redraw_tree_window(win_hdl, ui_tree, OBJ_TIME_STR, &win_work);
        redraw_tree_window(win_hdl, ui_tree, OBJ_TECH_STR, &win_work);
    }
}
static void start_playlist_index(int idx)
{
    if (pl->count <= 0)
        return;
    while (idx < pl->count)
    {
        snprintf(buf_time, sizeof(buf_time), "%-56s", "Calculating optimal playback settings...");
        redraw_tree_window(win_hdl, ui_tree, OBJ_TIME_STR, &win_work);
        if (mp3_engine_open_track(pl, idx))
        {
            pl_selected = idx;
            pl->current = idx;
            ui_sync_and_redraw(1);
            pl_sync_and_redraw(1);
            return;
        }
        idx++;
    }
    ui_sync_and_redraw(1);
    pl_sync_and_redraw(0);
}
static void open_file_selector(void)
{
    static char fsel_path[256] = "";
    static char fsel_file[64] = "";
    const Mp3Status *st = mp3_engine_get_status();
    int was_playing = (st->track_open && st->playing && !st->paused);
    if (was_playing)
    {
        mp3_engine_toggle_pause();
        ui_sync_and_redraw(1);
    }
    if (fsel_path[0] == '\0')
    {
        int drv = Dgetdrv();
        fsel_path[0] = (char)('A' + drv);
        fsel_path[1] = ':';
        Dgetpath(&fsel_path[2], drv + 1);
        strcat(fsel_path, "\\*.M*");
    }
    int16_t button = 0;
    wind_update(BEG_UPDATE);
    fsel_exinput(fsel_path, fsel_file, &button, "Select MP3, Folder or M3U");
    wind_update(END_UPDATE);
    if (button == 1)
    {
        char full[256];
        strncpy(full, fsel_path, sizeof(full) - 1);
        full[sizeof(full) - 1] = '\0';
        if (fsel_file[0] != '\0')
        {
            char *bs = strrchr(full, '\\');
            if (bs)
                *(bs + 1) = '\0';
            strncat(full, fsel_file, sizeof(full) - strlen(full) - 1);
        }
        char *fake_argv[2] = {"atarimp3.prg", full};
        int keep_shuf = pl->shuffle;
        int keep_loop = pl->loop;
        playlist_build(pl, 2, fake_argv);
        pl->shuffle = keep_shuf;
        pl->loop = keep_loop;
        if (pl->shuffle && pl->count > 1)
            playlist_shuffle(pl);
        pl_scroll_top = 0;
        start_playlist_index(0);
    }
    else
    {
        if (was_playing)
            mp3_engine_toggle_pause();
        ui_sync_and_redraw(1);
    }
}
static void handle_button_click(int16_t obj)
{
    const Mp3Status *st = mp3_engine_get_status();
    switch (obj)
    {
    case OBJ_BTN_PREV:
        if (pl->count > 0)
            start_playlist_index((pl->current > 0) ? (pl->current - 1) : 0);
        break;
    case OBJ_BTN_REW:
        mp3_engine_seek(-10L);
        ui_sync_and_redraw(0);
        break;
    case OBJ_BTN_PLAY:
        mp3_engine_toggle_pause();
        ui_sync_and_redraw(1);
        break;
    case OBJ_BTN_FWD:
        mp3_engine_seek(10L);
        ui_sync_and_redraw(0);
        break;
    case OBJ_BTN_NEXT:
        if (pl->current + 1 < pl->count)
            start_playlist_index(pl->current + 1);
        else if (pl->loop && pl->count > 0)
            start_playlist_index(0);
        break;
    case OBJ_BTN_OPEN:
        open_file_selector();
        break;
    case OBJ_BTN_RATE:
        mp3_engine_toggle_rate();
        ui_sync_and_redraw(1);
        break;
    case OBJ_BTN_STEREO:
        mp3_engine_toggle_stereo();
        ui_sync_and_redraw(1);
        break;
    case OBJ_BTN_SBM:
        mp3_engine_set_subbands(st->subbands - 1);
        ui_sync_and_redraw(0);
        break;
    case OBJ_BTN_SBP:
        mp3_engine_set_subbands(st->subbands + 1);
        ui_sync_and_redraw(0);
        break;
    case OBJ_BTN_SHUF:
        pl->shuffle = !pl->shuffle;
        if (pl->shuffle && pl->count > 1)
            playlist_shuffle(pl);
        ui_sync_and_redraw(1);
        pl_sync_and_redraw(1);
        break;
    case OBJ_BTN_LOOP:
        pl->loop = (pl->loop + 1) % 3;
        ui_sync_and_redraw(1);
        break;
    case OBJ_BTN_LIST:
        toggle_playlist_window();
        break;
    }
}
static void playlist_add_dialog(void)
{
    static char add_path[256] = "";
    static char add_file[64] = "";

    const Mp3Status *st = mp3_engine_get_status();
    int was_playing = (st->track_open && st->playing && !st->paused);
    if (was_playing)
    {
        mp3_engine_toggle_pause();
        ui_sync_and_redraw(1);
    }

    if (add_path[0] == '\0')
    {
        int drv = Dgetdrv();
        add_path[0] = (char)('A' + drv);
        add_path[1] = ':';
        Dgetpath(&add_path[2], drv + 1);
        strcat(add_path, "\\*.M*");
    }

    int16_t button = 0;
    wind_update(BEG_UPDATE);
    fsel_exinput(add_path, add_file, &button, "Add MP3, Folder or M3U");
    wind_update(END_UPDATE);

    int prev_count = pl->count;
    if (button == 1)
    {
        char full[256];
        strncpy(full, add_path, sizeof(full) - 1);
        full[sizeof(full) - 1] = '\0';

        if (add_file[0] != '\0')
        {
            char *bs = strrchr(full, '\\');
            if (bs)
                *(bs + 1) = '\0';
            strncat(full, add_file, sizeof(full) - strlen(full) - 1);
        }
        playlist_append_path(pl, full);
    }

    if (was_playing)
        mp3_engine_toggle_pause();

    ui_sync_and_redraw(1);
    pl_sync_and_redraw(0);

    if (prev_count == 0 && pl->count > 0)
        start_playlist_index(0);
}

static void playlist_save_dialog(void)
{
    if (pl->count <= 0)
        return;

    static char save_path[256] = "";
    static char save_file[64] = "PLAYLIST.M3U";

    const Mp3Status *st = mp3_engine_get_status();
    int was_playing = (st->track_open && st->playing && !st->paused);
    if (was_playing)
    {
        mp3_engine_toggle_pause();
        ui_sync_and_redraw(1);
    }

    if (save_path[0] == '\0')
    {
        int drv = Dgetdrv();
        save_path[0] = (char)('A' + drv);
        save_path[1] = ':';
        Dgetpath(&save_path[2], drv + 1);
        strcat(save_path, "\\*.M3U");
    }

    int16_t button = 0;
    wind_update(BEG_UPDATE);
    fsel_exinput(save_path, save_file, &button, "Save Playlist (.M3U)");
    wind_update(END_UPDATE);

    if (button == 1 && save_file[0] != '\0')
    {
        char full[256];
        strncpy(full, save_path, sizeof(full) - 1);
        full[sizeof(full) - 1] = '\0';

        char *bs = strrchr(full, '\\');
        if (bs)
            *(bs + 1) = '\0';
        strncat(full, save_file, sizeof(full) - strlen(full) - 1);

        if (!playlist_save_m3u(pl, full))
            form_alert(1, "[3][Could not save playlist!][OK]");
    }

    if (was_playing)
        mp3_engine_toggle_pause();

    ui_sync_and_redraw(1);
    pl_sync_and_redraw(0);
}
static void handle_playlist_click(int16_t obj, int16_t clicks)
{
    if (obj >= PL_ROW_FIRST && obj <= PL_ROW_LAST)
    {
        int target_idx = pl_scroll_top + (obj - PL_ROW_FIRST);
        if (target_idx >= 0 && target_idx < pl->count)
        {
            pl_selected = target_idx;
            if (clicks >= 2)
                start_playlist_index(target_idx);
            else
                pl_sync_and_redraw(0);
        }
    }
    else if (obj == PL_BTN_UP)
    {
        if (pl_scroll_top > 0)
        {
            pl_scroll_top -= 4;
            pl_sync_and_redraw(0);
        }
    }
    else if (obj == PL_BTN_DOWN)
    {
        if (pl_scroll_top + PL_VISIBLE_ROWS < pl->count)
        {
            pl_scroll_top += 4;
            pl_sync_and_redraw(0);
        }
    }
    else if (obj == PL_BTN_ADD)
    {
        playlist_add_dialog();
    }
    else if (obj == PL_BTN_REM)
    {
        if (pl->count > 0 && pl_selected >= 0 && pl_selected < pl->count)
        {
            int removed_idx = pl_selected;
            int was_current = (removed_idx == pl->current);
            const Mp3Status *st = mp3_engine_get_status();
            int was_open = st->track_open;

            playlist_remove(pl, removed_idx);
            if (pl_selected >= pl->count && pl_selected > 0)
                pl_selected = pl->count - 1;

            if (pl->count == 0)
            {
                pl_selected = 0;
                mp3_engine_close_track();
                ui_sync_and_redraw(1);
                pl_sync_and_redraw(0);
            }
            else if (was_current && was_open)
            {
                start_playlist_index(pl->current);
            }
            else
            {
                ui_sync_and_redraw(1);
                pl_sync_and_redraw(0);
            }
        }
    }
    else if (obj == PL_BTN_MVUP)
    {
        if (pl->count > 1 && pl_selected > 0)
        {
            pl_selected = playlist_move(pl, pl_selected, -1);
            ui_sync_and_redraw(1);
            pl_sync_and_redraw(0);
        }
    }
    else if (obj == PL_BTN_MVDN)
    {
        if (pl->count > 1 && pl_selected + 1 < pl->count)
        {
            pl_selected = playlist_move(pl, pl_selected, 1);
            ui_sync_and_redraw(1);
            pl_sync_and_redraw(0);
        }
    }
    else if (obj == PL_BTN_SAVE)
    {
        playlist_save_dialog();
    }
}
int main(int argc, char *argv[])
{
    ap_id = appl_init();
    if (ap_id < 0)
        return 1;
    if (!mp3_engine_init())
    {
        form_alert(1, "[3][Not enough ST- or TT-RAM!][Quit]");
        appl_exit();
        return 1;
    }
    pl = (Playlist *)Mxalloc(sizeof(Playlist), MX_PREFTTRAM);
    if (!pl)
    {
        mp3_engine_shutdown();
        appl_exit();
        return 1;
    }
    playlist_build(pl, argc, argv);
    ui_build_tree();
    pl_build_tree();
    GRECT desk, outer, inner;
    wind_get_grect(0, WF_WORKXYWH, &desk);
    inner.g_x = 0;
    inner.g_y = 0;
    inner.g_w = ui_tree[OBJ_ROOT].ob_width;
    inner.g_h = ui_tree[OBJ_ROOT].ob_height;
    int16_t kind = NAME | CLOSER | MOVER;
    wind_calc_grect(WC_BORDER, kind, &inner, &outer);
    outer.g_x = desk.g_x + (desk.g_w - outer.g_w) / 2;
    outer.g_y = desk.g_y + 2;
    win_hdl = wind_create_grect(kind, &outer);
    if (win_hdl < 0)
    {
        (void)Mfree(pl);
        mp3_engine_shutdown();
        appl_exit();
        return 1;
    }
    wind_set_str(win_hdl, WF_NAME, " Atari 68k MP3 ");
    wind_open_grect(win_hdl, &outer);
    wind_get_grect(win_hdl, WF_WORKXYWH, &win_work);
    ui_tree[OBJ_ROOT].ob_x = win_work.g_x;
    ui_tree[OBJ_ROOT].ob_y = win_work.g_y;
    graf_mouse(ARROW, NULL);
    ui_sync_and_redraw(1);
    if (pl->count > 0)
        start_playlist_index(0);
    int16_t msg[8];
    int16_t mx, my, mbtn, kstate, kreturn, bclicks;
    while (!quit_app)
    {
        int ev_audio = mp3_engine_tick();
        if (ev_audio == 1)
        {
            ui_sync_and_redraw(0);
        }
        else if (ev_audio == 2)
        {
            if (pl->loop == LOOP_SINGLE)
            {
                start_playlist_index(pl->current);
            }
            else if (pl->current + 1 < pl->count)
            {
                start_playlist_index(pl->current + 1);
            }
            else if (pl->loop == LOOP_ALL && pl->count > 0)
            {
                if (pl->shuffle && pl->count > 1)
                    playlist_shuffle(pl);
                start_playlist_index(0);
            }
            else
            {
                mp3_engine_close_track();
                ui_sync_and_redraw(1);
                pl_sync_and_redraw(0);
            }
        }

        int16_t events = evnt_multi(
            MU_MESAG | MU_BUTTON | MU_KEYBD | MU_TIMER,
            2, 1, 1,
            0, 0, 0, 0, 0,
            0, 0, 0, 0, 0,
            msg,
            15,
            &mx, &my, &mbtn, &kstate, &kreturn, &bclicks);
        if (events & MU_MESAG)
        {
            switch (msg[0])
            {
            case WM_REDRAW:
                if (msg[3] == win_hdl)
                    redraw_tree_window(win_hdl, ui_tree, OBJ_ROOT, (GRECT *)&msg[4]);
                else if (msg[3] == win_pl_hdl)
                    redraw_tree_window(win_pl_hdl, pl_tree, PL_ROOT, (GRECT *)&msg[4]);
                break;
            case WM_TOPPED:
                wind_set(msg[3], WF_TOP, 0, 0, 0, 0);
                break;
            case WM_MOVED:
                if (msg[3] == win_hdl)
                {
                    wind_set_grect(win_hdl, WF_CURRXYWH, (GRECT *)&msg[4]);
                    wind_get_grect(win_hdl, WF_WORKXYWH, &win_work);
                    ui_tree[OBJ_ROOT].ob_x = win_work.g_x;
                    ui_tree[OBJ_ROOT].ob_y = win_work.g_y;
                }
                else if (msg[3] == win_pl_hdl)
                {
                    wind_set_grect(win_pl_hdl, WF_CURRXYWH, (GRECT *)&msg[4]);
                    wind_get_grect(win_pl_hdl, WF_WORKXYWH, &win_pl_work);
                    pl_tree[PL_ROOT].ob_x = win_pl_work.g_x;
                    pl_tree[PL_ROOT].ob_y = win_pl_work.g_y;
                }
                break;
            case WM_CLOSED:
                if (msg[3] == win_pl_hdl)
                {
                    toggle_playlist_window();
                }
                else if (msg[3] == win_hdl)
                {
                    quit_app = 1;
                }
                break;
            case AP_TERM:
                quit_app = 1;
                break;
            case 0x4711: /* VA_START */
            {
                uint32_t ptr_val = ((uint32_t)(uint16_t)msg[3] << 16) | (uint32_t)(uint16_t)msg[4];
                const char *va_cmd = (const char *)ptr_val;
                if (va_cmd && va_cmd[0] != '\0')
                {
                    int keep_shuf = pl->shuffle;
                    int keep_loop = pl->loop;
                    memset(pl, 0, sizeof(Playlist));
                    pl->shuffle = keep_shuf;
                    pl->loop = keep_loop;
                    playlist_add_commandline(pl, va_cmd);
                    if (pl->shuffle && pl->count > 1)
                        playlist_shuffle(pl);
                    pl_scroll_top = 0;
                    if (pl->count > 0)
                        start_playlist_index(0);
                }
                break;
            }
            }
        }
        if (events & MU_BUTTON)
        {
            int16_t clicked_win = wind_find(mx, my);
            if (clicked_win == win_hdl)
            {
                int16_t obj = objc_find(ui_tree, OBJ_ROOT, MAX_DEPTH, mx, my);
                if (obj >= OBJ_BTN_PREV && obj <= OBJ_BTN_LIST)
                {
                    if (obj != OBJ_BTN_SHUF && obj != OBJ_BTN_LOOP && obj != OBJ_BTN_LIST)
                    {
                        ui_tree[obj].ob_state |= OS_SELECTED;
                        redraw_tree_window(win_hdl, ui_tree, obj, &win_work);
                        evnt_timer(40);
                        ui_tree[obj].ob_state &= ~OS_SELECTED;
                        redraw_tree_window(win_hdl, ui_tree, obj, &win_work);
                    }
                    handle_button_click(obj);
                }
            }
            else if (win_pl_hdl >= 0 && clicked_win == win_pl_hdl)
            {
                int16_t obj = objc_find(pl_tree, PL_ROOT, MAX_DEPTH, mx, my);
                if (obj >= PL_ROW_FIRST && obj <= PL_BTN_SAVE)
                {
                    handle_playlist_click(obj, bclicks);
                }
            }
        }
        if (events & MU_KEYBD)
        {
            uint8_t ascii = (uint8_t)(kreturn & 0xff);
            uint8_t scancode = (uint8_t)((kreturn >> 8) & 0xff);
            if (ascii == 27)
                quit_app = 1;
            else if (ascii == 32)
                handle_button_click(OBJ_BTN_PLAY);
            else if (scancode == 0x4B)
                handle_button_click(OBJ_BTN_REW);
            else if (scancode == 0x4D)
                handle_button_click(OBJ_BTN_FWD);
            else if (scancode == 0x48)
                handle_playlist_click(PL_BTN_UP,1);
            else if (scancode == 0x50)
                handle_playlist_click(PL_BTN_DOWN,1);
            else if (ascii == '+')
                handle_button_click(OBJ_BTN_SBP);
            else if (ascii == '-')
                handle_button_click(OBJ_BTN_SBM);
            else if (ascii == 'f' || ascii == 'F')
                handle_button_click(OBJ_BTN_RATE);
            else if (ascii == 's' || ascii == 'S')
                handle_button_click(OBJ_BTN_STEREO);
            else if (ascii == 'n' || ascii == 'N')
                handle_button_click(OBJ_BTN_NEXT);
            else if (ascii == 'p' || ascii == 'P')
                handle_button_click(OBJ_BTN_PREV);
            else if (ascii == 'o' || ascii == 'O')
                handle_button_click(OBJ_BTN_OPEN);
            else if (ascii == 'l' || ascii == 'L')
                handle_button_click(OBJ_BTN_LIST);
        }
    }
    mp3_engine_close_track();
    if (win_pl_hdl >= 0)
    {
        wind_close(win_pl_hdl);
        wind_delete(win_pl_hdl);
    }
    if (win_hdl >= 0)
    {
        wind_close(win_hdl);
        wind_delete(win_hdl);
    }
    (void)Mfree(pl);
    mp3_engine_shutdown();
    appl_exit();
    return 0;
}