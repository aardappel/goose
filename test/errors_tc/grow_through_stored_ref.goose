// error: cannot call make, which grows w: the element pushed into step(dest).rows is still under construction
// make pushes into dest.rows through the reference w holds while an element of
// dest.rows is under construction (§1.3).
root struct Dest { next: Dest&?, rows: u8[][>..] }
struct Writer { target: u8[][>..]&, owner: Dest& }

fn step(d: Dest&) -> Dest& {
    let n = d.next;
    if n { return n; }
    return d;
}

fn make(w: Writer&) -> u8[] {
    w.target.push("inner");
    return "outer";
}

fn main() {
    var dest = Dest { null, [] };
    var w = Writer { dest.rows, dest };
    step(dest).rows.push(make(w));
}
