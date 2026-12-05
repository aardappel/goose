// error: cannot assign b while holder is still used: a reference into it was stored there
// Whole assignment of a value holding a resizable tail forbids reading the old
// tail through a reference field of another struct: the holder's reference
// into b is still used by the new value (§4.4, §5.1).
struct Box { tail: i64[>..] }
struct Holder { r: Box& }

fn main() {
    var b = Box { tail: [999, 888] };
    let holder = Holder { r: b };
    b = Box { tail: [10, holder.r.tail[0]] };
}
