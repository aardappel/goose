# PCM audio

`audio.goose` exposes a small sound-effects API. It owns no PCM in Goose:
`create_sound` validates and copies a slice to the native layer, which keeps it
until `release_sound` or `close`. Releasing a sound stops every voice referring
to it. This makes source-array lifetimes independent of asynchronous playback.

The implementation is `src/audio/audio.c` and `src/audio/audio_decode.c`; `audio_api.h` is its packed extern
boundary and JIT symbol list. `test/api_check.py audio` checks the C and Goose
declarations. The compiler tracks native audio calls and rejects them from
`thread_fn`, as it does for gfx, physics and ui. The native callback is C only.

## Mixing and ownership

The mixer has fixed tables of 256 sounds and 64 voices. IDs increase monotonically
and never reset, including across close/open. Exhaustion is explicit: sound or
voice creation returns zero. A completed voice frees its table slot, without
freeing PCM on the audio thread. A stale voice is harmless to stop or query.
There is no voice stealing, callback into user code, or unbounded callback work.

Each voice has a fractional source position, volume, stereo balance, pitch and
looping flag. The step is `source_rate / output_rate * pitch`. Linear
interpolation blends adjacent source frames; a loop blends the end into its
first frame, while a one-shot holds its final sample through the final fractional
frame. Mono duplicates into stereo. Pan attenuates the opposite side. All voices
sum into stereo f32 and the result clips to `[-1, 1]`. This is deliberately a
sound-effects mixer, not a band-limited music resampler or an effects engine.

`seek` sets the source position under the stream lock; past the end it wraps a
looping voice and holds any other at its last frame. `voice_position` reports
what is heard rather than what is mixed: the source position less the frames
queued in the stream and the device's buffer, scaled by the voice's step, plus
the time since the last callback, at most what that callback mixed, which
smooths it between callbacks. Offline there is nothing in between, so it is the
source position itself.

`open` initializes only SDL's audio subsystem and opens a stereo f32 stream to
the default playback device. SDL performs the conversion to the physical device
format. Its get callback fills requests in blocks of at most 256 frames. The
stream lock protects tables and error text. Main-thread PCM allocation/copy and
release happen outside that lock; only table publication/removal occurs inside.
Closing destroys the stream (synchronizing with its callback), then frees PCM
and decrements only SDL's audio subsystem reference. gfx can close independently.

`open_offline` starts no SDL subsystem, device or thread. `render` advances the
same mixer synchronously, giving tests exact samples and exact completion
boundaries. It also permits a program to generate PCM for its own file writer.

## Files

`load` reads a path on the calling thread, decodes the whole file to
interleaved f32 PCM, and publishes it through the same slot path as
`create_sound`. The mixer then resamples from the file's rate. WAV, MP3, OGG
Vorbis and FLAC are recognized from the bytes, not from the extension.
Decoding is miniaudio 0.11.22 (`third_party/miniaudio/`), with the stb_vorbis
copy shipped in that release so OGG Vorbis is included. Opus is not.

A decoder that emits more than two channels is asked to mix down to stereo.
Mono stays mono. Samples outside `[-1, 1]` are clamped, because `create_sound`
rejects them and decoded MP3 and Vorbis routinely overshoot by a fraction.
Non-finite samples, an empty file, a rate outside 8000..192000 Hz, a missing
file and a file that is not one of those formats set `error()` and return a
zero sound. The decoded PCM is capped at 1 GiB (about 45 minutes of stereo at
48000 Hz). Nothing is streamed: the file is resident for as long as the sound
is.

`pause` leaves the voice in its slot and out of the mix, so `playing` is
false and the playhead does not move. `voice_position` then reports that
playhead directly, without the device-buffer adjustment used for a voice that
is actually mixing. `resume` puts it back. `seek` and the setters work on a
paused voice. `set_volume`, `set_pan`, `set_pitch` and `set_looping` change
one field and use the same ranges as `set_voice`. `get_duration` is
`frames / rate` of the sound, so pitch does not change it. `is_playing` and
`get_position` are the same functions as `playing` and `voice_position`.

## Builds and validation

Audio is a module of the gfx package (`audio.goose`, its layer
in `src/audio/`), which shares one SDL build between gfx, audio
and ui (`docs/gfx.md`); `-DGOOSE_BUILTIN_LIBS=all` compiles it into
the compiler, and `--audio-link msvc|cc` then prints the package's response
file.

The normal test runner includes `test/audio/audio_mixer.goose`,
`audio_errors.goose` and `audio_load.goose` in JIT and generated-C runs. They exercise PCM ownership,
stereo, rate conversion, interpolation, gain, pan, pitch, loop boundaries,
overlap, clipping, exhaustion, stale handles, close/open, bad input, loading a
generated WAV, pause and the single-field setters. MP3, OGG and FLAC share
that WAV's decoder path; the C test does not ship those fixtures.
`audio_err_thread.goose` tests the main-thread restriction.

The explicit `goose_audio_test` CMake target uses SDL's dummy driver to exercise
the actual callback, device-open failure and recovery, nonfinite inputs,
packed unaligned slices, concurrent table access, release during playback, close/reopen,
and loading generated WAV files (including out-of-range samples clamped into
`[-1, 1]`), a missing file and a corrupt file. Run, for
example, `cmake --build build --config Release --target goose_audio_test`, then
`build/Release/goose_audio_test.exe` on Windows (or `build/goose_audio_test` with
a single-config generator). It needs no window, GPU, speakers, or audio session.
Physical-device behavior still depends on the platform backend; dummy and offline
tests do not establish audible quality, device-loss recovery, or real latency.
