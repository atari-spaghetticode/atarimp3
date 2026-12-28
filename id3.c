#include <mint/osbind.h>
#include <string.h>
#include <stdio.h>
#include "id3.h"

static char unicode_to_atari(uint32_t cp)
{
    if (cp >= 32 && cp <= 126)
        return (char)cp;

    switch (cp)
    {
    case 0x00C4:
        return (char)0x8E; /* Ä */
    case 0x00D6:
        return (char)0x99; /* Ö */
    case 0x00DC:
        return (char)0x9A; /* Ü */
    case 0x00E4:
        return (char)0x84; /* ä */
    case 0x00F6:
        return (char)0x94; /* ö */
    case 0x00FC:
        return (char)0x81; /* ü */
    case 0x00DF:
        return (char)0x9E; /* ß */
    case 0x00C9:
        return (char)0x90; /* É */
    case 0x00E0:
        return (char)0x85; /* à */
    case 0x00E1:
        return (char)0xA0; /* á */
    case 0x00E2:
        return (char)0x83; /* â */
    case 0x00E7:
        return (char)0x87; /* ç */
    case 0x00E8:
        return (char)0x8A; /* è */
    case 0x00E9:
        return (char)0x82; /* é */
    case 0x00EA:
        return (char)0x88; /* ê */
    case 0x00F1:
        return (char)0xA4; /* ñ */
    case 0x00F3:
        return (char)0xA2; /* ó */
    case 0x00F4:
        return (char)0x93; /* ô */
    case 0x00F9:
        return (char)0x97; /* ù */
    case 0x00FA:
        return (char)0xA3; /* ú */
    case 0x00FB:
        return (char)0x96; /* û */
    case 0x00A9:
        return (char)0xBD; /* © */
    case 0x00AE:
        return (char)0xBE; /* ® */
    case 0x00B0:
        return (char)0xF8; /* ° */
    case 0x2013:
    case 0x2014:
    case 0x2212:
        return '-';
    case 0x2018:
    case 0x2019:
    case 0x201A:
        return '\'';
    case 0x201C:
    case 0x201D:
    case 0x201E:
        return '"';
    case 0x2026:
        return '.';
    default:
        return '_';
    }
}

static void latin1_to_atari_inplace(char *s)
{
    for (; *s != '\0'; ++s)
    {
        uint8_t c = (uint8_t)*s;
        if (c >= 0x80)
            *s = unicode_to_atari((uint32_t)c);
    }
}

static void extract_id3v2_text(const uint8_t *src, uint32_t len, char *dst, size_t dst_max)
{
    if (len <= 1 || dst_max == 0)
    {
        dst[0] = '\0';
        return;
    }

    uint8_t encoding = src[0];
    const uint8_t *p = src + 1;
    uint32_t rem = len - 1;
    size_t out = 0;

    if (encoding == 1 || encoding == 2)
    {
        int le = 1;
        if (rem >= 2 && p[0] == 0xFF && p[1] == 0xFE)
        {
            le = 1;
            p += 2;
            rem -= 2;
        }
        else if (rem >= 2 && p[0] == 0xFE && p[1] == 0xFF)
        {
            le = 0;
            p += 2;
            rem -= 2;
        }

        for (uint32_t i = 0; i + 1 < rem && out + 1 < dst_max; i += 2)
        {
            uint16_t cp = le ? ((uint16_t)p[i] | ((uint16_t)p[i + 1] << 8))
                             : (((uint16_t)p[i] << 8) | (uint16_t)p[i + 1]);
            if (cp == 0)
                break;
            dst[out++] = (cp < 32) ? ' ' : unicode_to_atari(cp);
        }
    }
    else if (encoding == 3)
    {
        uint32_t i = 0;
        while (i < rem && out + 1 < dst_max)
        {
            uint8_t b0 = p[i];
            if (b0 == 0)
                break;

            if (b0 < 0x80)
            {
                dst[out++] = (b0 < 32) ? ' ' : (char)b0;
                i += 1;
            }
            else if ((b0 & 0xE0) == 0xC0 && i + 1 < rem)
            {
                uint32_t cp = ((uint32_t)(b0 & 0x1F) << 6) | (uint32_t)(p[i + 1] & 0x3F);
                dst[out++] = unicode_to_atari(cp);
                i += 2;
            }
            else if ((b0 & 0xF0) == 0xE0 && i + 2 < rem)
            {
                uint32_t cp = ((uint32_t)(b0 & 0x0F) << 12) |
                              ((uint32_t)(p[i + 1] & 0x3F) << 6) |
                              (uint32_t)(p[i + 2] & 0x3F);
                dst[out++] = unicode_to_atari(cp);
                i += 3;
            }
            else if ((b0 & 0xF8) == 0xF0 && i + 3 < rem)
            {
                dst[out++] = '_';
                i += 4;
            }
            else
            {
                i += 1;
            }
        }
    }
    else
    {
        for (uint32_t i = 0; i < rem && out + 1 < dst_max; ++i)
        {
            if (p[i] == 0)
                break;
            dst[out++] = (p[i] < 32) ? ' ' : unicode_to_atari((uint32_t)p[i]);
        }
    }
    dst[out] = '\0';
}

