// runtime-debug: recursive types through variable arrays compile
struct Member { key: u8[varint], val: Json.. }
enum Json {
    Null,
    Bool { v: bool },
    Num { v: f64 },
    Str { s: u8[varint] },
    Arr { children: Json..[] },
    Obj { members: Member[] },
}

fn main() {
    let j: Json.. = Json.Null;
    match j {
        Null => print(0),
        Bool b => print(b.v),
        Num n => print(n.v),
        Str s => print(s.s),
        Arr a => print(a.children.len),
        Obj o => print(o.members.len),
    }
}
