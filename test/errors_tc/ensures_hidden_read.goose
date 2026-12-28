// error: fn global_read ensures `r == 0`, which is not proven at this return
// error: fn alias_read ensures `r == 0`, which is not proven at this return
// error: fn local_read ensures `r == 0`, which is not proven at this return
// A write through x can change the value read by a helper (§7.18).
var g = 0;
fn get() -> i64 { g }
fn global_read(x: i64&) -> r: i64 ensures r == 0 {
    if get() == 0 { x = 9; return get(); }
    0
}
let bound = 0;
fn get_bound() -> i64 { bound }
fn alias_read(x: i64&) -> r: i64 ensures r == 0 {
    if get_bound() == 0 { x = 9; return get_bound(); }
    0
}
fn main() {
    var v = 0;
    fn read_v() -> i64 { v }
    fn local_read(x: i64&) -> r: i64 ensures r == 0 {
        if read_v() == 0 { x = 9; return read_v(); }
        0
    }
    let alias: i64& = bound;
    print(global_read(g), alias_read(alias), local_read(v));
}