static void print_id3v1_tag(int16_t fh, long file_size)
{
    if (file_size < 128L)
        return;

    if (Fseek(file_size - 128L, fh, 0) >= 0)
    {
        uint8_t tag[128];
        if (Fread(fh, 128L, tag) == 128L && tag[0] == 'T' && tag[1] == 'A' && tag[2] == 'G')
        {
            char title[31], artist[31], album[31], year[5];
            memcpy(title, &tag[3], 30);
            title[30] = '\0';
            memcpy(artist, &tag[33], 30);
            artist[30] = '\0';
            memcpy(album, &tag[63], 30);
            album[30] = '\0';
            memcpy(year, &tag[93], 4);
            year[4] = '\0';

            for (int i = 29; i >= 0 && (title[i] == ' ' || title[i] == '\0'); --i)
                title[i] = '\0';
            for (int i = 29; i >= 0 && (artist[i] == ' ' || artist[i] == '\0'); --i)
                artist[i] = '\0';
            for (int i = 29; i >= 0 && (album[i] == ' ' || album[i] == '\0'); --i)
                album[i] = '\0';

            latin1_to_atari_inplace(title);
            latin1_to_atari_inplace(artist);
            latin1_to_atari_inplace(album);

            char line[128];
            if (artist[0] != '\0' || title[0] != '\0')
            {
                sprintf(line, "ID3v1: %s - %s\r\n",
                        artist[0] ? artist : "Unbekannt",
                        title[0] ? title : "Unbekannt");
                (void)Cconws(line);
            }
            if (album[0] != '\0')
            {
                sprintf(line, "Album: %s (%s)\r\n", album, year[0] ? year : "----");
                (void)Cconws(line);
            }
        }
    }
}

