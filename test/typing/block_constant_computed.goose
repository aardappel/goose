// An integer computed from constants through a shift, and a constant that a
// `match` or the breaks of a loop give, adapt from a block as `~4` does
// (§§6.1, 6.3, 7.6).
enum Pick { Low, High }
fn narrow<F>() -> u8 { F() }
fn single<F>() -> f32 { F() }
fn main() {
    let k = 9;
    let p = Pick.High;
    let n = 3;
    print(narrow() { 1 << (k - 2) }, " ", narrow() { if k > 3 { 1 << (k - 8) } else { 7 } });
    print(narrow() { match p { Low => 1, High => ~4 } });
    print(narrow() { loop { if k > 3 { break ~5; } break 6; } });
    print(single() { n * 0.5 });
}
