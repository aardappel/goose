// PCM sound effects, independent of gfx or a window. The optional native
// layer uses SDL3 for playback and the same mixer for offline output.
// All calls belong on the main thread; SDL's audio thread never runs Goose.
namespace audio;
import std;

let MAX_SOUNDS: i32 = 256;
let MAX_VOICES: i32 = 64;

// Zero means no resource. Handles are not reused after release or close.
struct Sound { id: u64 }
struct Voice { id: u64 }

extern fn available() -> bool = "gs_audio_available";
extern fn open_raw(sample_rate: i64, offline: bool) -> bool = "gs_audio_open";

// Open the default device. Rates for output and sounds: 8000..192000 Hz.
// Only one mixer may be open. Failed device creation leaves audio closed.
fn open(sample_rate: i64 = 48000) -> bool { open_raw(sample_rate, false) }

// No device or background thread; render() advances playback explicitly.
fn open_offline(sample_rate: i64 = 48000) -> bool { open_raw(sample_rate, true) }

// Stop playback and release all sounds. Harmless when already closed.
extern fn close() = "gs_audio_close";
extern fn error_into(out: u8[:]) -> i64 = "gs_audio_error";

// Last error: failed calls return false or a zero handle; successes do not
// clear this message. Invalid arguments and resource exhaustion are recoverable.
fn error() -> u8[>..] {
    var text: u8[>..] = [];
    text.resize(1024, 0);
    let n = error_into(text);
    text.resize(min(n, 1024));
    return text;
}

// Copies finite f32 PCM in [-1, 1] into native-owned storage. The source can
// immediately be changed or freed. Mono or interleaved stereo (left/right).
extern fn create_sound_raw(samples: const f32[:],
                          sample_rate: i64, channels: i64) -> Sound = "gs_audio_create_sound";
fn create_sound(samples: const f32[:], sample_rate: i64 = 48000,
                channels: i64 = 1) -> Sound {
    create_sound_raw(samples, sample_rate, channels)
}

// Decodes a WAV, MP3, OGG Vorbis or FLAC file into the same owned PCM as
// create_sound. The whole file is decoded on the caller thread. Samples a
// decoder leaves outside [-1, 1] are clamped. Zero on failure; see error().
extern fn load(path: const u8[:]) -> Sound = "gs_audio_load";

// Stops every voice using the sound, then frees its samples. Zero is harmless;
// a stale nonzero handle returns false with an error.
extern fn release_sound(sound: Sound) -> bool = "gs_audio_release_sound";

// Each play starts an independent voice. Limits: 256 sounds, 64 simultaneous
// voices. Completed voices recycle automatically; exhaustion never steals.
// volume: 0..1; pan: -1 (left)..1 (right), 0 centered; pitch: 0.125..8.
// Pan attenuates the opposite channel (stereo balance). Pitch changes speed
// and duration together. A looping voice repeats until stopped.
extern fn play_raw(sound: Sound, volume: f32, pan: f32,
                   pitch: f32, looping: bool) -> Voice = "gs_audio_play";
fn play(sound: Sound, volume: f32 = 1.0, pan: f32 = 0.0,
        pitch: f32 = 1.0, looping: bool = false) -> Voice {
    play_raw(sound, volume, pan, pitch, looping)
}

// Completed/stopped/stale/zero voices are not playing; stop is a no-op.
// A paused voice is not playing either, but it keeps its slot until stop,
// release or close. Device buffers can still contain a little already mixed
// sound after stop or pause.
extern fn playing(voice: Voice) -> bool = "gs_audio_playing";
fn is_playing(voice: Voice) -> bool { playing(voice) }
extern fn pause(voice: Voice) = "gs_audio_pause";
extern fn resume(voice: Voice) = "gs_audio_resume";
extern fn stop(voice: Voice) = "gs_audio_stop";
extern fn stop_all() = "gs_audio_stop_all";

// Update without restarting. A completed voice returns false with an error.
// A paused voice can still be changed. The single-field setters use the same
// ranges as set_voice.
extern fn set_voice(voice: Voice, volume: f32,
                    pan: f32, pitch: f32) -> bool = "gs_audio_set_voice";
extern fn set_volume(voice: Voice, volume: f32) -> bool = "gs_audio_set_volume";
extern fn set_pan(voice: Voice, pan: f32) -> bool = "gs_audio_set_pan";
extern fn set_pitch(voice: Voice, pitch: f32) -> bool = "gs_audio_set_pitch";
extern fn set_looping(voice: Voice, looping: bool) -> bool = "gs_audio_set_looping";

// Offline only: fill an even-length slice with stereo f32 output, advancing
// by len(out)/2 frames. Empty is valid. Samples are clipped to [-1, 1].
// Device playback uses this same linear-interpolation mixer automatically.
extern fn render(out: f32[:]) -> bool = "gs_audio_render";

// Where the listener is in a playing voice's sound, in seconds: the mixer's
// place less what is mixed but still buffered on its way to the speakers,
// smoothed between the device's callbacks. -1 when the voice is not
// playing. A paused voice reports its frozen playhead instead, and -1 only
// when the voice has no slot. seek moves a live voice, paused or not, to
// that many seconds into its sound.
extern fn voice_position(voice: Voice) -> f64 = "gs_audio_voice_position";
fn get_position(voice: Voice) -> f64 { voice_position(voice) }
extern fn seek(voice: Voice, seconds: f64) -> bool = "gs_audio_seek";

// Length of the sound in seconds, independent of any voice's pitch.
// Zero when the sound is null, released, or was never created.
extern fn get_duration(sound: Sound) -> f64 = "gs_audio_duration";
