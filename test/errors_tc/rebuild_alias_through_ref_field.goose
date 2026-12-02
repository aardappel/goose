// error: holder.r
// Whole assignment of a value holding a resizable tail forbids reading the old
// tail through a reference field of another struct (§4.4).
struct Box { tail: i64[>..] }
struct Holder { r: Box& }

fn main() {
    var b = Box { tail: [999, 888] };
    let holder = Holder { r: b };
    b = Box { tail: [10, holder.r.tail[0]] };
}
