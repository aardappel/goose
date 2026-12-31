// error: qpoll hands back bytes all zero where there is no message, which are no value of type E..
// All-zero bytes are the first variant, whose payload's size would be 0
// while it holds two values (§3.4, §11.2).
enum E { Two { l: E.., r: E.. }, Nil }
fn main() {
    let e, ok = qpoll<E..>();
    print(ok);
}
