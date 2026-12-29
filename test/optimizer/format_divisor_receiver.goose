// runtime-debug all-levels
struct Divisor { d: u32 }

fn format(out: u8[>..]&, d: u32&) {
    format(out, d as i64);
    d++;
}

fn divide(n: u32) {
    var h = Divisor { n };
    let value: u32 = 103;
    for i in 3 {
        print((value / h.d) as i64, " ", (value % h.d) as i64);
        h.d.print();
    }
}

fn main() { divide(2); }
