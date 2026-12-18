/* SDL dummy-device coverage. Build target goose_audio_test, then run it.
   Does not need a window, GPU, speakers, or an interactive audio session. */
#include "../src/audio/audio_api.h"
#include <SDL3/SDL.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CHECK(condition) do { \
    if (!(condition)) { \
        char error[1024] = { 0 }; \
        gs_audio_error((gs_audio_bytes){ (uint8_t *)error, sizeof error - 1 }); \
        fprintf(stderr, "line %d: %s: %s\n", __LINE__, #condition, error); \
        exit(1); \
    } \
} while (0)

static bool error_has(const char *part) {
    char error[1024] = { 0 };
    gs_audio_error((gs_audio_bytes){ (uint8_t *)error, sizeof error - 1 });
    return strstr(error, part) != NULL;
}

static void put_u16(uint8_t *p, unsigned v) {
    p[0] = (uint8_t)v;
    p[1] = (uint8_t)(v >> 8);
}
static void put_u32(uint8_t *p, unsigned v) {
    p[0] = (uint8_t)v;
    p[1] = (uint8_t)(v >> 8);
    p[2] = (uint8_t)(v >> 16);
    p[3] = (uint8_t)(v >> 24);
}

static void write_f32_wav(const char *path, const float *samples, int frames, int rate,
                          int channels) {
    size_t data_bytes = (size_t)frames * (size_t)channels * sizeof(float);
    size_t total = 44 + data_bytes;
    uint8_t *bytes = (uint8_t *)malloc(total);
    CHECK(bytes);
    memset(bytes, 0, total);
    memcpy(bytes, "RIFF", 4);
    put_u32(bytes + 4, (unsigned)(36 + data_bytes));
    memcpy(bytes + 8, "WAVE", 4);
    memcpy(bytes + 12, "fmt ", 4);
    put_u32(bytes + 16, 16);
    put_u16(bytes + 20, 3);
    put_u16(bytes + 22, (unsigned)channels);
    put_u32(bytes + 24, (unsigned)rate);
    put_u32(bytes + 28, (unsigned)(rate * channels * 4));
    put_u16(bytes + 32, (unsigned)(channels * 4));
    put_u16(bytes + 34, 32);
    memcpy(bytes + 36, "data", 4);
    put_u32(bytes + 40, (unsigned)data_bytes);
    memcpy(bytes + 44, samples, data_bytes);
    CHECK(SDL_SaveFile(path, bytes, total));
    free(bytes);
}

static gs_audio_sound load_path(const char *path) {
    return gs_audio_load((gs_audio_bytes){ (uint8_t *)path, (int64_t)strlen(path) });
}

static void test_files(void) {
    const char *tone_path = "goose_audio_tone.wav";
    const char *hot_path = "goose_audio_hot.wav";
    const char *stereo_path = "goose_audio_stereo.wav";
    const char *garbage_path = "goose_audio_garbage.bin";
    const char *missing = "goose_audio_missing.wav";

    CHECK(!load_path(missing).id);
    CHECK(error_has("audio is not open"));
    CHECK(gs_audio_open(48000, 1));
    CHECK(!gs_audio_load((gs_audio_bytes){ (uint8_t *)"", 0 }).id);
    CHECK(error_has("audio file path is empty"));
    CHECK(!load_path(missing).id);
    CHECK(error_has("could not read audio file"));

    CHECK(SDL_SaveFile(garbage_path, "not audio", 9));
    CHECK(!load_path(garbage_path).id);
    CHECK(error_has("unsupported or corrupt audio file"));

    float tone[4] = { 0.0f, 0.5f, 1.0f, -1.0f };
    write_f32_wav(tone_path, tone, 4, 48000, 1);
    gs_audio_sound sound = load_path(tone_path);
    CHECK(sound.id);
    CHECK(gs_audio_duration(sound) == 4.0 / 48000.0);
    gs_audio_voice once = gs_audio_play(sound, 1, 0, 1, 0);
    float out[8];
    CHECK(gs_audio_render((gs_audio_f32_slice){ out, 8 }));
    CHECK(out[0] == 0 && out[1] == 0 && out[2] == 0.5f && out[3] == 0.5f);
    CHECK(out[4] == 1 && out[5] == 1 && out[6] == -1 && out[7] == -1);
    CHECK(!gs_audio_playing(once));

    float hot[2] = { 1.5f, -1.5f };
    write_f32_wav(hot_path, hot, 2, 48000, 1);
    gs_audio_sound clamped = load_path(hot_path);
    CHECK(clamped.id);
    CHECK(gs_audio_play(clamped, 1, 0, 1, 0).id);
    float clipped[4];
    CHECK(gs_audio_render((gs_audio_f32_slice){ clipped, 4 }));
    CHECK(clipped[0] == 1 && clipped[1] == 1 && clipped[2] == -1 && clipped[3] == -1);

    float stereo[2] = { 0.25f, -0.5f };
    write_f32_wav(stereo_path, stereo, 1, 48000, 2);
    gs_audio_sound side = load_path(stereo_path);
    CHECK(side.id);
    CHECK(gs_audio_duration(side) == 1.0 / 48000.0);
    CHECK(gs_audio_play(side, 1, 0, 1, 0).id);
    float pair[2];
    CHECK(gs_audio_render((gs_audio_f32_slice){ pair, 2 }));
    CHECK(pair[0] == 0.25f && pair[1] == -0.5f);

    gs_audio_voice voice = gs_audio_play(sound, 1, 0, 1, 1);
    float block[4];
    CHECK(gs_audio_render((gs_audio_f32_slice){ block, 4 }));
    double pos = gs_audio_voice_position(voice);
    CHECK(fabs(pos - 2.0 / 48000.0) < 1e-12);
    gs_audio_pause(voice);
    CHECK(!gs_audio_playing(voice));
    CHECK(gs_audio_render((gs_audio_f32_slice){ block, 4 }));
    CHECK(block[0] == 0 && block[1] == 0 && block[2] == 0 && block[3] == 0);
    CHECK(gs_audio_voice_position(voice) == pos);
    CHECK(gs_audio_seek(voice, 0));
    CHECK(gs_audio_voice_position(voice) == 0);
    gs_audio_resume(voice);
    CHECK(gs_audio_playing(voice));
    CHECK(gs_audio_set_volume(voice, 0.5f));
    CHECK(!gs_audio_set_volume(voice, 1.5f));
    CHECK(gs_audio_set_pan(voice, -1));
    CHECK(!gs_audio_set_pan(voice, 2));
    CHECK(gs_audio_set_pitch(voice, 2));
    CHECK(!gs_audio_set_pitch(voice, 0));
    CHECK(gs_audio_set_looping(voice, 0));
    gs_audio_stop(voice);
    CHECK(!gs_audio_set_looping(voice, 1));
    CHECK(gs_audio_duration((gs_audio_sound){ 0 }) == 0);

    gs_audio_close();
    remove(tone_path);
    remove(hot_path);
    remove(stereo_path);
    remove(garbage_path);
    puts("file load: wav, errors, pause, setters passed");
}

