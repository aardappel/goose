// A generated float WAV loaded through audio::load, plus pause and the
// single-field voice setters. MP3, OGG Vorbis and FLAC take the same decoder.
import audio;
import binary;
import os;

fn put_text(out: u8[>..]&, text: const u8[:]) {
    for b in text { out.push(b); }
}

fn write_f32_wav(path: const u8[:], samples: const f32[:], rate: i64, channels: i64) -> bool {
    let data_bytes = samples.len * 4;
    var wav: u8[>..] = [];
    put_text(wav, "RIFF");
    binary::write_u32le(wav, (36 + data_bytes) as u32);
    put_text(wav, "WAVE");
    put_text(wav, "fmt ");
    binary::write_u32le(wav, 16);
    binary::write_u16le(wav, 3);
    binary::write_u16le(wav, channels as u16);
    binary::write_u32le(wav, rate as u32);
    binary::write_u32le(wav, (rate * channels * 4) as u32);
    binary::write_u16le(wav, (channels * 4) as u16);
    binary::write_u16le(wav, 32);
    put_text(wav, "data");
    binary::write_u32le(wav, data_bytes as u32);
    for s in samples { binary::write_f32le(wav, s); }
    return write_file(path, wav);
}

fn silence(samples: const f32[:]) -> bool {
    for s in samples { if s != 0.0 { return false; } }
    return true;
}

fn main() {
    let tone_path = "test/audio/_load_tone.wav";
    let hot_path = "test/audio/_load_hot.wav";
    let garbage_path = "test/audio/_load_garbage.bin";
    assert(write_f32_wav(tone_path, [0.0, 0.5, 1.0, -1.0], 48000, 1));
    assert(write_f32_wav(hot_path, [1.5, -1.5], 48000, 1));
    assert(write_file(garbage_path, "not an audio file"));

    assert(audio::load(tone_path).id == 0);
    assert(audio::open_offline());
    let sound = audio::load(tone_path);
    assert(sound.id != 0);
    let duration = audio::get_duration(sound);
    assert(duration > 0.00008 && duration < 0.00009);
    let once = audio::play(sound);
    var out: f32[8] = [0.0, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0];
    assert(audio::render(out));
    assert(out == [0.0, 0.0, 0.5, 0.5, 1.0, 1.0, -1.0, -1.0]);
    assert(!audio::is_playing(once));
    print("loaded wav, duration, playback");

    let voice = audio::play(sound, 1.0, 0.0, 1.0, true);
    var block: f32[4] = [0.0, 0.0, 0.0, 0.0];
    assert(audio::render(block));
    let pos = audio::get_position(voice);
    assert(pos > 0.0);
    audio::pause(voice);
    assert(!audio::playing(voice));
    assert(!audio::is_playing(voice));
    assert(audio::render(block));
    assert(silence(block));
    assert(audio::get_position(voice) == pos);
    assert(audio::seek(voice, 0.0));
    assert(audio::get_position(voice) == 0.0);
    audio::resume(voice);
    assert(audio::is_playing(voice));
    assert(audio::set_volume(voice, 0.25));
    assert(!audio::set_volume(voice, -0.1));
    assert(audio::set_pan(voice, -1.0));
    assert(!audio::set_pan(voice, 1.5));
    assert(audio::set_pitch(voice, 2.0));
    assert(!audio::set_pitch(voice, 9.0));
    assert(audio::set_looping(voice, false));
    audio::stop(voice);
    assert(!audio::set_looping(voice, true));
    print("pause, resume, seek, setters");

    let hot = audio::load(hot_path);
    assert(hot.id != 0);
    assert(audio::play(hot).id != 0);
    var clipped: f32[4] = [0.0, 0.0, 0.0, 0.0];
    assert(audio::render(clipped));
    assert(clipped == [1.0, 1.0, -1.0, -1.0]);
    assert(audio::load(garbage_path).id == 0);
    assert(audio::error().len > 0);
    assert(audio::load("test/audio/_load_missing.wav").id == 0);
    assert(audio::load("").id == 0);
    assert(audio::get_duration(audio::Sound { 0 }) == 0.0);
    audio::close();
    assert(audio::load(tone_path).id == 0);
    assert(delete_file(tone_path));
    assert(delete_file(hot_path));
    assert(delete_file(garbage_path));
    print("bad files rejected");
}
