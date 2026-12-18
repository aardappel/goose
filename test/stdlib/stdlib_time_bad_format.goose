// A format string may only use %Y %m %d %H %M %S and %%.
import time;
fn main() {
    print(time::format_time(0.0, "%Y-%Q"));
}
