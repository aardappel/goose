// error: cannot assign through this path
struct Tag { x: i64 }
struct Pair { a: Tag, b: const Tag }

fn format(out: u8[>..]&, v: Tag&) {
    v.x = 99;
    out.append("tag");
}

fn main() {
    var p = Pair { a: Tag { x: 1 }, b: Tag { x: 2 } };
    print(p);
}
