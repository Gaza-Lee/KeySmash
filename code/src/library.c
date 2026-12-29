#include "library.h"

#include "audio.h"
#include "payload.h"

#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>

static void set_error(char *error, size_t size, const char *format, ...)
{
    va_list args;

    if (error == NULL || size == 0) {
        return;
    }
    va_start(args, format);
    (void)vsnprintf(error, size, format, args);
    va_end(args);
}

static int join_path(char *output, size_t output_size, const char *left, const char *right,
                     char *error, size_t error_size)
{
    if (snprintf(output, output_size, "%s/%s", left, right) >= (int)output_size) {
        set_error(error, error_size, "Path is too long");
        return -1;
    }
    return 0;
}

static int ensure_directory(const char *path, char *error, size_t error_size)
{
    char copy[4096];
    char *cursor;

    if (path[0] == '\0' || strlen(path) >= sizeof(copy)) {
        set_error(error, error_size, "Invalid data directory path");
        return -1;
    }
    strcpy(copy, path);
    for (cursor = copy + 1; *cursor != '\0'; ++cursor) {
        if (*cursor == '/') {
            *cursor = '\0';
            if (mkdir(copy, 0755) != 0 && errno != EEXIST) {
                set_error(error, error_size, "Cannot create %s: %s", copy, strerror(errno));
                return -1;
            }
            *cursor = '/';
        }
    }
    if (mkdir(copy, 0755) != 0 && errno != EEXIST) {
        set_error(error, error_size, "Cannot create %s: %s", copy, strerror(errno));
        return -1;
    }
    return 0;
}

static int data_root(char *path, size_t path_size, char *error, size_t error_size)
{
    const char *environment = getenv("KEYSMASH_DATA_DIR");
    const char *base;
    const char *home;
    int written;

    if (environment != NULL && *environment != '\0') {
        written = snprintf(path, path_size, "%s", environment);
    } else {
        base = getenv("XDG_DATA_HOME");
        if (base != NULL && *base != '\0') {
            written = snprintf(path, path_size, "%s/keysmash", base);
        } else {
            home = getenv("HOME");
            if (home == NULL || *home == '\0') {
                set_error(error, error_size, "HOME is not set; cannot locate sound library");
                return -1;
            }
            written = snprintf(path, path_size, "%s/.local/share/keysmash", home);
        }
    }
    if (written < 0 || written >= (int)path_size) {
        set_error(error, error_size, "Sound library path is too long");
        return -1;
    }
    return 0;
}

static int config_root(char *path, size_t path_size, char *error, size_t error_size)
{
    const char *environment = getenv("KEYSMASH_CONFIG_DIR");
    const char *base;
    const char *home;
    int written;

    if (environment != NULL && *environment != '\0') {
        written = snprintf(path, path_size, "%s", environment);
    } else {
        base = getenv("XDG_CONFIG_HOME");
        if (base != NULL && *base != '\0') {
            written = snprintf(path, path_size, "%s/keysmash", base);
        } else {
            home = getenv("HOME");
            if (home == NULL || *home == '\0') {
                set_error(error, error_size, "HOME is not set; cannot locate selection");
                return -1;
            }
            written = snprintf(path, path_size, "%s/.config/keysmash", home);
        }
    }
    if (written < 0 || written >= (int)path_size) {
        set_error(error, error_size, "Configuration path is too long");
        return -1;
    }
    return 0;
}

static int directory_accessible(const char *path)
{
    DIR *directory = opendir(path);

    if (directory == NULL) {
        return 0;
    }
    (void)closedir(directory);
    return 1;
}

static int directory_has_packs(const char *path)
{
    DIR *directory = opendir(path);
    struct dirent *item;
    struct stat status;
    char child[4096];
    int found = 0;

    if (directory == NULL) {
        return 0;
    }
    while (!found && (item = readdir(directory)) != NULL) {
        if (item->d_name[0] == '.' ||
            snprintf(child, sizeof(child), "%s/%s", path, item->d_name) >=
                (int)sizeof(child)) {
            continue;
        }
        if (stat(child, &status) == 0 && S_ISDIR(status.st_mode)) {
            found = 1;
        }
    }
    (void)closedir(directory);
    return found;
}

