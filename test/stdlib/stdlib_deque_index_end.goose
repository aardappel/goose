// runtime-debug: reject a logical index even when backing slots exist.
import deque;
fn main() {
    var q = deque<i64> {};
    q.push_back(1);
    q.push_back(2);
    q.pop_front();
    q.at(q.count);
}
