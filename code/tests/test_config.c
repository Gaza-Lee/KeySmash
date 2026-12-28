#include "pack.h"

#include <stdio.h>
#include <string.h>
#include <unistd.h>

#define CHECK(condition)                                                          \
    do {                                                                          \
        if (!(condition)) {                                                        \
            (void)fprintf(stderr, "FAILED %s:%d: %s\n", __FILE__, __LINE__,      \
                          #condition);                                             \
            return 1;                                                            \
        }                                                                          \
    } while (0)

typedef struct {
    const char *id;
    const char *name;
    float volume;
} ExpectedPack;

int main(void)
{
    static const ExpectedPack packs[] = {
        {"oreo", "Real Oreo Soft", 1.0F},
        {"red", "Real Red Soft", 1.0F},
        {"topre", "Real Topre Soft", 1.0F},
        {"asmr-cream", "ASMR Cream", 0.6F},
        {"deep-thock", "Deep Thock", 0.6F},
        {"velvet-deep", "Velvet Deep", 0.6F},
        {"wooden-keys", "Wooden Keys", 0.6F}
    };
    SoundPack pack;
    char error[512];
    char directory[256];
    char audio[512];
    size_t p;
    size_t i;

    CHECK(pack_key_name_count() == 106);
    CHECK(strcmp(pack_key_name_at(0), "Escape") == 0);
    CHECK(pack_key_name_at(106) == NULL);

    for (p = 0; p < sizeof(packs) / sizeof(packs[0]); ++p) {
        error[0] = '\0';
        (void)snprintf(directory, sizeof(directory), "../packs/%s", packs[p].id);
        CHECK(pack_load(&pack, directory, error, sizeof(error)) == 0);
        CHECK(strcmp(pack.name, packs[p].name) == 0);
        CHECK(strcmp(pack.audio_file, "sound.ogg") == 0);
        CHECK(pack.mapped_key_count > 0);
        CHECK(pack.mapped_key_count <= 106);
        CHECK(pack.segment_count > 0);
        CHECK(pack.segment_count <= PACK_MAX_SEGMENTS);
        CHECK(pack.volume > packs[p].volume - 0.01F &&
              pack.volume < packs[p].volume + 0.01F);
        CHECK(pack.key_segments[KEY_A] != 0);
        CHECK(pack.key_segments[KEY_SPACE] != 0);
        CHECK(pack.key_segments[KEY_ENTER] != 0);
        for (i = 0; i < KEY_CNT; ++i) {
            CHECK(pack.key_segments[i] <= pack.segment_count);
        }

        for (i = 0; i < pack.segment_count; ++i) {
            CHECK(pack.segments[i].start_ms < pack.segments[i].end_ms);
            CHECK(pack.segments[i].end_ms <= 120000U);
        }
        (void)snprintf(audio, sizeof(audio), "%s/%s", directory, pack.audio_file);
        CHECK(access(audio, R_OK) == 0);
        (void)printf("Pack config OK: %s (%u keys, %u segments, %.2f volume)\n",
                     pack.name, pack.mapped_key_count, pack.segment_count,
                     (double)pack.volume);
    }

    error[0] = '\0';
    CHECK(pack_load(&pack, "../packs/does-not-exist", error, sizeof(error)) != 0);
    CHECK(error[0] != '\0');
    return 0;
}