static int find_builtin_root(char *path, size_t path_size, char *error,
                             size_t error_size)
{
    const char *environment = getenv("KEYSMASH_PACKS_DIR");
    char executable[PATH_MAX];
    char directory[PATH_MAX];
    char candidate[PATH_MAX];
    char *slash;
    ssize_t length;
    const char *data_home;
    const char *home;

    if (environment != NULL && *environment != '\0') {
        if (snprintf(path, path_size, "%s", environment) >= (int)path_size) {
            set_error(error, error_size, "KEYSMASH_PACKS_DIR is too long");
            return -1;
        }
        return 0;
    }

    length = readlink("/proc/self/exe", executable, sizeof(executable) - 1);
    if (length > 0 && (size_t)length < sizeof(executable) - 1) {
        executable[length] = '\0';
        slash = strrchr(executable, '/');
        if (slash != NULL) {
            *slash = '\0';
            if (snprintf(candidate, sizeof(candidate), "%s/../packs", executable) <
                    (int)sizeof(candidate) &&
                directory_accessible(candidate) &&
                snprintf(path, path_size, "%s", candidate) < (int)path_size) {
                return 0;
            }
            if (snprintf(candidate, sizeof(candidate), "%s/../share/keysmash/packs",
                         executable) < (int)sizeof(candidate) &&
                directory_accessible(candidate) &&
                snprintf(path, path_size, "%s", candidate) < (int)path_size) {
                return 0;
            }
        }
    }

    data_home = getenv("KEYSMASH_DATA_DIR");
    if (data_home != NULL && *data_home != '\0') {
        (void)snprintf(directory, sizeof(directory), "%s/packs", data_home);
    } else {
        data_home = getenv("XDG_DATA_HOME");
        if (data_home != NULL && *data_home != '\0') {
            (void)snprintf(directory, sizeof(directory), "%s/keysmash/packs", data_home);
        } else {
            home = getenv("HOME");
            if (home == NULL || *home == '\0') {
                set_error(error, error_size, "Cannot locate built-in sound packs");
                return -1;
            }
            (void)snprintf(directory, sizeof(directory), "%s/.local/share/keysmash/packs",
                           home);
        }
    }
    {
        char payload_error[256];
        int payload_result = payload_ensure_extracted(directory, payload_error,
                                                      sizeof(payload_error));

        if (directory_has_packs(directory)) {
            if (snprintf(path, path_size, "%s", directory) >= (int)path_size) {
                set_error(error, error_size, "Built-in packs path is too long");
                return -1;
            }
            return 0;
        }
        if (payload_result == PAYLOAD_ERROR) {
            set_error(error, error_size, "%s", payload_error);
            return -1;
        }
    }
    if (directory_accessible(directory)) {
        if (snprintf(path, path_size, "%s", directory) >= (int)path_size) {
            set_error(error, error_size, "Built-in packs path is too long");
            return -1;
        }
        return 0;
    }
    set_error(error, error_size, "Cannot find the built-in packs directory (set KEYSMASH_PACKS_DIR)");
    return -1;
}

static int compare_entries(const void *left, const void *right)
{
    const SoundEntry *a = left;
    const SoundEntry *b = right;

    return strcmp(a->id, b->id);
}

