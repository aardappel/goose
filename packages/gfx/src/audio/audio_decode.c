/* Decodes a whole file into f32 PCM the mixer already understands: one or
   two channels, at the file's own rate. miniaudio downmixes anything wider
   than stereo. Samples a decoder leaves slightly outside [-1, 1] are clamped;
   create_sound rejects those, and load must not. */
#include "audio_decode.h"
#include "miniaudio_config.h"
#include "miniaudio.h"
#include <math.h>
#include <stdlib.h>
#include <string.h>

/* One gibibyte of f32 samples: about 45 minutes of stereo at 48000 Hz. */
static const int64_t AUDIO_DECODE_MAX_SAMPLES = (int64_t)1024 * 1024 * 1024 / (int64_t)sizeof(float);

static const char *audio_open_decoder(const void *data, size_t size, ma_uint32 request_channels,
                                      ma_decoder *decoder, ma_uint32 *channels, ma_uint32 *rate) {
    ma_decoder_config config = ma_decoder_config_init(ma_format_f32, request_channels, 0);
    if (ma_decoder_init_memory(data, size, &config, decoder) != MA_SUCCESS)
        return "unsupported or corrupt audio file";
    *channels = decoder->outputChannels;
    *rate = decoder->outputSampleRate;
    return NULL;
}

const char *audio_decode_memory(const void *data, int64_t size, audio_decoded *out) {
    memset(out, 0, sizeof *out);
    if (!data || size <= 0) return "audio file is empty";

    ma_decoder decoder;
    ma_uint32 channels = 0, rate = 0;
    const char *error = audio_open_decoder(data, (size_t)size, 0, &decoder, &channels, &rate);
    if (error) return error;
    if (channels > 2) {
        ma_decoder_uninit(&decoder);
        error = audio_open_decoder(data, (size_t)size, 2, &decoder, &channels, &rate);
        if (error) return error;
    }
    if (channels != 1 && channels != 2) {
        ma_decoder_uninit(&decoder);
        return "a sound must have one or two channels";
    }
    if (rate < 8000 || rate > 192000) {
        ma_decoder_uninit(&decoder);
        return "sample rate must be 8000..192000 Hz";
    }

    int64_t room = AUDIO_DECODE_MAX_SAMPLES / (int64_t)channels;
    int64_t frames = 0, cap = 0;
    float *pcm = NULL;
    for (;;) {
        if (frames == cap) {
            if (frames >= room) {
                error = "audio file is too long to decode into memory";
                break;
            }
            int64_t next = cap == 0 ? 4096 : cap * 2;
            if (next < cap || next > room) next = room;
            float *grown = (float *)realloc(pcm, (size_t)next * (size_t)channels * sizeof(float));
            if (!grown) {
                error = "out of memory decoding audio";
                break;
            }
            pcm = grown;
            cap = next;
        }
        ma_uint64 got = 0;
        ma_uint64 want = (ma_uint64)(cap - frames);
        float *dst = pcm + frames * (int64_t)channels;
        ma_result result = ma_decoder_read_pcm_frames(&decoder, dst, want, &got);
        if (result != MA_SUCCESS && result != MA_AT_END) {
            error = "unsupported or corrupt audio file";
            break;
        }
        frames += (int64_t)got;
        if (got == 0 || got < want || result == MA_AT_END) break;
    }
    ma_decoder_uninit(&decoder);
    if (!error && frames <= 0) error = "audio file has no samples";
    if (error) {
        free(pcm);
        return error;
    }

    int64_t count = frames * (int64_t)channels;
    for (int64_t i = 0; i < count; ++i) {
        float sample = pcm[i];
        if (!isfinite(sample)) {
            free(pcm);
            return "decoded audio contains non-finite samples";
        }
        if (sample > 1) sample = 1;
        else if (sample < -1) sample = -1;
        pcm[i] = sample;
    }
    float *exact = (float *)realloc(pcm, (size_t)count * sizeof(float));
    if (exact) pcm = exact;
    out->samples = pcm;
    out->frames = frames;
    out->rate = (int)rate;
    out->channels = (int)channels;
    return NULL;
}
