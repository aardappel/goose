// The blur of blur_rows.goose with its rows on threads (spec 11.3): each
// output row is one iteration of a `par for`, which owns the row as a
// chunk of the destination and reads the three source rows it needs in
// place; the pixel loop is a `simd for`, so the C compiler vectorizes it
// without proving the rows apart. The source and destination arrays are
// the two the caller owns, which the checker knows apart. Nothing is copied
// and a fork costs microseconds, so the passes run at the core count where
// the kernel computes and at the memory bandwidth where it streams. The
// checksum is blur.goose's: the schedule is not observable.

import rng;

let W = 2048;                            // BENCH_N
let PASSES = 16;

checkfree fn blur(src: u8[>..]&, dst: distinct u8[>..]&) {
    par for y in 1..W - 1 {
        let lo = (y - 1) * W;
        let a = src[lo..lo + W];
        let b = src[lo + W..lo + 2 * W];
        let c = src[lo + 2 * W..lo + 3 * W];
        let d = dst.chunk(y, W);         // row y: W rows of W, one per iteration
        assert(a.len == W && b.len == W && c.len == W && d.len == W);
        simd for x in 1..W - 1 {
            let s = a[x - 1] + a[x] as u16 * 2 + a[x + 1]
                  + b[x - 1] as u16 * 2 + b[x] as u16 * 4 + b[x + 1] as u16 * 2
                  + c[x - 1] + c[x] as u16 * 2 + c[x + 1];
            d[x] = (s >> 4) as! u8;
        }
    }
}

fn main() {
    var a: u8[>..] = [];
    var b: u8[>..] = [];
    var r: u64 = 12345;
    for i in W * W {
        r = xs_next(r);
        a.push(xs_mod(r, 256) as! u8);
        b.push(0);
    }
    for p in PASSES / 2 {
        blur(a, b);
        blur(b, a);
    }
    var total = 0;
    for v in a { total += v; }
    print(W);
    print(total);
}
