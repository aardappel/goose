fn a(x: i64) -> i64 {
    return x + 10;
}

struct Pair {
    first: i64,
    second: i64,
}

fn roundtrip_and_format(early: bool) -> i64 {
    if early {
        let p = Pair {
            first: (return 50),
            second: 99,
        };
        return p.second;
    }
    var sum = 0;
    loop {
        let xs = [
            1,
            if sum == 0 {
                sum = 7;
                break
            } else {
                2
            }
        ];
        sum += xs[0];
    }
    if sum == 999 {
        let ys = [
            10,
            return 88
        ];
        sum += ys[0];
    }
    return sum + 0x1 .a();
}

fn main() {
    var z = 0.0;
    let pos_inf = 1.0 / z;
    let neg_inf = -1.0 / z;
    let nan_val = 0.0 / z;
    print(pos_inf as! i64, " ", neg_inf as! i64, " ", nan_val as! i64);
    print(pos_inf as! u64, " ", neg_inf as! u32);
    print(roundtrip_and_format(true), " ", roundtrip_and_format(false));
}
