// Both increments run in each iteration, including when the callback and
// the function declaring its counter are inlined into main.
inline fn run<F>() { F(); }

inline fn calculate(n: i64) {
    var w = 0;
    for i in n {
        if w >= 0 { print((i - w) >> 1); }
        run() { w++; };
        w++;
    }
}

fn main() { calculate(4); }
