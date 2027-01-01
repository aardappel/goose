// Play a WAV, MP3, OGG Vorbis or FLAC file through the audio mixer.
//
//   goose run samples/36_play_file.goose path/to/sound.ogg
import audio;
import os;

fn main() {
    let argv = args();
    if argv.len < 2 {
        print("usage: play_file <sound.wav|mp3|ogg|flac>");
        return;
    }
    if !audio::open() {
        print(audio::error());
        return;
    }
    let sound = audio::load(argv[1]);
    if sound.id == 0 {
        print(audio::error());
        audio::close();
        return;
    }
    print("duration ", audio::get_duration(sound), " s");
    let voice = audio::play(sound);
    if voice.id == 0 {
        print(audio::error());
        audio::close();
        return;
    }
    while audio::is_playing(voice) { sleep_ms(20); }
    sleep_ms(100); // Let the device finish the already mixed tail.
    audio::close();
}
