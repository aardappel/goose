// runtime-debug: underflow is rejected before indexing the ring.
import deque;
fn main() {
    var q = deque<i64> {};
    q.push_back(1);
    q.pop_front();
    q.pop_front();
}
