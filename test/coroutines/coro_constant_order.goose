// runtime-debug: an untyped constant a coroutine names needs no declaration
// ahead of the frame's first use (coroutines.md 4.11): a frame is laid out
// where its type is first needed, which here is a global of the file imported
// before the one declaring the constants.
import order.first;
import order.second;

fn main() {
    let a, more = resume(meter);
    print(a);
    print(more);
    let b, m2 = resume(meter);
    print(m2);
    print(result(meter));
}
