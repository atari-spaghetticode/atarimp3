#ifndef ID3_H
#define ID3_H

#include <stdint.h>

typedef struct {
    char title[64];
    char artist[64];
    char album[64];
    char year[8];
} Id3Info;

/* Liest ID3v2 (mit ID3v1-Fallback) in out_info (optional) und positioniert
 * den Dateizeiger exakt auf den Beginn der MP3-Audiodaten. */
void parse_id3_tags(int16_t fh, Id3Info *out_info);

#endif /* ID3_H */