static int scan_group(SoundLibrary *library, const char *root, int built_in,
                      char *error, size_t error_size)
{
    DIR *directory;
    struct dirent *item;
    size_t start = library->count;

    directory = opendir(root);
    if (directory == NULL) {
        if (built_in) {
            set_error(error, error_size, "Cannot open built-in packs at %s: %s", root,
                      strerror(errno));
            return -1;
        }
        return 0;
    }
    while ((item = readdir(directory)) != NULL) {
        SoundPack pack;
        SoundEntry *entry;
        char pack_dir[4096];
        char pack_error[256];

        if (item->d_name[0] == '.' || strlen(item->d_name) >= SOUND_ID_CAPACITY) {
            continue;
        }
        if (join_path(pack_dir, sizeof(pack_dir), root, item->d_name, error,
                      error_size) != 0) {
            (void)closedir(directory);
            return -1;
        }
        if (pack_load(&pack, pack_dir, pack_error, sizeof(pack_error)) != 0) {
            continue;
        }
        if (library->count >= SOUND_MAX_ENTRIES) {
            (void)closedir(directory);
            set_error(error, error_size, "Too many sounds in the library");
            return -1;
        }
        entry = &library->entries[library->count];
        memset(entry, 0, sizeof(*entry));
        (void)snprintf(entry->id, sizeof(entry->id), "%s", item->d_name);
        (void)snprintf(entry->name, sizeof(entry->name), "%s", pack.name);
        entry->built_in = built_in;
        ++library->count;
    }
    (void)closedir(directory);
    qsort(library->entries + start, library->count - start, sizeof(library->entries[0]),
          compare_entries);
    return 0;
}

int soundlib_scan(SoundLibrary *library, char *error, size_t error_size)
{
    char root[4096];

    memset(library, 0, sizeof(*library));
    if (find_builtin_root(library->builtin_root, sizeof(library->builtin_root), error,
                          error_size) != 0) {
        return -1;
    }
    if (data_root(root, sizeof(root), error, error_size) != 0 ||
        join_path(library->sounds_root, sizeof(library->sounds_root), root, "sounds",
                  error, error_size) != 0) {
        return -1;
    }
    if (scan_group(library, library->builtin_root, 1, error, error_size) != 0 ||
        scan_group(library, library->sounds_root, 0, error, error_size) != 0) {
        return -1;
    }
    if (library->count == 0) {
        set_error(error, error_size, "No sound packs found in %s", library->builtin_root);
        return -1;
    }
    return 0;
}

const SoundEntry *soundlib_find_id(const SoundLibrary *library, const char *id)
{
    size_t i;

    if (id == NULL) {
        return NULL;
    }
    for (i = 0; i < library->count; ++i) {
        if (strcmp(library->entries[i].id, id) == 0) {
            return &library->entries[i];
        }
    }
    return NULL;
}

const SoundEntry *soundlib_find(const SoundLibrary *library, const char *query)
{
    const SoundEntry *match = soundlib_find_id(library, query);
    size_t i;

    if (match != NULL || query == NULL) {
        return match;
    }
    for (i = 0; i < library->count; ++i) {
        if (strcasecmp(library->entries[i].id, query) == 0) {
            return &library->entries[i];
        }
    }
    for (i = 0; i < library->count; ++i) {
        if (strcasecmp(library->entries[i].name, query) == 0) {
            return &library->entries[i];
        }
    }
    return NULL;
}

static int selection_file(char *path, size_t path_size, char *error, size_t error_size)
{
    char directory[4096];

    if (config_root(directory, sizeof(directory), error, error_size) != 0) {
        return -1;
    }
    return join_path(path, path_size, directory, "config", error, error_size);
}

typedef struct {
    char selected[SOUND_ID_CAPACITY];
    unsigned int volume_percent;
} ConfigValues;

int soundlib_parse_volume(const char *text, unsigned int *percent)
{
    unsigned int value = 0;
    unsigned int digits = 0;
    size_t length;
    size_t i = 0;

    if (text == NULL || percent == NULL) {
        return -1;
    }
    length = strlen(text);
    if (length > 0 && text[length - 1] == '%') {
        --length;
    }
    if (length == 0) {
        return -1;
    }
    while (i < length && text[i] >= '0' && text[i] <= '9') {
        value = value * 10U + (unsigned int)(text[i] - '0');
        if (value > SOUND_MAX_VOLUME_PERCENT) {
            return -1;
        }
        ++digits;
        ++i;
    }
    if (i != length || digits == 0) {
        return -1;
    }
    *percent = value;
    return 0;
}

