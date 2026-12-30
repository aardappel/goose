// runtime-debug all-levels
let MASK = ~3;
fn peek(x: const i64&) -> i64 { x }

fn main() {
    print(peek(MASK));
    let small: u8 = 5;
    if MASK >= small {
        print(MASK >> 1, " ", MASK / 2, " ", MASK % 5);
    }
}
