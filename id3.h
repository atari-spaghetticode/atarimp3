#ifndef ID3_H
#define ID3_H

#include <stdint.h>

/* Liest ID3v2 (mit ID3v1-Fallback), gibt Titel/Interpret/Album aus
 * und positioniert den Dateizeiger exakt auf den Beginn der MP3-Audiodaten. */
void parse_id3_tags(int16_t fh);

#endif /* ID3_H */
