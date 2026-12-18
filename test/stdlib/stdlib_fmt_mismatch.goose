// %s takes a byte string. An integer is the wrong kind of value.
import fmt;
fn main() {
    print(fmt::format("%s", 1));
}