int main(void) {
    // Packed Goose fields need not align their f32 slices.
    CHECK(gs_audio_open(48000, 1));
    unsigned char packed[9] = { 0 };
    float sample = 0.5f;
    memcpy(packed + 1, &sample, sizeof sample);
    gs_audio_sound unaligned = gs_audio_create_sound(
        (gs_audio_f32_slice){ (float *)(packed + 1), 1 }, 48000, 1);
    CHECK(unaligned.id);
    CHECK(gs_audio_play(unaligned, 1, 0, 1, 0).id);
    CHECK(gs_audio_render((gs_audio_f32_slice){ (float *)(packed + 1), 2 }));
    float pair[2];
    memcpy(pair, packed + 1, sizeof pair);
    CHECK(pair[0] == 0.5f && pair[1] == 0.5f);
    gs_audio_close();

    CHECK(SDL_SetHint(SDL_HINT_AUDIO_DRIVER, "goose-nonexistent-driver"));
    CHECK(!gs_audio_open(48000, 0));
    CHECK(SDL_SetHint(SDL_HINT_AUDIO_DRIVER, "dummy"));
    CHECK(SDL_InitSubSystem(SDL_INIT_EVENTS));
    CHECK(gs_audio_open(48000, 0));
    CHECK(!gs_audio_open(48000, 0));
    float output[2];
    CHECK(!gs_audio_render((gs_audio_f32_slice){ output, 2 }));

    float pcm[480] = { 0.25f };
    gs_audio_sound sound = gs_audio_create_sound((gs_audio_f32_slice){ pcm, 480 }, 48000, 1);
    CHECK(sound.id);
    gs_audio_voice voice = gs_audio_play(sound, 1, 0, 1, 0);
    CHECK(voice.id);
    // Observe actual callback progress, with a generous bounded deadline.
    Uint64 deadline = SDL_GetTicks() + 3000;
    while (gs_audio_playing(voice) && SDL_GetTicks() < deadline) SDL_Delay(1);
    CHECK(!gs_audio_playing(voice));

    float invalid[] = { NAN, INFINITY, -INFINITY };
    for (int i = 0; i < 3; ++i) {
        CHECK(!gs_audio_create_sound((gs_audio_f32_slice){ &invalid[i], 1 }, 48000, 1).id);
        CHECK(!gs_audio_play(sound, invalid[i], 0, 1, 0).id);
        CHECK(!gs_audio_play(sound, 1, invalid[i], 1, 0).id);
        CHECK(!gs_audio_play(sound, 1, 0, invalid[i], 0).id);
    }
    CHECK(!gs_audio_create_sound((gs_audio_f32_slice){ NULL, 1 }, 48000, 1).id);
    CHECK(!gs_audio_create_sound((gs_audio_f32_slice){ pcm, -1 }, 48000, 1).id);
    CHECK(!gs_audio_create_sound((gs_audio_f32_slice){ pcm, INT64_MAX }, 48000, 1).id);

    // Concurrent callback reads versus main-thread updates, stop and release.
    for (int i = 0; i < 200; ++i) {
        gs_audio_sound effect = gs_audio_create_sound((gs_audio_f32_slice){ pcm, 480 }, 44100, 1);
        CHECK(effect.id);
        gs_audio_voice active = gs_audio_play(effect, 0.5f, -0.5f, 0.5f, 1);
        CHECK(active.id);
        CHECK(gs_audio_set_voice(active, 0.25f, 0.5f, 2));
        if (i % 8 == 0) SDL_Delay(1);
        CHECK(gs_audio_release_sound(effect));
        CHECK(!gs_audio_playing(active));
    }
    voice = gs_audio_play(sound, 1, 0, 1, 1);
    CHECK(voice.id);
    gs_audio_close();  // Must synchronize with an active callback before free.
    CHECK(SDL_WasInit(SDL_INIT_EVENTS) != 0);
    CHECK(!gs_audio_playing(voice));
    CHECK(gs_audio_open(44100, 0));
    CHECK(!gs_audio_play(sound, 1, 0, 1, 0).id);
    gs_audio_close();
    SDL_QuitSubSystem(SDL_INIT_EVENTS);
    puts("dummy device: callback, errors, resource churn, close/reopen passed");
    test_files();
    return 0;
}
