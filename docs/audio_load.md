# Audio files

`audio::load` decodes a whole sound file into the same owned PCM a program
can build with `create_sound`. Playback, mixing and the device stay as they
are: SDL3 plays stereo f32, and the mixer resamples from the file's own rate.
The new calls below sit on that mixer. The rest of the module, including
`open`, `play`, `create_sound` and `render`, is in the
[standard library](stdlib.md#audio).

Every call still belongs on the main thread. A failed call returns `false` or
a zero handle and sets `error()`. A later success does not clear that message.

## Libraries

Decoding is a separate library from playback. The device, the mixer and the
callback remain SDL3. miniaudio never opens a device in this build.

| Library | Version | Role | License |
|---|---|---|---|
| [miniaudio](https://github.com/mackron/miniaudio) | 0.11.22 (2025-02-24) | Decodes WAV, MP3 and FLAC to f32, and hosts the Vorbis decoder | Public domain, or MIT-0 |
| [stb_vorbis](https://github.com/nothings/stb) | 1.22 | OGG Vorbis. miniaudio compiles Vorbis only when this file is included | MIT, or the Unlicense |
| SDL3 | the copy already used by gfx | Reads the file and plays the mixed PCM. It does not decode these formats | zlib |

Both decoder sources are vendored under
`packages/gfx/third_party/miniaudio/`. `stb_vorbis.c` is the copy shipped with
miniaudio 0.11.22, not a newer stb snapshot. The decode translation unit is
`packages/gfx/src/audio/audio_decode.c`. Its build turns off miniaudio's
device, threading, encoding, generators, engine, resource manager, node graph
and runtime linking, so the two libraries cannot drift apart in layout.
Opus is not included. The format is taken from the bytes, not from the file
extension.

## Commands

`Sound` and `Voice` are the existing `{ id: u64 }` handles. Zero means no
resource. Ranges match `play` and `set_voice`: volume `0..1`, pan `-1..1`
(left to right), pitch `0.125..8`.

| Function | Behavior |
|---|---|
| `load(path: const u8[:]) -> Sound` | Decode the file into owned PCM. `Sound { id: 0 }` on failure. |
| `is_playing(voice) -> bool` | Same as `playing`. False while paused, and for a completed, stopped or zero voice. |
| `pause(voice)` | Leave the voice in its slot and out of the mix. The playhead stays put. A stale voice is ignored. |
| `resume(voice)` | Put a paused voice back into the mix. A stale voice is ignored. |
| `set_volume(voice, volume) -> bool` | Change volume. A paused voice can still be changed. |
| `set_pan(voice, pan) -> bool` | Change stereo balance. |
| `set_pitch(voice, pitch) -> bool` | Change speed. Pitch changes how fast the sound plays, not `get_duration`. |
| `set_looping(voice, looping) -> bool` | Turn looping on or off without restarting. |
| `get_position(voice) -> f64` | Same as `voice_position`: seconds into the sound, or `-1` when the voice has no slot. |
| `get_duration(sound) -> f64` | `frames / rate` of the sound. `0` when the sound is null, released, or was never created. |

`pause` and `resume` return nothing. `stop` is unchanged and is still a no-op
on a stale voice. The device can still hold a little already mixed audio after
`pause` or `stop`.

A paused voice is not mixing, so `get_position` reports the frozen playhead
and does not subtract the device buffer. `seek` and the setters work on a
paused voice. `seek` past the end wraps a looping voice and holds any other
voice on its last frame.

`get_duration` does not depend on a voice. A live sound is always longer than
zero, so `0` means the handle is not live.

## What `load` accepts

The whole file is decoded on the calling thread into interleaved f32. Mono
stays mono. More than two channels are mixed down to stereo. Samples outside
`[-1, 1]` are clamped, because decoders routinely overshoot by a fraction and
`create_sound` would reject them. Non-finite samples are rejected. The file's
rate is kept when it is in `8000..192000` Hz, and the mixer resamples it to
the output rate.

WAV, MP3, OGG Vorbis and FLAC are accepted. An empty path, a missing file, a
file that is none of those formats, an empty decode, a rate outside that
range, or a decode that would exceed 1 GiB of f32 (about 45 minutes of stereo
at 48000 Hz) returns a zero sound and sets `error()`. Nothing is streamed: the
PCM stays resident until `release_sound` or `close`.

```goose
import audio;
import os;

fn main() {
    let argv = args();
    if argv.len < 2 { return; }
    if !audio::open() { print(audio::error()); return; }
    let sound = audio::load(argv[1]);
    if sound.id == 0 { print(audio::error()); audio::close(); return; }
    let voice = audio::play(sound);
    while audio::is_playing(voice) { sleep_ms(20); }
    sleep_ms(100); // Let the device finish the already mixed tail.
    audio::close();
}
```

`samples/36_play_file.goose` is that program with a usage line and a printed
duration. `test/audio/audio_load.goose` covers a generated WAV, pause, the
setters, clamping, and rejected files.
