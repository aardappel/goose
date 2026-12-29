// error: u8 in? table has no value left for null
// 256 elements take every u8 (§3.11).
const table: u8[256] = [0; 256];
var at: u8 in? table = null;
fn main() { print(at); }
