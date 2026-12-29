#include "pack.h"

#include "platform.h"

#define JSMN_PARENT_LINKS
#define JSMN_STATIC
#include "jsmn.h"

#include <ctype.h>
#include <errno.h>
#include <fcntl.h>
#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#define CONFIG_MAX_BYTES (1024U * 1024U)

typedef struct {
    const char *name;
    unsigned short keycode;
} KeyName;

static const KeyName KEY_NAMES[] = {
    {"Escape", KEY_ESC},
    {"F1", KEY_F1}, {"F2", KEY_F2}, {"F3", KEY_F3}, {"F4", KEY_F4},
    {"F5", KEY_F5}, {"F6", KEY_F6}, {"F7", KEY_F7}, {"F8", KEY_F8},
    {"F9", KEY_F9}, {"F10", KEY_F10}, {"F11", KEY_F11}, {"F12", KEY_F12},
    {"PrintScreen", KEY_SYSRQ}, {"ScrollLock", KEY_SCROLLLOCK}, {"Pause", KEY_PAUSE},
    {"Backquote", KEY_GRAVE},
    {"Digit1", KEY_1}, {"Digit2", KEY_2}, {"Digit3", KEY_3},
    {"Digit4", KEY_4}, {"Digit5", KEY_5}, {"Digit6", KEY_6},
    {"Digit7", KEY_7}, {"Digit8", KEY_8}, {"Digit9", KEY_9}, {"Digit0", KEY_0},
    {"Minus", KEY_MINUS}, {"Equal", KEY_EQUAL}, {"Backspace", KEY_BACKSPACE},
    {"Insert", KEY_INSERT}, {"Home", KEY_HOME}, {"PageUp", KEY_PAGEUP},
    {"NumLock", KEY_NUMLOCK}, {"NumpadDivide", KEY_KPSLASH},
    {"NumpadMultiply", KEY_KPASTERISK}, {"NumpadSubtract", KEY_KPMINUS},
    {"Tab", KEY_TAB},
    {"KeyQ", KEY_Q}, {"KeyW", KEY_W}, {"KeyE", KEY_E}, {"KeyR", KEY_R},
    {"KeyT", KEY_T}, {"KeyY", KEY_Y}, {"KeyU", KEY_U}, {"KeyI", KEY_I},
    {"KeyO", KEY_O}, {"KeyP", KEY_P}, {"KeyA", KEY_A}, {"KeyS", KEY_S},
    {"KeyD", KEY_D}, {"KeyF", KEY_F}, {"KeyG", KEY_G}, {"KeyH", KEY_H},
    {"KeyJ", KEY_J}, {"KeyK", KEY_K}, {"KeyL", KEY_L}, {"KeyZ", KEY_Z},
    {"KeyX", KEY_X}, {"KeyC", KEY_C}, {"KeyV", KEY_V}, {"KeyB", KEY_B},
    {"KeyN", KEY_N}, {"KeyM", KEY_M},
    {"BracketLeft", KEY_LEFTBRACE}, {"BracketRight", KEY_RIGHTBRACE},
    {"Backslash", KEY_BACKSLASH}, {"Delete", KEY_DELETE}, {"End", KEY_END},
    {"PageDown", KEY_PAGEDOWN},
    {"Numpad7", KEY_KP7}, {"Numpad8", KEY_KP8}, {"Numpad9", KEY_KP9},
    {"Numpad4", KEY_KP4}, {"Numpad5", KEY_KP5}, {"Numpad6", KEY_KP6},
    {"Numpad1", KEY_KP1}, {"Numpad2", KEY_KP2}, {"Numpad3", KEY_KP3},
    {"Numpad0", KEY_KP0}, {"NumpadDecimal", KEY_KPDOT},
    {"NumpadAdd", KEY_KPPLUS}, {"NumpadEnter", KEY_KPENTER},
    {"CapsLock", KEY_CAPSLOCK}, {"Semicolon", KEY_SEMICOLON}, {"Quote", KEY_APOSTROPHE},
    {"Enter", KEY_ENTER}, {"ShiftLeft", KEY_LEFTSHIFT}, {"ShiftRight", KEY_RIGHTSHIFT},
    {"IntlBackslash", KEY_102ND}, {"IntlRo", KEY_RO},
    {"Comma", KEY_COMMA}, {"Period", KEY_DOT}, {"Slash", KEY_SLASH},
    {"ArrowUp", KEY_UP}, {"ArrowLeft", KEY_LEFT}, {"ArrowDown", KEY_DOWN},
    {"ArrowRight", KEY_RIGHT}, {"ControlLeft", KEY_LEFTCTRL},
    {"ControlRight", KEY_RIGHTCTRL}, {"MetaLeft", KEY_LEFTMETA},
    {"MetaRight", KEY_RIGHTMETA}, {"AltLeft", KEY_LEFTALT}, {"AltRight", KEY_RIGHTALT},
    {"Space", KEY_SPACE}, {"ContextMenu", KEY_MENU}
};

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