static void load_config_values(ConfigValues *config)
{
    char path[4096];
    char path_error[128];
    FILE *file;

    memset(config, 0, sizeof(*config));
    config->volume_percent = SOUND_DEFAULT_VOLUME_PERCENT;
    if (selection_file(path, sizeof(path), path_error, sizeof(path_error)) != 0) {
        return;
    }
    file = fopen(path, "r");
    if (file == NULL) {
        return;
    }
    {
        char line[256];

        while (fgets(line, sizeof(line), file) != NULL) {
            line[strcspn(line, "\r\n")] = '\0';
            if (strncmp(line, "selected=", 9) == 0) {
                const char *value = line + 9;

                if (*value != '\0' && strlen(value) < SOUND_ID_CAPACITY) {
                    (void)snprintf(config->selected, sizeof(config->selected), "%s",
                                   value);
                }
            } else if (strncmp(line, "volume=", 7) == 0) {
                unsigned int percent;

                if (soundlib_parse_volume(line + 7, &percent) == 0) {
                    config->volume_percent = percent;
                }
            }
        }
    }
    (void)fclose(file);
}

int soundlib_selected_id(const SoundLibrary *library, char id[SOUND_ID_CAPACITY],
                         char *error, size_t error_size)
{
    ConfigValues config;
    const SoundEntry *entry;

    if (library->count == 0) {
        set_error(error, error_size, "No sounds are installed");
        return -1;
    }
    load_config_values(&config);
    entry = *config.selected != '\0' ? soundlib_find_id(library, config.selected) : NULL;
    if (entry == NULL) {
        entry = soundlib_find_id(library, SOUND_DEFAULT_ID);
    }
    if (entry == NULL) {
        entry = &library->entries[0];
    }
    (void)snprintf(id, SOUND_ID_CAPACITY, "%s", entry->id);
    return 0;
}

unsigned int soundlib_volume_percent(void)
{
    ConfigValues config;

    load_config_values(&config);
    return config.volume_percent;
}

static int save_config_values(const char *selected, unsigned int volume_percent,
                              char *error, size_t error_size)
{
    char path[4096];
    char temporary[4096];
    char directory[4096];
    int descriptor;
    int written;

    if (selected == NULL || *selected == '\0' || strlen(selected) >= SOUND_ID_CAPACITY) {
        set_error(error, error_size, "Invalid sound ID");
        return -1;
    }
    if (volume_percent > SOUND_MAX_VOLUME_PERCENT) {
        set_error(error, error_size, "Volume is too large");
        return -1;
    }
    if (selection_file(path, sizeof(path), error, error_size) != 0 ||
        config_root(directory, sizeof(directory), error, error_size) != 0 ||
        ensure_directory(directory, error, error_size) != 0) {
        return -1;
    }
    if (snprintf(temporary, sizeof(temporary), "%s/.config.%ld.tmp", directory,
                 (long)getpid()) >= (int)sizeof(temporary)) {
        set_error(error, error_size, "Configuration path is too long");
        return -1;
    }
    descriptor = open(temporary, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0600);
    if (descriptor < 0) {
        set_error(error, error_size, "Cannot write configuration: %s",
                  strerror(errno));
        return -1;
    }
    written = dprintf(descriptor, "selected=%s\nvolume=%u\n", selected, volume_percent);
    if (written < 0) {
        int saved_error = errno;
        (void)close(descriptor);
        set_error(error, error_size, "Cannot write configuration: %s",
                  strerror(saved_error));
        (void)unlink(temporary);
        return -1;
    }
    if (close(descriptor) != 0) {
        set_error(error, error_size, "Cannot write configuration: %s",
                  strerror(errno));
        (void)unlink(temporary);
        return -1;
    }
    if (rename(temporary, path) != 0) {
        set_error(error, error_size, "Cannot save configuration: %s",
                  strerror(errno));
        (void)unlink(temporary);
        return -1;
    }
    return 0;
}

