// `extern pure fn` (§7.10): the declarer's word that a C function has no
// effect but its result. It binds and calls as any extern does, and a
// program may use the name `pure` for anything else.

// sqrt, because C fixes its result to the last bit: glibc's cbrt(27.0) is
// 3.0000000000000004.
extern pure fn square_root(x: f64) -> f64 = "sqrt";
extern "lib_never_loaded_zzz" {
    pure fn never_called(x: f64) -> f64;
}

fn main() {
    let pure = 9.0;
    print(square_root(pure));
    print(square_root(16.0) + square_root(64.0));
}
