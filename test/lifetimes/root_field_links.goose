// A link to another owner does not lead to dst.text, even around a
// cycle. A link to dst matters only where the right-hand side reads it.
root struct S { next: S&?, text: u8[>..], spare: u8[>..] }
struct Out { src: S&, tail: u8[>..] }
var dst = S { null, [9, 8], [] };
var other = S { null, [3, 4], [] };
var head = S { other, [5], [] };
var linked = S { dst, [6], [] };

fn linked_text(s: S&) -> u8[>..]& {
    let n = s.next;
    if n { return n.text; }
    return s.text;
}

fn swapped(s: S&) -> u8[>..] {
    let a .= linked_text(s);
    return [a[1], a[0]];
}

fn from_field() -> u8[>..] { return [linked.text[0]]; }

fn main() {
    other.next .= head;
    dst.text = swapped(head);
    print(dst.text[0], " ", dst.text[1]);
    let slot .= linked_text(linked);
    dst.spare = [slot[1], slot[0]];
    dst.text = from_field();
    print(dst.spare[0], " ", dst.spare[1], " ", dst.text[0]);

    // No root struct owns the local's tail. A later store into a
    // local cannot put the link there in time for the assignment.
    var out = Out { head, [] };
    out.tail = swapped(out.src);
    var a = S { null, [], [] };
    var b = S { null, [1, 2], [] };
    a.text = swapped(b);
    b.next .= a;
    print(out.tail[0], " ", a.text[0], " ", linked_text(b)[1]);
}
