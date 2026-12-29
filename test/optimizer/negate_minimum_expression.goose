// runtime-debug all-levels
let LIMIT = 9223372036854775808;
fn read(x: const u64&) -> u64 { x }

fn main() {
    print(read(LIMIT));
    print(-LIMIT);
    print(-(9223372036854775809 - 1));
    print(-(LIMIT + 0));
}
