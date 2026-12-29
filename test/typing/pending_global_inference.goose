var xs = [];
reusable[] var runs = [];

fn add(n: i64) {
    xs.push(n);
    runs.push(n + 1);
}

fn main() {
    add(4);
    print(xs[0], " ", runs[0]);
}
