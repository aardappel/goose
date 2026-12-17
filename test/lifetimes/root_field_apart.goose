// Growths, whole assignments and shrinks of one root struct's field beside
// views or references of another field: never one array (§4.2, §4.4, §5.1,
// §9.2). Each function is a case of its own, which main runs in order.
root struct Source { text: u8[>..] }
root struct Destination { text: u8[>..] }
struct View { src: Source&, dst: Destination& }

// append_grows: mk grows the Source's text through a plain array reference
// while its result is appended to the Destination's text, which is never the
// array mk grows (§4.2; field identity, §9.2).
fn append_grows_mk(t: u8[>..]&) -> u8[>..] {
    t.push(7);
    return [3, 4];
}

fn append_grows_f(v: View&) {
    v.dst.text.append(append_grows_mk(v.src.text));
}

fn append_grows() {
    var source = Source { text: [1] };
    var dest = Destination { text: [2] };
    var v = View { src: source, dst: dest };
    append_grows_f(v);
    print(dest.text.len, " ", dest.text[2], " ", source.text[1]);
}

// assign_from: The right-hand side of a whole assignment of the Destination's
// text reads the Source's text through a plain array reference, which is never
// the array being assigned (§4.4; field identity, §9.2).
fn assign_from_dup(t: const u8[>..]&) -> u8[>..] {
    return copy(t);
}

fn assign_from_rebuild(v: View&) {
    v.dst.text = assign_from_dup(v.src.text);
}

fn assign_from() {
    var source = Source { text: [1, 5] };
    var dest = Destination { text: [2] };
    var v = View { src: source, dst: dest };
    assign_from_rebuild(v);
    print(dest.text.len, " ", dest.text[1], " ", source.text.len);
}

// own_array_sibling: clear shrinks w.both.own, an array of w's both field,
// while s views w.rows: another field. Both also holds a reference, but the
// shrink is of its own array, not of what the reference leads to (§5.1, §9.2).
struct Both { target: u8[>..]&, own: u8[>..] }
root struct W { next: W&?, both: Both, rows: u8[>..] }
fn own_array_sibling_step(w: W&) -> W& { let n = w.next; if n { return n; } return w; }
fn own_array_sibling() {
    var spare: u8[>..] = [9];
    var w = W { null, Both { spare, [2] }, [3] };
    let s = own_array_sibling_step(w).rows[..];
    w.both.own.clear();
    print(s[0]);
}

fn main() {
    append_grows();
    assign_from();
    own_array_sibling();
}
