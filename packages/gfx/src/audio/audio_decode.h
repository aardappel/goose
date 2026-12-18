/* Whole-file decode of WAV, MP3, OGG Vorbis and FLAC to interleaved f32 PCM.
   The caller owns samples on success. On failure nothing is owned and the
   return value is a static error string. */
#ifndef GS_AUDIO_DECODE_H
#define GS_AUDIO_DECODE_H
#include <stdint.h>

typedef struct {
    float *samples;
    int64_t frames;
    int rate;
    int channels;
} audio_decoded;

const char *audio_decode_memory(const void *data, int64_t size, audio_decoded *out);
#endif
