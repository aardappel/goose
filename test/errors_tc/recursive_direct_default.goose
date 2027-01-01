// error: whose field l has no declared default and E.. is the type itself, whose default would never end; Nil has a default, which would be used if it were declared first
enum E { Two { l: E.., r: E.. }, Nil }
struct H { e: E.., v: i32 }
fn main() { print(H { v: 1, .. }); }
