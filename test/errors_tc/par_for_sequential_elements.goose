// error: a par for walks fixed-size elements only
fn main() {
    let names: u8[][] = ["ab", "c"];
    par for &s in names { print(s.len); }
}
