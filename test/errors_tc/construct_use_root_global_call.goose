// error: cannot call swapped in the value assigned to dst.text: swapped uses box, which may lead to dst.text
// The link is stored by a function checked after the use. A call on the
// right-hand side reads it out of a global holder (§4.4).
root struct S { text: u8[>..] }
struct Box { src: S& }
var dst = S { [9, 8] };
var other = S { [1, 2] };
var box = Box { other };
fn swapped() -> u8[>..] { return [box.src.text[1], box.src.text[0]]; }
fn rebuild() { dst.text = swapped(); }
fn redirect() { box.src .= dst; }
fn main() {
    defer { print(dst.text[0], " ", dst.text[1]); }
    defer { rebuild(); }
    redirect();
}
