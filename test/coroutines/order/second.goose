const WIDTH = 70;
const OFFSET = -2 * 3;
const SCALE = 1.5;
const LABEL = "wide";

coro fn gauge(n: i64) -> i64 yield i64 {
    let scaled = SCALE * 2.0;
    yield WIDTH + n;
    print(LABEL);
    WIDTH + OFFSET + (scaled as i64)
}
