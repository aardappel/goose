// error: grow-shrink array elements must be fixed-size
import deque;
fn main() {
    var q = deque<u8[]> {};
    q.push_front("work");
}
