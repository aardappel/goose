// Hoisting out[j]'s bounds check saves the condition as a bool. One of the
// 256 non-null byte addresses always has its low eight bits clear.
fn choose(out: u8[:], j: i64, p: u8?) {
    if p { out[j] = 1; } else { out[j] = 0; }
}

fn main() {
    var bytes: u8[256] = [0; 256];
    var out: u8[1] = [0];
    var sum = 0;
    for i in 0..256 {
        choose(out[..], bytes[i], bytes[i]);
        sum += out[0];
    }
    choose(out[..], 0, null);
    print(sum, " ", out[0]);
}
