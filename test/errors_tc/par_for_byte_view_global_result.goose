// error: s may alias parameter o, which the iterations of this par for write
// What a call returns out of a global's field may be a `bytes_of` view that a
// function checked later stores there (§§11.3, 12).
struct A { s: const u8[:] }
var numbers: i64[>..] = [1, 2, 3, 4];
var held = A { "abcdabcdabcdabcdabcdabcdabcdabcd" };

fn gets(a: const A&) -> const u8[:] { return a.s; }
fn mix(s: const u8[:], o: i64[:]) {
    par for i in o.len { o[i] = s[(o.len - 1 - i) * 8]; }
}
fn step() { mix(gets(held), numbers[..]); }
fn store() { held.s = bytes_of(numbers); }

fn main() {
    step();
    store();
    step();
    print(numbers);
}
