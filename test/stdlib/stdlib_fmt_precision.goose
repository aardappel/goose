// A precision applies only to %f, and only in 0..64.
import fmt;
fn main() {
    print(fmt::format("%.2d", 1));
}
