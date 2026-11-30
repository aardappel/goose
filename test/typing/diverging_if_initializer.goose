// xfail: typecheck initializer has no value
// Each branch calls a function declared to return i64, so the if has type i64 (§7.3).
fn stop() -> i64 { abort("stop"); }
fn pick(f: bool) -> i64 {
    let x = if f { stop() } else { stop() };
    x
}
fn main() {
    let none: i64[] = [];
    if none.len > 0 { print(pick(true)); }
    print("ok");
}