static int token_equals(const char *json, const jsmntok_t *token, const char *text)
{
    size_t length = strlen(text);

    return token->type == JSMN_STRING && token->end - token->start == (int)length &&
           memcmp(json + token->start, text, length) == 0;
}

static int find_value(const char *json, const jsmntok_t *tokens, int count,
                      int object, const char *key)
{
    int i;

    for (i = object + 1; i < count; ++i) {
        if (tokens[i].parent == object && token_equals(json, &tokens[i], key)) {
            return i + 1 < count ? i + 1 : -1;
        }
    }
    return -1;
}

static int keycode_from_name(const char *json, const jsmntok_t *token)
{
    size_t i;

    if (token->type != JSMN_STRING) {
        return -1;
    }
    for (i = 0; i < sizeof(KEY_NAMES) / sizeof(KEY_NAMES[0]); ++i) {
        size_t length = strlen(KEY_NAMES[i].name);
        if (token->end - token->start == (int)length &&
            memcmp(json + token->start, KEY_NAMES[i].name, length) == 0) {
            return KEY_NAMES[i].keycode;
        }
    }
    return -1;
}

static int copy_token(char *destination, size_t capacity, const char *json,
                      const jsmntok_t *token)
{
    size_t length;

    if (token->type != JSMN_STRING) {
        return -1;
    }
    length = (size_t)(token->end - token->start);
    if (length == 0 || length >= capacity) {
        return -1;
    }
    memcpy(destination, json + token->start, length);
    destination[length] = '\0';
    return 0;
}

static int parse_uint32(const char *json, const jsmntok_t *token, uint32_t *value)
{
    char buffer[64];
    char *end = NULL;
    double parsed;
    size_t length;

    if (token->type != JSMN_PRIMITIVE || token->start >= token->end) {
        return -1;
    }
    length = (size_t)(token->end - token->start);
    if (length == 0 || length >= sizeof(buffer)) {
        return -1;
    }
    memcpy(buffer, json + token->start, length);
    buffer[length] = '\0';
    if (!(isdigit((unsigned char)buffer[0]) || buffer[0] == '-')) {
        return -1;
    }
    errno = 0;
    parsed = strtod(buffer, &end);
    if (errno != 0 || end == buffer || *end != '\0' || !isfinite(parsed) ||
        parsed < 0.0 || parsed > (double)UINT32_MAX) {
        return -1;
    }
    *value = (uint32_t)parsed;
    return 0;
}

static int parse_timing(const char *json, const jsmntok_t *tokens, int count,
                        int definition, PackSegment *segment)
{
    int timing = find_value(json, tokens, count, definition, "timing");
    int pair = -1;
    int i;
    uint32_t values[2];
    int found = 0;

    if (timing < 0 || tokens[timing].type != JSMN_ARRAY) {
        return -1;
    }
    for (i = timing + 1; i < count; ++i) {
        if (tokens[i].parent == timing && tokens[i].type == JSMN_ARRAY) {
            pair = i;
            break;
        }
    }
    if (pair < 0) {
        return -1;
    }
    for (i = pair + 1; i < count && found < 2; ++i) {
        if (tokens[i].parent == pair && tokens[i].type == JSMN_PRIMITIVE) {
            if (parse_uint32(json, &tokens[i], &values[found]) != 0) {
                return -1;
            }
            ++found;
        }
    }
    if (found != 2 || values[0] >= values[1]) {
        return -1;
    }
    segment->start_ms = values[0];
    segment->end_ms = values[1];
    return 0;
}

static char *read_config(const char *path, size_t *length, char *error, size_t error_size)
{
    int fd = -1;
    struct stat status;
    char *data = NULL;
    size_t offset = 0;

    fd = open(path, O_RDONLY | PLAT_BINARY | PLAT_CLOEXEC);
    if (fd < 0) {
        set_error(error, error_size, "Cannot open %s: %s", path, strerror(errno));
        return NULL;
    }
    if (fstat(fd, &status) != 0 || status.st_size <= 0 ||
        (uint64_t)status.st_size > CONFIG_MAX_BYTES) {
        set_error(error, error_size, "Invalid or oversized config file: %s", path);
        goto fail;
    }
    *length = (size_t)status.st_size;
    data = malloc(*length + 1);
    if (data == NULL) {
        set_error(error, error_size, "Out of memory while reading config");
        goto fail;
    }
    while (offset < *length) {
        ssize_t got = read(fd, data + offset, *length - offset);
        if (got < 0 && errno == EINTR) {
            continue;
        }
        if (got <= 0) {
            set_error(error, error_size, "Could not read config file: %s", path);
            goto fail;
        }
        offset += (size_t)got;
    }
    data[offset] = '\0';
    (void)close(fd);
    return data;

fail:
    if (fd >= 0) {
        (void)close(fd);
    }
    free(data);
    return NULL;
}

