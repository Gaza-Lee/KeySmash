#ifndef KEYSOUND_PACK_H
#define KEYSOUND_PACK_H

#include <linux/input.h>
#include <stddef.h>
#include <stdint.h>

#define PACK_MAX_SEGMENTS 255
#define PACK_NAME_CAPACITY 96
#define PACK_AUDIO_FILE_CAPACITY 256

typedef struct {
    uint32_t start_ms;
    uint32_t end_ms;
} PackSegment;

typedef struct {
    char name[PACK_NAME_CAPACITY];
    char audio_file[PACK_AUDIO_FILE_CAPACITY];
    PackSegment segments[PACK_MAX_SEGMENTS];
    /* Zero is unmapped; other values are the segment index plus one. */
    uint8_t key_segments[KEY_CNT];
    uint16_t segment_count;
    uint16_t mapped_key_count;
    float volume;
} SoundPack;

int pack_load(SoundPack *pack, const char *pack_dir, char *error, size_t error_size);
size_t pack_key_name_count(void);
const char *pack_key_name_at(size_t index);

#endif
