// error: < orders an enum whose variants have no payload, and variant Shape.Circle has one
// error: > compares two values of one enum, or two numbers, not Dir and Level
// error: <= compares two values of one enum, or two numbers, not Dir and i64
// error: >= compares two values of one enum, or two numbers, not Dir.. and Dir
// error: < compares two values of one enum, or two numbers, not i64 and Dir
// error: values<Shape>: variant Shape.Circle has a payload, so it has no one value to list
// error: values<Dir..>: write the enum without .., as Dir in fixed mode
// error: values<E> takes an enum, not i32
// error: values<E>() needs exactly one explicit type argument
// < orders the values of one enum without payloads, in one mode; values<E>()
// lists such an enum's variants in fixed mode.
enum Shape { Dot, Circle { r: f64 } }
enum Dir { North, South }
enum Level(ordinal: u8) { Debug(10), Info(20) }
fn a(s: Shape, t: Shape) -> bool { s < t }
fn b(d: Dir, l: Level) -> bool { d > l }
fn c(d: Dir) -> bool { d <= 3 }
fn d(v: Dir.., d: Dir) -> bool { v >= d }
fn e(n: i64, d: Dir) -> bool { n < d }
fn f() { print(values<Shape>().len) }
fn g() { print(values<Dir..>().len) }
fn h() { print(values<i32>().len) }
fn i() { print(values().len) }
fn main() {}
