// runtime-debug: resolving an ID outside this interner aborts at the caller.
import dictionary;
fn main() {
    var p = string_interner {};
    p.intern("x");
    print(p.resolve(p.count()));
}