int pack_load(SoundPack *pack, const char *pack_dir, char *error, size_t error_size)
{
    char path[4096];
    char *json = NULL;
    size_t json_length = 0;
    jsmn_parser parser;
    jsmntok_t *tokens = NULL;
    int count;
    int definitions;
    int options;
    int value;
    int i;
    int result = -1;

    memset(pack, 0, sizeof(*pack));
    pack->volume = 0.9F;
    (void)snprintf(pack->name, sizeof(pack->name), "Keyboard sound");
    if (snprintf(path, sizeof(path), "%s/config.json", pack_dir) >= (int)sizeof(path)) {
        set_error(error, error_size, "Sound pack path is too long");
        return -1;
    }
    json = read_config(path, &json_length, error, error_size);
    if (json == NULL) {
        return -1;
    }

    jsmn_init(&parser);
    count = jsmn_parse(&parser, json, json_length, NULL, 0);
    if (count <= 0) {
        set_error(error, error_size, "Invalid JSON in %s", path);
        goto cleanup;
    }
    tokens = calloc((size_t)count, sizeof(*tokens));
    if (tokens == NULL) {
        set_error(error, error_size, "Out of memory while parsing config");
        goto cleanup;
    }
    jsmn_init(&parser);
    if (jsmn_parse(&parser, json, json_length, tokens, (unsigned int)count) != count ||
        tokens[0].type != JSMN_OBJECT) {
        set_error(error, error_size, "Invalid JSON structure in %s", path);
        goto cleanup;
    }

    value = find_value(json, tokens, count, 0, "name");
    if (value >= 0) {
        (void)copy_token(pack->name, sizeof(pack->name), json, &tokens[value]);
    }
    value = find_value(json, tokens, count, 0, "audio_file");
    if (value < 0 || copy_token(pack->audio_file, sizeof(pack->audio_file),
                                json, &tokens[value]) != 0) {
        set_error(error, error_size, "Config has no valid audio_file");
        goto cleanup;
    }
    options = find_value(json, tokens, count, 0, "options");
    if (options >= 0) {
        value = find_value(json, tokens, count, options, "recommended_volume");
        if (value >= 0 && tokens[value].type == JSMN_PRIMITIVE) {
            char *end = NULL;
            float volume = strtof(json + tokens[value].start, &end);
            if (end == json + tokens[value].end && isfinite(volume) &&
                volume >= 0.0F && volume <= 1.0F) {
                pack->volume = volume;
            }
        }
    }

    definitions = find_value(json, tokens, count, 0, "definitions");
    if (definitions < 0 || tokens[definitions].type != JSMN_OBJECT) {
        set_error(error, error_size, "Config has no definitions object");
        goto cleanup;
    }
    for (i = definitions + 1; i < count; ++i) {
        PackSegment segment;
        int keycode;
        unsigned int index;

        if (tokens[i].parent != definitions || tokens[i].type != JSMN_STRING) {
            continue;
        }
        keycode = keycode_from_name(json, &tokens[i]);
        if (keycode < 0 || keycode >= KEY_CNT || i + 1 >= count) {
            continue;
        }
        if (parse_timing(json, tokens, count, i + 1, &segment) != 0) {
            set_error(error, error_size, "Invalid timing for key %.*s",
                      tokens[i].end - tokens[i].start, json + tokens[i].start);
            goto cleanup;
        }
        if (pack->segment_count >= PACK_MAX_SEGMENTS) {
            set_error(error, error_size, "Too many sound definitions");
            goto cleanup;
        }
        index = pack->segment_count;
        pack->segments[index] = segment;
        ++pack->segment_count;
        pack->key_segments[keycode] = (uint8_t)(index + 1U);
        ++pack->mapped_key_count;
    }
    if (pack->mapped_key_count == 0) {
        set_error(error, error_size, "Config contains no supported key mappings");
        goto cleanup;
    }
    result = 0;

cleanup:
    free(tokens);
    free(json);
    return result;
}

size_t pack_key_name_count(void)
{
    return sizeof(KEY_NAMES) / sizeof(KEY_NAMES[0]);
}

const char *pack_key_name_at(size_t index)
{
    return index < pack_key_name_count() ? KEY_NAMES[index].name : NULL;
}