void parse_id3_tags(int16_t fh)
{
    long file_size = Fseek(0L, fh, 2);
    (void)Fseek(0L, fh, 0);

    uint8_t hdr[10];
    if (Fread(fh, 10L, hdr) != 10L)
    {
        (void)Fseek(0L, fh, 0);
        return;
    }

    if (hdr[0] == 'I' && hdr[1] == 'D' && hdr[2] == '3' &&
        (hdr[6] & 0x80) == 0 && (hdr[7] & 0x80) == 0 &&
        (hdr[8] & 0x80) == 0 && (hdr[9] & 0x80) == 0)
    {
        uint8_t ver_major = hdr[3];
        uint8_t flags = hdr[5];
        uint32_t tag_size = ((uint32_t)(hdr[6] & 0x7F) << 21) |
                            ((uint32_t)(hdr[7] & 0x7F) << 14) |
                            ((uint32_t)(hdr[8] & 0x7F) << 7) |
                            (uint32_t)(hdr[9] & 0x7F);

        uint32_t audio_offset = 10UL + tag_size + ((flags & 0x10) ? 10UL : 0UL);

        if (file_size > 0 && (long)audio_offset >= file_size)
        {
            (void)Fseek(0L, fh, 0);
            return;
        }

        char title[64] = {0};
        char artist[64] = {0};
        char album[64] = {0};
        char year[8] = {0};

        uint32_t limit = (tag_size < 4096UL) ? tag_size : 4096UL;
        uint32_t pos = 0;

        if ((flags & 0x40) && ver_major >= 3 && limit >= 4)
        {
            uint8_t ext[4];
            if (Fread(fh, 4L, ext) == 4L)
            {
                uint32_t ext_size = (ver_major == 4)
                                        ? (((uint32_t)(ext[0] & 0x7F) << 21) | ((uint32_t)(ext[1] & 0x7F) << 14) |
                                           ((uint32_t)(ext[2] & 0x7F) << 7) | (uint32_t)(ext[3] & 0x7F))
                                        : (((uint32_t)ext[0] << 24) | ((uint32_t)ext[1] << 16) |
                                           ((uint32_t)ext[2] << 8) | (uint32_t)ext[3]);
                if (ext_size >= 4 && ext_size < limit)
                {
                    (void)Fseek((long)(10UL + ext_size), fh, 0);
                    pos = ext_size;
                }
            }
        }

        while (ver_major >= 3 && pos + 10 <= limit)
        {
            uint8_t fhdr[10];
            if (Fread(fh, 10L, fhdr) != 10L || fhdr[0] == 0)
                break;

            uint32_t fsize;
            if (ver_major == 4)
            {
                fsize = ((uint32_t)(fhdr[4] & 0x7F) << 21) |
                        ((uint32_t)(fhdr[5] & 0x7F) << 14) |
                        ((uint32_t)(fhdr[6] & 0x7F) << 7) |
                        (uint32_t)(fhdr[7] & 0x7F);
            }
            else
            {
                fsize = ((uint32_t)fhdr[4] << 24) |
                        ((uint32_t)fhdr[5] << 16) |
                        ((uint32_t)fhdr[6] << 8) |
                        (uint32_t)fhdr[7];
            }

            if (fsize == 0 || pos + 10 + fsize > limit)
                break;

            int is_tit2 = (memcmp(fhdr, "TIT2", 4) == 0);
            int is_tpe1 = (memcmp(fhdr, "TPE1", 4) == 0);
            int is_talb = (memcmp(fhdr, "TALB", 4) == 0);
            int is_year = (memcmp(fhdr, "TYER", 4) == 0 || memcmp(fhdr, "TDRC", 4) == 0);

            if (is_tit2 || is_tpe1 || is_talb || is_year)
            {
                uint8_t text_buf[128];
                uint32_t to_read = (fsize < sizeof(text_buf)) ? fsize : sizeof(text_buf);
                if (Fread(fh, (long)to_read, text_buf) == (long)to_read)
                {
                    if (is_tit2)
                        extract_id3v2_text(text_buf, to_read, title, sizeof(title));
                    else if (is_tpe1)
                        extract_id3v2_text(text_buf, to_read, artist, sizeof(artist));
                    else if (is_talb)
                        extract_id3v2_text(text_buf, to_read, album, sizeof(album));
                    else if (is_year)
                        extract_id3v2_text(text_buf, to_read, year, sizeof(year));
                }
                if (fsize > to_read)
                    (void)Fseek((long)(fsize - to_read), fh, 1);
            }
            else
            {
                (void)Fseek((long)fsize, fh, 1);
            }

            pos += 10 + fsize;
        }

        if (artist[0] != '\0' || title[0] != '\0')
        {
            char line[160];
            sprintf(line, "ID3v2: %s - %s\r\n",
                    artist[0] ? artist : "Unbekannt",
                    title[0] ? title : "Unbekannt");
            (void)Cconws(line);

            if (album[0] != '\0')
            {
                sprintf(line, "Album: %s (%s)\r\n", album, year[0] ? year : "----");
                (void)Cconws(line);
            }
        }

        /* Direkt hinter den ID3v2-Tag (und hinter eventuelle Coverbilder) positionieren! */
        (void)Fseek((long)audio_offset, fh, 0);
        return;
    }

    /* Fallback auf ID3v1 am Dateiende und danach sauber auf Dateianfang zurück */
    print_id3v1_tag(fh, file_size);
    (void)Fseek(0L, fh, 0);
}