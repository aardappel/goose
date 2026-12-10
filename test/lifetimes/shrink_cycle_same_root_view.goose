// Every call of the cycle passes s a view of src.text, which the base case's
// shrink of dst.text does not free (§5.1, §7.8).
root struct Source { text: u8[1] }
root struct Destination { text: u8[>..] }

recursive fn measure(src: Source&, dst: Destination&, s: const u8[:], n: i64) -> i64 {
    if n > 0 {
        return measure(src, dst, src.text[..], n - 1);
    } else {
        dst.text.clear();
        return s.len;
    }
}

fn main() {
    var src = Source { text: [1] };
    var dst = Destination { text: [] };
    print(measure(src, dst, src.text[..], 1));
}
