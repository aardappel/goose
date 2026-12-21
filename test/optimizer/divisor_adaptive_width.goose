// runtime-debug all-levels
let MASK = ~3;
fn peek(x: const i64&) -> i64 { x }

fn main() {
    print(peek(MASK));
    let small: u8 = 255;
    let big: u32 = 65535;
    for i in 2 {
        print(small / MASK, " ", big / MASK, " ", big % MASK);
    }
    for i in 2 {
        print(big / MASK, " ", small / MASK, " ", small % MASK);
    }
}
