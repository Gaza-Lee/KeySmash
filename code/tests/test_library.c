#include "library.h"

#include <fcntl.h>
#include <ftw.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#define CHECK(condition)                                                          \
    do {                                                                          \
        if (!(condition)) {                                                        \
            (void)fprintf(stderr, "FAILED %s:%d: %s\n", __FILE__, __LINE__,      \
                          #condition);                                             \
            return 1;                                                            \
        }                                                                          \
    } while (0)

static void write_u16le(unsigned char *destination, unsigned int value)
{
    destination[0] = (unsigned char)(value & 0xffU);
    destination[1] = (unsigned char)((value >> 8) & 0xffU);
}

static void write_u32le(unsigned char *destination, unsigned long value)
{
    destination[0] = (unsigned char)(value & 0xffU);
    destination[1] = (unsigned char)((value >> 8) & 0xffU);
    destination[2] = (unsigned char)((value >> 16) & 0xffU);
    destination[3] = (unsigned char)((value >> 24) & 0xffU);
}

static int write_test_wav(const char *path, unsigned int frames_per_second,
                          unsigned int seconds, unsigned int disabled_frames)
{
    unsigned long frames = (unsigned long)frames_per_second * seconds;
    unsigned long data_size = frames * 2UL;
    unsigned char header[44];
    FILE *file;
    unsigned long i;

    memcpy(header, "RIFF", 4);
    write_u32le(header + 4, (unsigned long)(36UL + data_size));
    memcpy(header + 8, "WAVEfmt ", 8);
    write_u32le(header + 16, 16UL);
    write_u16le(header + 20, 1U);
    write_u16le(header + 22, 1U);
    write_u32le(header + 24, frames_per_second);
    write_u32le(header + 28, (unsigned long)frames_per_second * 2UL);
    write_u16le(header + 32, 2U);
    write_u16le(header + 34, 16U);
    memcpy(header + 36, "data", 4);
    write_u32le(header + 40, data_size);
    file = fopen(path, "wb");
    if (file == NULL) {
        return -1;
    }
    if (fwrite(header, 1, sizeof(header), file) != sizeof(header)) {
        (void)fclose(file);
        return -1;
    }
    for (i = 0; i < frames; ++i) {
        short sample = 0;
        if (i < disabled_frames) {
            (void)fwrite(&sample, sizeof(sample), 1, file);
        } else {
            /* 440 Hz at 48 kHz, low amplitude. */
            double phase = 2.0 * 3.14159265358979323846 * 440.0 * (double)i /
                           (double)frames_per_second;
            sample = (short)(8000.0 * (phase > 3.14159265358979323846 ? 1.0 : -1.0));
            (void)fwrite(&sample, sizeof(sample), 1, file);
        }
    }
    return fclose(file) == 0 ? 0 : -1;
}

static int create_text_file(const char *path, const char *text)
{
    FILE *file = fopen(path, "wb");

    if (file == NULL) {
        return -1;
    }
    if (fputs(text, file) < 0) {
        (void)fclose(file);
        return -1;
    }
    return fclose(file) == 0 ? 0 : -1;
}

static int remove_entry(const char *path, const struct stat *status, int type,
                        struct FTW *tree)
{
    (void)status;
    (void)tree;
    if (type == FTW_DP) {
        return rmdir(path);
    }
    return unlink(path);
}

int main(void)
{
    char template_path[] = "tests/tmp_library.XXXXXX";
    char *root;
    char data_dir[256];
    char config_dir[256];
    char wav_path[1024];
    char second_wav[1024];
    char long_wav[1024];
    char huge_wav[1024];
    char empty_path[1024];
    char m4a_path[1024];
    char bad_wav[1024];
    char pack_root[PATH_MAX];
    char imported_dir[512];
    char selected_path[512];
    SoundLibrary *library;
    char selected[SOUND_ID_CAPACITY];
    SoundEntry imported;
    char removed[SOUND_ID_CAPACITY];
    char error[512];
    char file_text[1024];
    uint32_t duration_ms = 0;
    unsigned int volume_percent = 0;
    int was_selected = 0;
    int result;
    int descriptor;
    FILE *file;

    root = mkdtemp(template_path);
    CHECK(root != NULL);
    if (realpath("../packs", pack_root) == NULL) {
        (void)fprintf(stderr, "Cannot resolve ../packs\n");
        return 1;
    }
    (void)snprintf(data_dir, sizeof(data_dir), "%s/data", root);
    (void)snprintf(config_dir, sizeof(config_dir), "%s/config", root);
    CHECK(setenv("KEYSMASH_PACKS_DIR", pack_root, 1) == 0);
    CHECK(setenv("XDG_DATA_HOME", data_dir, 1) == 0);
    CHECK(setenv("XDG_CONFIG_HOME", config_dir, 1) == 0);
    CHECK(unsetenv("KEYSMASH_DATA_DIR") == 0);
    CHECK(unsetenv("KEYSMASH_CONFIG_DIR") == 0);

    library = malloc(sizeof(*library));
    CHECK(library != NULL);

    CHECK(soundlib_scan(library, error, sizeof(error)) == 0);
    CHECK(library->count == 7);
    CHECK(soundlib_find_id(library, "oreo") != NULL);
    CHECK(soundlib_find_id(library, "oreo")->built_in == 1);
    CHECK(soundlib_find_id(library, "deep-thock") != NULL);
    CHECK(soundlib_find_id(library, "wooden-keys") != NULL);
    CHECK(soundlib_find(library, "Real Oreo Soft") != NULL);
    CHECK(soundlib_find(library, "dEeP tHoCk") != NULL);
    CHECK(soundlib_find(library, "missing") == NULL);

    CHECK(soundlib_selected_id(library, selected, error, sizeof(error)) == 0);
    CHECK(strcmp(selected, "oreo") == 0);
    CHECK(soundlib_volume_percent() == SOUND_DEFAULT_VOLUME_PERCENT);

    CHECK(soundlib_parse_volume("65", &volume_percent) == 0);
    CHECK(volume_percent == 65U);
    CHECK(soundlib_parse_volume("65%", &volume_percent) == 0);
    CHECK(volume_percent == 65U);
    CHECK(soundlib_parse_volume("34", &volume_percent) == 0);
    CHECK(volume_percent == 34U);
    CHECK(soundlib_parse_volume("68", &volume_percent) == 0);
    CHECK(volume_percent == 68U);
    CHECK(soundlib_parse_volume("123456", &volume_percent) == 0);
    CHECK(volume_percent == 123456U);
    CHECK(soundlib_parse_volume("0", &volume_percent) == 0);
    CHECK(volume_percent == 0U);
    CHECK(soundlib_parse_volume("400000", &volume_percent) == 0);
    CHECK(volume_percent == 400000U);
    CHECK(soundlib_parse_volume("65.25", &volume_percent) != 0);
    CHECK(soundlib_parse_volume("400001", &volume_percent) != 0);
    CHECK(soundlib_parse_volume("-1", &volume_percent) != 0);
    CHECK(soundlib_parse_volume("abc", &volume_percent) != 0);
    CHECK(soundlib_parse_volume("50x", &volume_percent) != 0);
    CHECK(soundlib_parse_volume("50%%", &volume_percent) != 0);
    CHECK(soundlib_parse_volume("", &volume_percent) != 0);

    CHECK(soundlib_save_selected("deep-thock", error, sizeof(error)) == 0);
    CHECK(soundlib_selected_id(library, selected, error, sizeof(error)) == 0);
    CHECK(strcmp(selected, "deep-thock") == 0);
    (void)snprintf(selected_path, sizeof(selected_path), "%s/keysmash/config",
                   config_dir);
    file = fopen(selected_path, "r");
    CHECK(file != NULL);
    CHECK(fgets(file_text, sizeof(file_text), file) != NULL);
    CHECK(strcmp(file_text, "selected=deep-thock\n") == 0);
    CHECK(fgets(file_text, sizeof(file_text), file) != NULL);
    CHECK(strcmp(file_text, "volume=100\n") == 0);
    (void)fclose(file);

    CHECK(soundlib_parse_volume("34", &volume_percent) == 0);
    CHECK(soundlib_save_volume_percent(volume_percent, error, sizeof(error)) == 0);
    CHECK(soundlib_volume_percent() == 34U);
    CHECK(soundlib_selected_id(library, selected, error, sizeof(error)) == 0);
    CHECK(strcmp(selected, "deep-thock") == 0);
    file = fopen(selected_path, "r");
    CHECK(file != NULL);
    CHECK(fgets(file_text, sizeof(file_text), file) != NULL);
    CHECK(strcmp(file_text, "selected=deep-thock\n") == 0);
    CHECK(fgets(file_text, sizeof(file_text), file) != NULL);
    CHECK(strcmp(file_text, "volume=34\n") == 0);
    (void)fclose(file);
    error[0] = '\0';
    CHECK(soundlib_save_volume_percent(SOUND_MAX_VOLUME_PERCENT + 1U, error,
                                       sizeof(error)) != 0);
    CHECK(strstr(error, "too large") != NULL);
    error[0] = '\0';
    CHECK(soundlib_parse_volume("-1", &volume_percent) != 0);
    CHECK(soundlib_parse_volume("400001", &volume_percent) != 0);
    CHECK(soundlib_volume_percent() == 34U);

    (void)snprintf(wav_path, sizeof(wav_path), "%s/test.wav", root);
    CHECK(write_test_wav(wav_path, 48000, 1, 0) == 0);
    CHECK(soundlib_import(library, wav_path, "My Keys", &imported, &duration_ms, error,
                          sizeof(error)) == 0);
    CHECK(strcmp(imported.id, "my-keys") == 0);
    CHECK(strcmp(imported.name, "My Keys") == 0);
    CHECK(imported.built_in == 0);
    CHECK(duration_ms == 1000);
    (void)snprintf(imported_dir, sizeof(imported_dir), "%s/keysmash/sounds/my-keys",
                   data_dir);
    CHECK(access(imported_dir, F_OK) == 0);
    (void)snprintf(file_text, sizeof(file_text), "%s/config.json", imported_dir);
    CHECK(access(file_text, R_OK) == 0);
    (void)snprintf(file_text, sizeof(file_text), "%s/sound.wav", imported_dir);
    CHECK(access(file_text, R_OK) == 0);

    CHECK(soundlib_scan(library, error, sizeof(error)) == 0);
    CHECK(library->count == 8);
    CHECK(soundlib_find(library, "My Keys") != NULL);
    CHECK(soundlib_find_id(library, "my-keys") != NULL);
    CHECK(soundlib_find_id(library, "my-keys")->built_in == 0);
    CHECK(soundlib_selected_id(library, selected, error, sizeof(error)) == 0);
    CHECK(strcmp(selected, "deep-thock") == 0);

    error[0] = '\0';
    CHECK(soundlib_import(library, wav_path, "My Keys", &imported, &duration_ms, error,
                          sizeof(error)) != 0);
    CHECK(strstr(error, "already exists") != NULL);

    error[0] = '\0';
    CHECK(soundlib_import(library, wav_path, "!!!", &imported, &duration_ms, error,
                          sizeof(error)) != 0);
    CHECK(strstr(error, "letter or digit") != NULL);

    error[0] = '\0';
    CHECK(soundlib_import(library, wav_path, "bad\nname", &imported, &duration_ms, error,
                          sizeof(error)) != 0);
    CHECK(strstr(error, "control characters") != NULL);

    (void)snprintf(empty_path, sizeof(empty_path), "%s/empty.wav", root);
    descriptor = open(empty_path, O_WRONLY | O_CREAT | O_TRUNC, 0600);
    CHECK(descriptor >= 0);
    CHECK(close(descriptor) == 0);
    error[0] = '\0';
    CHECK(soundlib_import(library, empty_path, "Empty", &imported, &duration_ms, error,
                          sizeof(error)) != 0);
    CHECK(strstr(error, "empty") != NULL);

    (void)snprintf(m4a_path, sizeof(m4a_path), "%s/sample.m4a", root);
    CHECK(create_text_file(m4a_path, "not really an m4a") == 0);
    error[0] = '\0';
    CHECK(soundlib_import(library, m4a_path, "M4A", &imported, &duration_ms, error,
                          sizeof(error)) != 0);
    CHECK(strstr(error, "M4A/AAC is not supported") != NULL);

    (void)snprintf(bad_wav, sizeof(bad_wav), "%s/bad.wav", root);
    CHECK(create_text_file(bad_wav, "this is not a valid wav file") == 0);
    error[0] = '\0';
    CHECK(soundlib_import(library, bad_wav, "Bad", &imported, &duration_ms, error,
                          sizeof(error)) != 0);
    CHECK(strstr(error, "Cannot decode") != NULL);

    (void)snprintf(long_wav, sizeof(long_wav), "%s/long.wav", root);
    CHECK(write_test_wav(long_wav, 48000, 6, 0) == 0);
    error[0] = '\0';
    CHECK(soundlib_import(library, long_wav, "Long", &imported, &duration_ms, error,
                          sizeof(error)) != 0);
    CHECK(strstr(error, "longer than 5 seconds") != NULL);

    (void)snprintf(huge_wav, sizeof(huge_wav), "%s/huge.wav", root);
    descriptor = open(huge_wav, O_WRONLY | O_CREAT | O_TRUNC, 0600);
    CHECK(descriptor >= 0);
    CHECK(ftruncate(descriptor, (off_t)SOUND_IMPORT_MAX_BYTES + 1) == 0);
    CHECK(close(descriptor) == 0);
    error[0] = '\0';
    CHECK(soundlib_import(library, huge_wav, "Huge", &imported, &duration_ms, error,
                          sizeof(error)) != 0);
    CHECK(strstr(error, "larger than 32 MiB") != NULL);

    (void)snprintf(second_wav, sizeof(second_wav), "%s/second.wav", root);
    CHECK(write_test_wav(second_wav, 22050, 1, 0) == 0);
    error[0] = '\0';
    CHECK(soundlib_import(library, second_wav, "Clock Work", &imported, &duration_ms,
                          error, sizeof(error)) == 0);
    CHECK(strcmp(imported.id, "clock-work") == 0);
    CHECK(duration_ms == 1000);

    CHECK(soundlib_scan(library, error, sizeof(error)) == 0);
    CHECK(library->count == 9);
    CHECK(soundlib_save_selected("my-keys", error, sizeof(error)) == 0);
    CHECK(soundlib_selected_id(library, selected, error, sizeof(error)) == 0);
    CHECK(strcmp(selected, "my-keys") == 0);
    CHECK(soundlib_volume_percent() == 34U);

    error[0] = '\0';
    CHECK(soundlib_remove(library, "Real Oreo Soft", removed, &was_selected, error,
                          sizeof(error)) != 0);
    CHECK(strstr(error, "built in") != NULL);

    CHECK(soundlib_remove(library, "Clock Work", removed, &was_selected, error,
                          sizeof(error)) == 0);
    CHECK(strcmp(removed, "clock-work") == 0);
    CHECK(was_selected == 0);
    CHECK(soundlib_selected_id(library, selected, error, sizeof(error)) == 0);
    CHECK(strcmp(selected, "my-keys") == 0);

    CHECK(soundlib_scan(library, error, sizeof(error)) == 0);
    CHECK(library->count == 8);
    CHECK(soundlib_remove(library, "My Keys", removed, &was_selected, error,
                          sizeof(error)) == 1);
    CHECK(strcmp(removed, "my-keys") == 0);
    CHECK(was_selected == 1);
    CHECK(access(imported_dir, F_OK) != 0);
    CHECK(soundlib_selected_id(library, selected, error, sizeof(error)) == 0);
    CHECK(strcmp(selected, "oreo") == 0);
    file = fopen(selected_path, "r");
    CHECK(file != NULL);
    CHECK(fgets(file_text, sizeof(file_text), file) != NULL);
    CHECK(strcmp(file_text, "selected=oreo\n") == 0);
    CHECK(fgets(file_text, sizeof(file_text), file) != NULL);
    CHECK(strcmp(file_text, "volume=34\n") == 0);
    (void)fclose(file);
    CHECK(soundlib_volume_percent() == 34U);

    CHECK(soundlib_scan(library, error, sizeof(error)) == 0);
    CHECK(library->count == 7);
    error[0] = '\0';
    CHECK(soundlib_remove(library, "my-keys", removed, &was_selected, error,
                          sizeof(error)) != 0);
    CHECK(strstr(error, "No sound matches") != NULL);

    free(library);
    result = nftw(root, remove_entry, 16, FTW_DEPTH | FTW_PHYS);
    CHECK(result == 0);
    (void)printf("Sound library OK: scan, selection, volume, import validation, remove fallback\n");
    return 0;
}