int soundlib_save_selected(const char *id, char *error, size_t error_size)
{
    ConfigValues config;

    if (id == NULL || *id == '\0' || strlen(id) >= SOUND_ID_CAPACITY) {
        set_error(error, error_size, "Invalid sound ID");
        return -1;
    }
    load_config_values(&config);
    return save_config_values(id, config.volume_percent, error, error_size);
}

int soundlib_save_volume_percent(unsigned int percent, char *error, size_t error_size)
{
    ConfigValues config;

    if (percent > SOUND_MAX_VOLUME_PERCENT) {
        set_error(error, error_size, "Volume is too large");
        return -1;
    }
    load_config_values(&config);
    return save_config_values(*config.selected != '\0' ? config.selected
                                                       : SOUND_DEFAULT_ID,
                              percent, error, error_size);
}

int soundlib_pack_path(const SoundLibrary *library, const SoundEntry *entry,
                       char *path, size_t path_size, char *error, size_t error_size)
{
    const char *root = entry->built_in ? library->builtin_root : library->sounds_root;

    return join_path(path, path_size, root, entry->id, error, error_size);
}

static void json_string(FILE *file, const char *text)
{
    const unsigned char *cursor = (const unsigned char *)text;

    (void)fputc('"', file);
    for (; *cursor != '\0'; ++cursor) {
        if (*cursor == '"' || *cursor == '\\') {
            (void)fputc('\\', file);
            (void)fputc((int)*cursor, file);
        } else if (*cursor < 0x20U) {
            (void)fprintf(file, "\\u%04x", (unsigned int)*cursor);
        } else {
            (void)fputc((int)*cursor, file);
        }
    }
    (void)fputc('"', file);
}

static int write_import_config(const char *path, const char *display_name, const char *id,
                               const char *audio_name, uint32_t duration_ms, char *error,
                               size_t error_size)
{
    FILE *file = fopen(path, "wb");
    size_t key_count = pack_key_name_count();
    size_t i;

    if (file == NULL) {
        set_error(error, error_size, "Cannot create sound configuration: %s",
                  strerror(errno));
        return -1;
    }
    (void)fprintf(file, "{\n  \"id\": ");
    json_string(file, id);
    (void)fprintf(file, ",\n  \"name\": ");
    json_string(file, display_name);
    (void)fprintf(file, ",\n  \"config_version\": \"2\",\n"
                        "  \"definition_method\": \"single\",\n"
                        "  \"audio_file\": ");
    json_string(file, audio_name);
    (void)fprintf(file, ",\n  \"definitions\": {\n");
    for (i = 0; i < key_count; ++i) {
        (void)fprintf(file, "    \"%s\": {\"timing\": [[0, %u]]}%s\n",
                      pack_key_name_at(i), duration_ms, i + 1U < key_count ? "," : "");
    }
    (void)fprintf(file,
                  "  },\n"
                  "  \"options\": {\"recommended_volume\": 0.9, \"random_pitch\": false},\n"
                  "  \"soundpack_type\": \"Keyboard\",\n"
                  "  \"description\": \"User-imported single sound\"\n"
                  "}\n");
    if (fclose(file) != 0) {
        set_error(error, error_size, "Cannot finish sound configuration: %s",
                  strerror(errno));
        return -1;
    }
    return 0;
}

