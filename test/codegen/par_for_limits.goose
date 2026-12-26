// par-test runtime-debug
fn main() {
    let lo: u64 = 9223372036854775806;
    let hi: u64 = 9223372036854775810;
    var count = 0;
    par for i, j in lo..hi {
        assert((i - lo) as i64 == j);
        count++;
    }
    reduce var sum = 0.0;
    par simd for i in lo..hi { sum += i - lo; }
    print(count, " ", sum);

    // A partial group of lanes can end at the largest signed endpoint.
    let end = 9223372036854775807;
    simd for i in end - 3..end { sum += end - i; }
    print(sum);

    var prod: u16 = 65535;
    par for i in 1 { prod *= 65535; }
    print(prod);
}
