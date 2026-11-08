// `extern pure fn` (§7.10): the declarer's word that a C function has no
// effect but its result. It binds and calls as any extern does, and a
// program may use the name `pure` for anything else.

extern pure fn cube_root(x: f64) -> f64 = "cbrt";
extern "lib_never_loaded_zzz" {
    pure fn never_called(x: f64) -> f64;
}

fn main() {
    let pure = 27.0;
    print(cube_root(pure));
    print(cube_root(8.0) + cube_root(1000.0));
}
