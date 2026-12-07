// error: from_name<Shape>: variant Shape.Circle has a payload, which a name alone cannot rebuild
// error: from_ordinal<Dir>: enum Dir declares no ordinals: enum Dir(ordinal: u32)
// error: from_name<Dir..>: write the enum without .., as Dir in fixed mode
// error: from_name<E> takes an enum, not i32
// error: from_ordinal<E>(n) needs exactly one explicit type argument
// error: name_of takes an enum value, a variant or a reference to either, not i64
// from_name and from_ordinal rebuild a payload-less variant of a fixed-mode
// enum, from_ordinal's with ordinals; name_of reads an enum's variant.
enum Shape { Dot, Circle { r: f64 } }
enum Dir { North, South }
fn a() { let s, ok = from_name<Shape>("Dot"); }
fn b() { let d, ok = from_ordinal<Dir>(1); }
fn c() { let d, ok = from_name<Dir..>("North"); }
fn d() { let x, ok = from_name<i32>("x"); }
fn e() { let x, ok = from_ordinal(1); }
fn f() { print(name_of(5)); }
fn main() {}
