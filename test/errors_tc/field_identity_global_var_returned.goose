// error: cannot call clear_read
// error: while s is still used
// As field_identity_global_var_read, with gv's value handed back by a
// function: it is still a global var's value, which field identity tells
// apart from nothing (§5.1, §9.2).
root struct A { text: u8[>..] }
root struct C { text: u8[>..] }
root struct B { next: B&?, text: u8[>..] }
var ga = A { [1] };
var gc = C { [3] };
var gv: u8[:] = ga.text[..];
fn step(b: B&) -> B& { let n = b.next; if n { return n; } return b; }
fn get() -> u8[:] { return gv; }
fn clear_read(arr: u8[>..]&, s: const u8[:]) -> u8 { arr.clear(); return s[0]; }
fn main() {
    var b = B { null, [2] };
    print(clear_read(step(b).text, get()));
}
