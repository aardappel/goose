const MASK: u8 = 251;
const DIV_CHECK = MASK / ~4;
const MASK32: u32 = 0xff;
const BIT = 1;
const F: f32 = 0.1;

fn read_ref(x: const i64&) -> i64 { x }

fn check_readonly_recheck(u: u64) -> i64 {
    let k = 5;
    if k < u {}
    var buf: i64[2] = [10, 20];
    var s: i64[:] = buf[0..1];
    var iter = 0;
    while iter < 2 {
        s = buf[..];
        let _ = read_ref(k);
        iter += 1;
    }
    s[0] + k
}

fn loop_tail_arm(c: bool, xs: i64[>..]&) {
    var sum = 0;
    if c { xs.push(4) } else { for x in xs { sum += x; } }
    if !c { print(sum); }
}

fn main() {
    const if MASK == ~4 {
        print("mask_eq ", DIV_CHECK);
    } else {
        print("bad");
    }
    var arr: i64[MASK32 & BIT] = [77];
    print(arr[0]);
    const if F == 0.1 {
        print("f32_eq");
    } else {
        print("f32_bad");
    }
    print(check_readonly_recheck(10));
    var xs: i64[>..] = [1, 2, 3];
    loop_tail_arm(false, xs);
}
