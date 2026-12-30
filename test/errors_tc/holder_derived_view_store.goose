// error: cannot clear source while box is still used: a reference into it was stored there
// keep takes a view through one of the array references v holds, which v's
// type has no slot for, and stores it in box (§5.1).
struct View { src: u8[>..]&, dst: u8[>..]& }
struct Box { s: const u8[:] }
fn keep(v: View&, box: Box&) { box.s = v.src[..]; }
fn main() {
    var source: u8[>..] = [1];
    var dest: u8[>..] = [2];
    var v = View { src: source, dst: dest };
    var box = Box { "" };
    keep(v, box);
    source.clear();
    source.push(99);
    print(box.s[0]);
}
