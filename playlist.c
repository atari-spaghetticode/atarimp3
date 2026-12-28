#include <stdint.h>
#include <mint/osbind.h>
#include <string.h>
#include <ctype.h>
#include "playlist.h"

static int has_extension_ci(const char *path, const char *ext)
{
    size_t plen = strlen(path);
    size_t elen = strlen(ext);
    if (plen < elen) return 0;

    const char *p = path + (plen - elen);
    for (size_t i = 0; i < elen; ++i) {
        if (tolower((unsigned char)p[i]) != tolower((unsigned char)ext[i])) {
            return 0;
        }
    }
    return 1;
}

static void extract_dir_prefix(const char *filepath, char *dir_out, size_t max_len)
{
    const char *last_slash = strrchr(filepath, '/');
    const char *last_bslash = strrchr(filepath, '\\');
    const char *sep = (last_slash > last_bslash) ? last_slash : last_bslash;

    if (!sep) {
        dir_out[0] = '\0';
        return;
    }

    size_t len = (size_t)(sep - filepath) + 1;
    if (len >= max_len) len = max_len - 1;
    memcpy(dir_out, filepath, len);
    dir_out[len] = '\0';
}

static void playlist_add(Playlist *pl, const char *path)
{
    if (pl->count >= MAX_PLAYLIST_ITEMS || !path || path[0] == '\0') return;
    strncpy(pl->paths[pl->count], path, MAX_PATH_LEN - 1);
    pl->paths[pl->count][MAX_PATH_LEN - 1] = '\0';
    pl->count++;
}

static void playlist_add_wildcard(Playlist *pl, const char *pattern)
{
    char dir[MAX_PATH_LEN];
    extract_dir_prefix(pattern, dir, sizeof(dir));

    _DTA dta;
    _DTA *old_dta = Fgetdta();
    Fsetdta(&dta);

    int res = Fsfirst(pattern, 0);
    while (res == 0 && pl->count < MAX_PLAYLIST_ITEMS) {
        char full[MAX_PATH_LEN];
        strncpy(full, dir, sizeof(full) - 1);
        full[sizeof(full) - 1] = '\0';
        strncat(full, dta.dta_name, sizeof(full) - strlen(full) - 1);

        playlist_add(pl, full);
        res = Fsnext();
    }

    Fsetdta(old_dta);
}

static void playlist_add_m3u(Playlist *pl, const char *m3u_path)
{
    long fh = Fopen(m3u_path, 0);
    if (fh < 0) return;

    char base_dir[MAX_PATH_LEN];
    extract_dir_prefix(m3u_path, base_dir, sizeof(base_dir));

    char buf[512];
    char line[MAX_PATH_LEN];
    size_t lpos = 0;

    long n;
    while ((n = Fread((int16_t)fh, (long)sizeof(buf), buf)) > 0) {
        for (long i = 0; i < n; ++i) {
            char c = buf[i];
            if (c == '\r' || c == '\n') {
                if (lpos > 0) {
                    line[lpos] = '\0';
                    char *p = line;
                    while (*p == ' ' || *p == '\t') p++;

                    if (*p != '\0' && *p != '#') {
                        int is_abs = (p[0] == '/' || p[0] == '\\' || (p[0] != '\0' && p[1] == ':'));
                        if (!is_abs && base_dir[0] != '\0') {
                            char full[MAX_PATH_LEN];
                            strncpy(full, base_dir, sizeof(full) - 1);
                            full[sizeof(full) - 1] = '\0';
                            strncat(full, p, sizeof(full) - strlen(full) - 1);
                            playlist_add(pl, full);
                        } else {
                            playlist_add(pl, p);
                        }
                    }
                    lpos = 0;
                }
            } else if (lpos + 1 < sizeof(line)) {
                line[lpos++] = c;
            }
        }
    }

    if (lpos > 0) {
        line[lpos] = '\0';
        char *p = line;
        while (*p == ' ' || *p == '\t') p++;
        if (*p != '\0' && *p != '#') {
            playlist_add(pl, p);
        }
    }

    (void)Fclose((int16_t)fh);
}

void playlist_shuffle(Playlist *pl)
{
    if (pl->count <= 1) return;

    char tmp[MAX_PATH_LEN];
    for (int i = pl->count - 1; i > 0; --i) {
        uint32_t rnd = (uint32_t)Random();
        int j = (int)(rnd % (uint32_t)(i + 1));
        if (i != j) {
            memcpy(tmp, pl->paths[i], MAX_PATH_LEN);
            memcpy(pl->paths[i], pl->paths[j], MAX_PATH_LEN);
            memcpy(pl->paths[j], tmp, MAX_PATH_LEN);
        }
    }
}

void playlist_build(Playlist *pl, int argc, char *argv[])
{
    memset(pl, 0, sizeof(Playlist));

    for (int i = 1; i < argc; ++i) {
        const char *arg = argv[i];
        if (strcmp(arg, "-s") == 0 || strcmp(arg, "-S") == 0) {
            pl->shuffle = 1;
        } else if (strcmp(arg, "-l") == 0 || strcmp(arg, "-L") == 0) {
            pl->loop = 1;
        } else if (strchr(arg, '*') != NULL || strchr(arg, '?') != NULL) {
            playlist_add_wildcard(pl, arg);
        } else if (has_extension_ci(arg, ".m3u")) {
            playlist_add_m3u(pl, arg);
        } else {
            playlist_add(pl, arg);
        }
    }

    if (pl->shuffle && pl->count > 1) {
        playlist_shuffle(pl);
    }
}