static int copy_file(const char *source, const char *destination, char *error,
                     size_t error_size)
{
    unsigned char buffer[65536];
    int input = -1;
    int output = -1;
    int result = -1;

    input = open(source, O_RDONLY | O_CLOEXEC);
    if (input < 0) {
        set_error(error, error_size, "Cannot open %s: %s", source, strerror(errno));
        goto cleanup;
    }
    output = open(destination, O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0644);
    if (output < 0) {
        set_error(error, error_size, "Cannot copy sound: %s", strerror(errno));
        goto cleanup;
    }
    for (;;) {
        ssize_t bytes = read(input, buffer, sizeof(buffer));
        size_t offset = 0;

        if (bytes < 0 && errno == EINTR) {
            continue;
        }
        if (bytes < 0) {
            set_error(error, error_size, "Cannot read imported file: %s", strerror(errno));
            goto cleanup;
        }
        if (bytes == 0) {
            break;
        }
        while (offset < (size_t)bytes) {
            ssize_t written = write(output, buffer + offset, (size_t)bytes - offset);
            if (written < 0 && errno == EINTR) {
                continue;
            }
            if (written <= 0) {
                set_error(error, error_size, "Cannot copy sound: %s", strerror(errno));
                goto cleanup;
            }
            offset += (size_t)written;
        }
    }
    if (close(output) != 0) {
        output = -1;
        set_error(error, error_size, "Cannot finish copying sound: %s", strerror(errno));
        goto cleanup;
    }
    output = -1;
    result = 0;

cleanup:
    if (input >= 0) {
        (void)close(input);
    }
    if (output >= 0) {
        (void)close(output);
    }
    return result;
}

static int remove_tree(const char *path, char *error, size_t error_size)
{
    DIR *directory = opendir(path);
    struct dirent *item;

    if (directory == NULL) {
        set_error(error, error_size, "Cannot open %s: %s", path, strerror(errno));
        return -1;
    }
    while ((item = readdir(directory)) != NULL) {
        char child[4096];
        struct stat status;

        if (strcmp(item->d_name, ".") == 0 || strcmp(item->d_name, "..") == 0) {
            continue;
        }
        if (join_path(child, sizeof(child), path, item->d_name, error, error_size) != 0) {
            (void)closedir(directory);
            return -1;
        }
        if (lstat(child, &status) != 0) {
            set_error(error, error_size, "Cannot inspect %s: %s", child, strerror(errno));
            (void)closedir(directory);
            return -1;
        }
        if (S_ISDIR(status.st_mode)) {
            if (remove_tree(child, error, error_size) != 0) {
                (void)closedir(directory);
                return -1;
            }
        } else if (unlink(child) != 0) {
            set_error(error, error_size, "Cannot remove %s: %s", child, strerror(errno));
            (void)closedir(directory);
            return -1;
        }
    }
    (void)closedir(directory);
    if (rmdir(path) != 0) {
        set_error(error, error_size, "Cannot remove %s: %s", path, strerror(errno));
        return -1;
    }
    return 0;
}

static int ascii_alnum(unsigned char value)
{
    return (value >= 'a' && value <= 'z') || (value >= 'A' && value <= 'Z') ||
           (value >= '0' && value <= '9');
}

static void slug_from_name(const char *name, char *slug, size_t capacity)
{
    size_t used = 0;
    int pending_hyphen = 0;
    const unsigned char *cursor = (const unsigned char *)name;

    for (; *cursor != '\0' && used + 1 < capacity; ++cursor) {
        if (ascii_alnum(*cursor)) {
            if (pending_hyphen && used > 0 && used + 1 < capacity) {
                slug[used++] = '-';
            }
            pending_hyphen = 0;
            slug[used++] = (char)(*cursor >= 'A' && *cursor <= 'Z' ? *cursor - 'A' + 'a'
                                                                   : *cursor);
        } else {
            pending_hyphen = 1;
        }
    }
    while (used > 0 && slug[used - 1] == '-') {
        --used;
    }
    slug[used] = '\0';
}

static int has_control_characters(const char *text, size_t length)
{
    size_t i;

    for (i = 0; i < length; ++i) {
        unsigned char value = (unsigned char)text[i];
        if (value < 0x20U || value == 0x7fU) {
            return 1;
        }
    }
    return 0;
}

static int supported_audio_extension(const char *extension)
{
    return strcmp(extension, "wav") == 0 || strcmp(extension, "ogg") == 0 ||
           strcmp(extension, "mp3") == 0 || strcmp(extension, "flac") == 0;
}

