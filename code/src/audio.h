#ifndef KEYSMASH_AUDIO_H
#define KEYSMASH_AUDIO_H

#include "pack.h"

#include <stddef.h>
#include <stdint.h>

typedef struct Audio Audio;

int audio_open(Audio **out, const SoundPack *pack, const char *pack_dir,
               unsigned int volume_percent, char *error, size_t error_size);
void audio_close(Audio *audio);
void audio_play_key(Audio *audio, unsigned int keycode);
void audio_set_volume_percent(Audio *audio, unsigned int percent);
void audio_describe(const Audio *audio, char *buffer, size_t buffer_size);

/* Returns 0 when valid, 1 when longer than the limit, and -1 on decode error. */
int audio_probe_file(const char *path, uint32_t max_duration_ms, uint32_t *duration_ms,
                     char *error, size_t error_size);

#endif
