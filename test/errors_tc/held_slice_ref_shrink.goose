// error: cannot clear read_box(d.box[1]) while sr
// sr refers to a slice of the text of the S that s1 links to, which is s2.text,
// and the clear through d.box[1] frees it while sr is still used (§5.2).
root struct S { next: S&?, text: u8[>..<] }
struct Box { arr: u8[>..<]& }
root struct D { box: Box[2] }

fn get_next(x: S&) -> S& {
    let n = x.next;
    if n { return n; }
    return x;
}

fn read_box(b: Box&) -> u8[>..<]& {
    return b.arr;
}

fn run(s2: S&, s3: S&) -> u8 {
    var d = D { [Box { s3.text }, Box { s2.text }] };
    let r = {
        var s1 = S { s2, [1] };
        let n = get_next(s1);
        let sl: const u8[:]          = n.text[..];
        let sr: const (const u8[:])& = sl;
        read_box(d.box[1]).clear();
        sr[0]
    };
    return r;
}

fn main() {
    var s2 = S { null, [42] };
    var s3 = S { null, [99] };
    print(run(s2, s3));
}
