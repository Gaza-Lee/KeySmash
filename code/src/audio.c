#include "audio.h"

#include "miniaudio.h"

#include <math.h>
#include <stdatomic.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define OUTPUT_RATE 48000U
#define OUTPUT_CHANNELS 2U
#define PERIOD_FRAMES 128U
#define MAX_VOICES 32U
#define QUEUE_CAPACITY 64U
#define QUEUE_MASK (QUEUE_CAPACITY - 1U)

typedef struct {
    uint32_t start_frame;
    uint32_t end_frame;
} AudioSegment;

typedef struct {
    uint32_t position;
    uint32_t end;
    unsigned char active;
} Voice;

struct Audio {
    ma_device device;
    const SoundPack *pack;
    float *pcm;
    ma_uint64 pcm_frame_count;
    AudioSegment segments[PACK_MAX_SEGMENTS];
    Voice voices[MAX_VOICES];
    unsigned int active_voice_count;
    unsigned char queue[QUEUE_CAPACITY];
    atomic_uint queue_head;
    atomic_uint queue_tail;
    /* Overall volume percentage; 100 means unity gain. */
    atomic_uint volume_percent;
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

static void start_voice(Audio *audio, unsigned char segment_index)
{
    unsigned int i;
    unsigned int slot = MAX_VOICES;
    uint32_t shortest_remaining = UINT32_MAX;
    const AudioSegment *segment = &audio->segments[segment_index];

    for (i = 0; i < MAX_VOICES; ++i) {
        if (!audio->voices[i].active) {
            slot = i;
            break;
        }
        if (audio->voices[i].end - audio->voices[i].position < shortest_remaining) {
            shortest_remaining = audio->voices[i].end - audio->voices[i].position;
            slot = i;
        }
    }
    if (!audio->voices[slot].active) {
        ++audio->active_voice_count;
    }
    audio->voices[slot].position = segment->start_frame;
    audio->voices[slot].end = segment->end_frame;
    audio->voices[slot].active = 1;
}

static void data_callback(ma_device *device, void *output, const void *input,
                          ma_uint32 frame_count)
{
    Audio *audio = device->pUserData;
    float *samples = output;
    unsigned int tail;
    unsigned int i;
    unsigned int volume_percent;
    unsigned int mixed = 0;
    float gain;

    (void)input;
    tail = atomic_load_explicit(&audio->queue_tail, memory_order_relaxed);
    while (tail != atomic_load_explicit(&audio->queue_head, memory_order_acquire)) {
        start_voice(audio, audio->queue[tail]);
        tail = (tail + 1U) & QUEUE_MASK;
    }
    atomic_store_explicit(&audio->queue_tail, tail, memory_order_release);
    if (audio->active_voice_count == 0) {
        memset(samples, 0, (size_t)frame_count * OUTPUT_CHANNELS * sizeof(*samples));
        return;
    }

    volume_percent = atomic_load_explicit(&audio->volume_percent, memory_order_relaxed);
    gain = audio->pack->volume * (float)volume_percent * 0.01F;
    for (i = 0; i < MAX_VOICES; ++i) {
        Voice *voice = &audio->voices[i];
        ma_uint32 frames;
        ma_uint32 samples_to_mix;
        ma_uint32 sample;
        const float *restrict source;
        float *restrict destination = samples;

        if (!voice->active) {
            continue;
        }
        frames = voice->end - voice->position;
        if (frames > frame_count) {
            frames = frame_count;
        }
        samples_to_mix = frames * OUTPUT_CHANNELS;
        source = audio->pcm + (size_t)voice->position * OUTPUT_CHANNELS;
        if (mixed) {
            for (sample = 0; sample < samples_to_mix; ++sample) {
                destination[sample] += source[sample] * gain;
            }
        } else {
            ma_uint32 output_samples = frame_count * OUTPUT_CHANNELS;

            for (sample = 0; sample < samples_to_mix; ++sample) {
                destination[sample] = source[sample] * gain;
            }
            if (samples_to_mix < output_samples) {
                memset(destination + samples_to_mix, 0,
                       (size_t)(output_samples - samples_to_mix) * sizeof(*destination));
            }
            mixed = 1;
        }
        voice->position += frames;
        if (voice->position >= voice->end) {
            voice->active = 0;
            --audio->active_voice_count;
        }
    }

    for (i = 0; i < frame_count * OUTPUT_CHANNELS; ++i) {
        if (samples[i] > 1.0F) {
            samples[i] = 1.0F;
        } else if (samples[i] < -1.0F) {
            samples[i] = -1.0F;
        }
    }
}

int audio_open(Audio **out, const SoundPack *pack, const char *pack_dir,
               unsigned int volume_percent, char *error, size_t error_size)
{
    Audio *audio;
    ma_decoder_config decoder_config;
    ma_device_config device_config;
    ma_result result;
    char path[4096];
    unsigned int i;

    *out = NULL;
    audio = calloc(1, sizeof(*audio));
    if (audio == NULL) {
        set_error(error, error_size, "Out of memory while initializing audio");
        return -1;
    }
    audio->pack = pack;
    atomic_init(&audio->queue_head, 0);
    atomic_init(&audio->queue_tail, 0);
    atomic_init(&audio->volume_percent, volume_percent);

    if (snprintf(path, sizeof(path), "%s/%s", pack_dir, pack->audio_file) >=
        (int)sizeof(path)) {
        set_error(error, error_size, "Audio file path is too long");
        goto fail;
    }
    decoder_config = ma_decoder_config_init(ma_format_f32, OUTPUT_CHANNELS, OUTPUT_RATE);
    result = ma_decode_file(path, &decoder_config, &audio->pcm_frame_count,
                            (void **)&audio->pcm);
    if (result != MA_SUCCESS) {
        set_error(error, error_size, "Cannot decode %s: %s", path,
                  ma_result_description(result));
        goto fail;
    }
    if (audio->pcm_frame_count == 0 || audio->pcm_frame_count > UINT32_MAX) {
        set_error(error, error_size, "Audio file has an unsupported length");
        goto fail;
    }

    for (i = 0; i < pack->segment_count; ++i) {
        uint64_t start = (uint64_t)pack->segments[i].start_ms * OUTPUT_RATE / 1000U;
        uint64_t end = (uint64_t)pack->segments[i].end_ms * OUTPUT_RATE / 1000U;

        if (end > audio->pcm_frame_count) {
            end = audio->pcm_frame_count;
        }
        if (start >= end) {
            set_error(error, error_size, "A key's audio segment is outside the sound file");
            goto fail;
        }
        audio->segments[i].start_frame = (uint32_t)start;
        audio->segments[i].end_frame = (uint32_t)end;
    }

    device_config = ma_device_config_init(ma_device_type_playback);
    device_config.playback.format = ma_format_f32;
    device_config.playback.channels = OUTPUT_CHANNELS;
    device_config.sampleRate = OUTPUT_RATE;
    device_config.dataCallback = data_callback;
    device_config.pUserData = audio;
    device_config.periodSizeInFrames = PERIOD_FRAMES;
    device_config.periods = 2;
    device_config.performanceProfile = ma_performance_profile_low_latency;

    result = ma_device_init(NULL, &device_config, &audio->device);
    if (result != MA_SUCCESS) {
        set_error(error, error_size, "Cannot open audio output: %s",
                  ma_result_description(result));
        goto fail;
    }
    result = ma_device_start(&audio->device);
    if (result != MA_SUCCESS) {
        set_error(error, error_size, "Cannot start audio output: %s",
                  ma_result_description(result));
        ma_device_uninit(&audio->device);
        goto fail;
    }
    *out = audio;
    return 0;

fail:
    if (audio->pcm != NULL) {
        ma_free(audio->pcm, NULL);
    }
    free(audio);
    return -1;
}

void audio_close(Audio *audio)
{
    if (audio == NULL) {
        return;
    }
    ma_device_uninit(&audio->device);
    ma_free(audio->pcm, NULL);
    free(audio);
}

void audio_set_volume_percent(Audio *audio, unsigned int percent)
{
    if (audio == NULL) {
        return;
    }
    atomic_store_explicit(&audio->volume_percent, percent, memory_order_relaxed);
}

void audio_play_key(Audio *audio, unsigned int keycode)
{
    uint8_t segment;
    unsigned int head;
    unsigned int next;

    if (keycode >= KEY_CNT) {
        return;
    }
    segment = audio->pack->key_segments[keycode];
    if (segment == 0) {
        return;
    }

    head = atomic_load_explicit(&audio->queue_head, memory_order_relaxed);
    next = (head + 1U) & QUEUE_MASK;
    if (next == atomic_load_explicit(&audio->queue_tail, memory_order_acquire)) {
        return;
    }
    audio->queue[head] = (unsigned char)(segment - 1U);
    atomic_store_explicit(&audio->queue_head, next, memory_order_release);
}

void audio_describe(const Audio *audio, char *buffer, size_t buffer_size)
{
    ma_backend backend = audio->device.pContext->backend;
    ma_uint32 period = audio->device.playback.internalPeriodSizeInFrames;
    double milliseconds = (double)period * 1000.0 / OUTPUT_RATE;

    (void)snprintf(buffer, buffer_size, "%s audio, %u Hz, %u-frame period (%.1f ms)",
                   ma_get_backend_name(backend), OUTPUT_RATE, period, milliseconds);
}

int audio_probe_file(const char *path, uint32_t max_duration_ms, uint32_t *duration_ms,
                     char *error, size_t error_size)
{
    ma_decoder_config config = ma_decoder_config_init(ma_format_f32, OUTPUT_CHANNELS,
                                                       OUTPUT_RATE);
    ma_decoder decoder;
    ma_result result;
    float buffer[4096U * OUTPUT_CHANNELS];
    uint64_t total_frames = 0;
    uint64_t maximum_frames = (uint64_t)max_duration_ms * OUTPUT_RATE / 1000U;
    float peak = 0.0F;
    int outcome = 0;

    result = ma_decoder_init_file(path, &config, &decoder);
    if (result != MA_SUCCESS) {
        set_error(error, error_size, "Cannot decode audio file: %s",
                  ma_result_description(result));
        return -1;
    }
    for (;;) {
        ma_uint64 frames_read = 0;
        ma_uint64 i;

        result = ma_decoder_read_pcm_frames(&decoder, buffer, 4096U, &frames_read);
        if (result != MA_SUCCESS && result != MA_AT_END) {
            set_error(error, error_size, "Cannot decode audio file: %s",
                      ma_result_description(result));
            outcome = -1;
            break;
        }
        for (i = 0; i < frames_read * OUTPUT_CHANNELS; ++i) {
            float magnitude = fabsf(buffer[i]);
            if (magnitude > peak) {
                peak = magnitude;
            }
        }
        total_frames += frames_read;
        if (total_frames > maximum_frames) {
            set_error(error, error_size, "Audio is longer than %u seconds",
                      max_duration_ms / 1000U);
            outcome = 1;
            break;
        }
        if (result == MA_AT_END || frames_read == 0) {
            break;
        }
    }
    (void)ma_decoder_uninit(&decoder);
    if (outcome != 0) {
        return outcome;
    }
    if (total_frames == 0) {
        set_error(error, error_size, "Audio file contains no playable sound");
        return -1;
    }
    if (peak < 0.00001F) {
        set_error(error, error_size, "Audio file is silent");
        return -1;
    }
    *duration_ms = (uint32_t)((total_frames * 1000U + OUTPUT_RATE - 1U) / OUTPUT_RATE);
    return 0;
}
