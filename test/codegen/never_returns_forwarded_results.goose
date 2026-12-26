// xfail: codegen unsupported resizable construction from i64
// A call that does not return fits the results it is returned as, whatever
// types it declares (§7.3).
fn stop() -> bool[2], i64 { abort("stopped"); }
fn f(ok: bool) -> bool[2], bool[>..] {
    if ok { return [true, false], [true]; }
    return stop();
}
fn main() {
    let a, b = f(true);
    print(a, b);
}
