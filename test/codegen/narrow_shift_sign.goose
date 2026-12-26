// The sign of a narrow value shifted left: bit 2 of an i8 shifted left by 5
// is the sign of the result, not bit 7. MSVC 19.51 at /O1 and /O2 tests bit
// 7 instead: C compiler bug [msvc-shift-sign] (test/cc_bugs/README.md), which
// /d2ssa-patterns-cmp- (src/toolchain.h) turns off.

fn bit2(k: i8) -> bool { return (k << 5) < 0; }

fn bit10(k: i16) -> bool { return (k << 5) >= 0; }

fn main() {
    var a = 0;
    var b = 0;
    var c = 0;
    for n in 300 {
        let k = (n * 5 - 9) as! i8;
        if bit2(k) { a++; }
        if (k << 5) < 0 { b++; }
        if bit10((n * 517 - 9) as! i16) { c++; }
    }
    // Loop-invariant in a loop of its own.
    var d = 0;
    for n in 40 {
        let k = (n * 3 + 1) as! i8;
        var c2 = 0;
        while c2 < 3 && (k << 5) < 0 { c2++; }
        d += c2;
    }
    print(a, " ", b, " ", c, " ", d);
}
