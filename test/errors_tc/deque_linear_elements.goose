// error: field slots of struct deque is an array of linear-holding elements
import deque;
struct Buf { n: i64 }
struct Conn { id: i64, input: linear Buf? }
fn main() {
    var q = deque<Conn> {};
    q.push_back(Conn { id: 1, input: null });
}
