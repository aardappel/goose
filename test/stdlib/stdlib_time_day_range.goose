// Civil year may fit i64 even when its day number does not.
import time;
fn main() {
    print(time::days_from_civil(9223372036854775807, 1, 1));
}
