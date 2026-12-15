// The four-digit timestamp formatter cannot represent a negative year.
import time;
fn main() {
    var text: u8[>..] = [];
    time::format_time(text, -62167219201);
    print(text);
}
