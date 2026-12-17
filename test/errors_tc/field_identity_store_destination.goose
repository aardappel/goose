// error: storing a reference rooted at text, which does not outlive the destination
// b refers to the box of a or of the S that a links to, but lying in an S's
// box decides no store's destination, so the slice of text stored there may
// land in outer.box, which text does not outlive (§9.2).
struct Box { sl: const u8[:] }
root struct S { next: S&?, box: Box }
root struct Other { box: Box }

fn step(s: S&) -> S& { let n = s.next; if n { return n; } return s; }

fn main() {
    var outer = Other { Box { "" } };
    {
        var text: u8[>..] = [1, 2];
        var a = S { null, Box { "" } };
        let b: Box& = step(a).box;
        b.sl = text[..];
        print(a.box.sl[0]);
    }
    print(outer.box.sl.len);
}
