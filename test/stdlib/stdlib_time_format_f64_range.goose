// An f64 past the i64 range cannot be a Unix second.
import time;
fn main() {
    print(time::format_time(1e20, "%Y"));
}
