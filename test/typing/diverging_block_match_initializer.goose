// A block and a match none of whose branches return have the type their calls declare (§7.3).
fn stop() -> u8[] { abort("stop"); }
fn braces() -> u8[] {
    let x = { stop() };
    x
}
fn arms(n: i64) -> u8[] {
    let y = match n { 0 => stop(), _ => { stop() } };
    y
}
fn main() {
    let none: i64[] = [];
    if none.len > 0 { print(braces(), arms(none[0])); }
    print("ok");
}
