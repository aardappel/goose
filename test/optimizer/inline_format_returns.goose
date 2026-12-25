// runtime-debug all-levels
struct Token { value: i64 }

fn format(out: u8[>..]&, t: Token) {
    if t.value == 1 { return 100 from render; }
    out.format(t.value);
}

fn render(n: i64) -> i64 {
    return str(Token { n }).len;
}

fn main() {
    print(render(1), " ", render(20));
}
