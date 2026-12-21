// runtime-debug all-levels
struct Token { value: i64 }

fn format(out: u8[>..]&, t: Token) {
    if t.value == 0 { return 100 from walk; }
    out.format(t.value);
}

recursive fn walk(n: i64) -> i64 {
    if n == 0 { return str(Token { n }).len; }
    return walk(n - 1) * 2 + n;
}

fn main() {
    print(walk(3));
}
