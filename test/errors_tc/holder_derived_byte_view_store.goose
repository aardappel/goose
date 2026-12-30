// error: cannot clear ints while box is still used: a reference into it was stored there
// As holder_derived_view_store, with a byte view of other elements.
struct View { ints: i64[>..]&, others: i64[>..]& }
struct Box { s: const u8[:] }
fn keep(v: View&, box: Box&) { box.s = bytes_of(v.ints[..]); }
fn main() {
    var ints: i64[>..] = [1];
    var others: i64[>..] = [2];
    var v = View { ints, others };
    var box = Box { "" };
    keep(v, box);
    ints.clear();
    ints.push(99);
    print(box.s[0]);
}
