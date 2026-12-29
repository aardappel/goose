// error: a is chunked as chunk(2) and as chunk(4) in this par for
// Runs of two partitions of one array overlap: a.chunk(0, 2) holds
// a.chunk(1, 4), which iteration 1 writes (§11.3). One partition per
// array in a loop.
fn main() {
    var a: i64[>..] = [0, 0, 0, 0];
    par for k in 2 {
        let wide = a.chunk(k, 2);
        let narrow = a.chunk(k, 4);
        narrow[0] = wide[1] + 1;
    }
    print(a);
}