static int unsupported_audio_extension(const char *extension)
{
    return strcmp(extension, "m4a") == 0 || strcmp(extension, "aac") == 0 ||
           strcmp(extension, "mp4") == 0 || strcmp(extension, "m4b") == 0;
}

int soundlib_import(const SoundLibrary *library, const char *source_file,
                    const char *requested_name, SoundEntry *imported,
                    uint32_t *duration_ms, char *error, size_t error_size)
{
    char resolved_source[PATH_MAX];
    const char *base;
    const char *dot;
    char extension[16];
    char display_name[PACK_NAME_CAPACITY];
    char id[SOUND_ID_CAPACITY];
    char slug[48];
    char audio_name[32];
    char destination_dir[4096];
    char temporary_dir[4096];
    char temporary_audio[4096];
    char temporary_config[4096];
    struct stat status;
    SoundPack validation;
    size_t length;
    size_t i;
    unsigned int duration = 0;

    memset(imported, 0, sizeof(*imported));
    if (realpath(source_file, resolved_source) == NULL) {
        set_error(error, error_size, "Cannot open %s: %s", source_file, strerror(errno));
        return -1;
    }
    if (stat(resolved_source, &status) != 0 || !S_ISREG(status.st_mode)) {
        set_error(error, error_size, "Not a regular audio file: %s", source_file);
        return -1;
    }
    if (status.st_size == 0) {
        set_error(error, error_size, "Audio file is empty: %s", source_file);
        return -1;
    }
    if ((uint64_t)status.st_size > SOUND_IMPORT_MAX_BYTES) {
        set_error(error, error_size, "Audio file is larger than %u MiB: %s",
                  SOUND_IMPORT_MAX_BYTES / (1024U * 1024U), source_file);
        return -1;
    }
    base = strrchr(resolved_source, '/');
    base = base != NULL ? base + 1 : resolved_source;
    dot = strrchr(base, '.');

    if (requested_name != NULL) {
        const char *start = requested_name;
        const char *end = requested_name + strlen(requested_name);

        while (*start != '\0' && isspace((unsigned char)*start)) {
            ++start;
        }
        while (end > start && isspace((unsigned char)end[-1])) {
            --end;
        }
        length = (size_t)(end - start);
        if (length == 0) {
            set_error(error, error_size, "Sound name cannot be empty");
            return -1;
        }
        if (length >= sizeof(display_name)) {
            set_error(error, error_size, "Sound name is too long (maximum %zu bytes)",
                      sizeof(display_name) - 1U);
            return -1;
        }
        memcpy(display_name, start, length);
        display_name[length] = '\0';
    } else {
        length = dot != NULL ? (size_t)(dot - base) : strlen(base);
        if (length == 0 || length >= sizeof(display_name)) {
            set_error(error, error_size, "Cannot derive a sound name from the file");
            return -1;
        }
        memcpy(display_name, base, length);
        display_name[length] = '\0';
    }
    if (has_control_characters(display_name, strlen(display_name))) {
        set_error(error, error_size, "Sound name cannot contain control characters");
        return -1;
    }

    slug_from_name(display_name, slug, sizeof(slug));
    if (slug[0] == '\0') {
        set_error(error, error_size, "Sound name must contain at least one letter or digit");
        return -1;
    }
    (void)snprintf(id, sizeof(id), "%s", slug);
    if (soundlib_find_id(library, id) != NULL) {
        set_error(error, error_size, "A sound named or identified by \"%s\" already exists", id);
        return -1;
    }

    if (dot == NULL || strlen(dot + 1) >= sizeof(extension)) {
        set_error(error, error_size, "Unsupported audio format; use WAV, OGG, MP3, or FLAC");
        return -1;
    }
    for (i = 0; dot[1 + i] != '\0'; ++i) {
        extension[i] = (char)tolower((unsigned char)dot[1 + i]);
    }
    extension[i] = '\0';
    if (!supported_audio_extension(extension)) {
        if (unsupported_audio_extension(extension)) {
            set_error(error, error_size,
                      "M4A/AAC is not supported; use WAV, OGG, MP3, or FLAC");
        } else {
            set_error(error, error_size, "Unsupported .%s file; use WAV, OGG, MP3, or FLAC",
                      extension);
        }
        return -1;
    }

    if (audio_probe_file(resolved_source, SOUND_IMPORT_MAX_MS, &duration, error,
                         error_size) != 0) {
        return -1;
    }
    (void)snprintf(audio_name, sizeof(audio_name), "sound.%s", extension);
    if (ensure_directory(library->sounds_root, error, error_size) != 0 ||
        join_path(destination_dir, sizeof(destination_dir), library->sounds_root, id, error,
                  error_size) != 0) {
        return -1;
    }
    if (access(destination_dir, F_OK) == 0) {
        set_error(error, error_size, "A sound with the ID \"%s\" already exists", id);
        return -1;
    }
    if (snprintf(temporary_dir, sizeof(temporary_dir), "%s/.import-XXXXXX",
                 library->sounds_root) >= (int)sizeof(temporary_dir) ||
        mkdtemp(temporary_dir) == NULL) {
        set_error(error, error_size, "Cannot create import directory: %s", strerror(errno));
        return -1;
    }
    if (join_path(temporary_audio, sizeof(temporary_audio), temporary_dir, audio_name, error,
                  error_size) != 0 ||
        join_path(temporary_config, sizeof(temporary_config), temporary_dir, "config.json",
                  error, error_size) != 0) {
        goto fail;
    }
    if (copy_file(resolved_source, temporary_audio, error, error_size) != 0 ||
        write_import_config(temporary_config, display_name, id, audio_name, duration, error,
                            error_size) != 0) {
        goto fail;
    }
    if (pack_load(&validation, temporary_dir, error, error_size) != 0) {
        goto fail;
    }
    if (rename(temporary_dir, destination_dir) != 0) {
        set_error(error, error_size, "Cannot install imported sound: %s", strerror(errno));
        goto fail;
    }
    (void)snprintf(imported->id, sizeof(imported->id), "%s", id);
    (void)snprintf(imported->name, sizeof(imported->name), "%s", display_name);
    imported->built_in = 0;
    *duration_ms = duration;
    return 0;

fail:
    {
        char cleanup_error[256];

        (void)remove_tree(temporary_dir, cleanup_error, sizeof(cleanup_error));
    }
    return -1;
}

