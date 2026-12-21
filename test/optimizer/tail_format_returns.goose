// runtime-debug all-levels
struct Token { value: i64 }

fn format(out: u8[>..]&, t: Token) {
    if t.value == 1 { return 100 from walk; }
    out.format(t.value);
}

recursive fn walk(n: i64) -> i64 {
    let token = Token { n };
    if n == 0 { return 0; }
    print(token);
    return 1 + walk(n - 1);
}

fn main() {
    print(walk(3));
}
