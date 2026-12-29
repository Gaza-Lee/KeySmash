#ifndef KEYSMASH_LIBRARY_H
#define KEYSMASH_LIBRARY_H

#include "pack.h"

#include <stddef.h>
#include <stdint.h>

#define SOUND_ID_CAPACITY 64
#define SOUND_MAX_ENTRIES 128
#define SOUND_IMPORT_MAX_MS 5000U
#define SOUND_IMPORT_MAX_BYTES (32U * 1024U * 1024U)
#define SOUND_DEFAULT_ID "oreo"
#define SOUND_DEFAULT_NAME "Real Oreo Soft"
#define SOUND_DEFAULT_VOLUME_PERCENT 100U
#define SOUND_MAX_VOLUME_PERCENT 400000U

typedef struct {
    char id[SOUND_ID_CAPACITY];
    char name[PACK_NAME_CAPACITY];
    int built_in;
} SoundEntry;

typedef struct {
    char builtin_root[4096];
    char sounds_root[4096];
    SoundEntry entries[SOUND_MAX_ENTRIES];
    size_t count;
} SoundLibrary;

int soundlib_scan(SoundLibrary *library, char *error, size_t error_size);
const SoundEntry *soundlib_find(const SoundLibrary *library, const char *query);
const SoundEntry *soundlib_find_id(const SoundLibrary *library, const char *id);
/* Storage locations: the data dir holds packs/ and sounds/ (imported), the
   config dir holds the selection and volume. */
int soundlib_data_dir(char *path, size_t path_size, char *error, size_t error_size);
int soundlib_config_dir(char *path, size_t path_size, char *error, size_t error_size);
/* Recursively remove a directory tree and everything in it. */
int soundlib_remove_tree(const char *path, char *error, size_t error_size);

/* Selected ID, falling back to the default (or the first entry) when unset/missing. */
int soundlib_selected_id(const SoundLibrary *library, char id[SOUND_ID_CAPACITY],
                         char *error, size_t error_size);
int soundlib_save_selected(const char *id, char *error, size_t error_size);
/* Parse a whole-number percentage "65" or "65%" (0 to 400000). */
int soundlib_parse_volume(const char *text, unsigned int *percent);
/* Overall whole-number volume percentage; defaults to 100 when unset/invalid. */
unsigned int soundlib_volume_percent(void);
int soundlib_save_volume_percent(unsigned int percent, char *error, size_t error_size);
int soundlib_pack_path(const SoundLibrary *library, const SoundEntry *entry,
                       char *path, size_t path_size, char *error, size_t error_size);
int soundlib_import(const SoundLibrary *library, const char *source_file,
                    const char *requested_name, SoundEntry *imported,
                    uint32_t *duration_ms, char *error, size_t error_size);
/* Returns 1 when the selected sound was removed and reset to the default. */
int soundlib_remove(const SoundLibrary *library, const char *query,
                    char removed_id[SOUND_ID_CAPACITY], int *was_selected,
                    char *error, size_t error_size);

#endif
