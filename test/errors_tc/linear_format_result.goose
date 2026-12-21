// error: rendering would drop the linear result
struct Tag { n: i64 }
trusted fn format(out: u8[>..]&, tag: Tag) -> linear i64 {
    out.append("tag");
    return tag.n;
}
fn main() { print(Tag { n: 1 }); }