int soundlib_remove(const SoundLibrary *library, const char *query,
                    char removed_id[SOUND_ID_CAPACITY], int *was_selected,
                    char *error, size_t error_size)
{
    const SoundEntry *entry = soundlib_find(library, query);
    char selected[SOUND_ID_CAPACITY];
    char path[4096];

    if (entry == NULL) {
        set_error(error, error_size, "No sound matches \"%s\"", query);
        return -1;
    }
    if (entry->built_in) {
        set_error(error, error_size, "\"%s\" is built in and cannot be removed", entry->name);
        return -1;
    }
    if (soundlib_selected_id(library, selected, error, error_size) != 0 ||
        soundlib_pack_path(library, entry, path, sizeof(path), error, error_size) != 0) {
        return -1;
    }
    (void)snprintf(removed_id, SOUND_ID_CAPACITY, "%s", entry->id);
    *was_selected = strcmp(selected, entry->id) == 0;
    if (remove_tree(path, error, error_size) != 0) {
        return -1;
    }
    if (*was_selected) {
        if (soundlib_save_selected(SOUND_DEFAULT_ID, error, error_size) != 0) {
            return -1;
        }
        return 1;
    }
    return 0;
}

int soundlib_data_dir(char *path, size_t path_size, char *error, size_t error_size)
{
    return data_root(path, path_size, error, error_size);
}

int soundlib_config_dir(char *path, size_t path_size, char *error, size_t error_size)
{
    return config_root(path, path_size, error, error_size);
}

int soundlib_remove_tree(const char *path, char *error, size_t error_size)
{
    return remove_tree(path, error, error_size);
}
