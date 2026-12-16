// The four-digit timestamp formatter cannot represent year 10000.
import time;
fn main() {
    var text: u8[>..] = [];
    time::format_time(text, 253402300800);
    print(text);
}
