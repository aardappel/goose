// error: cannot assign through this path
// Mutating an interned spelling would also mutate an indexed dictionary key.
import dictionary;
fn main() {
    var p = string_interner {};
    let id = p.intern("abc");
    let s = p.resolve(id);
    s[0] = 'x';
}
