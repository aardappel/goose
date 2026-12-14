// error: constant 3 is out of range for u32 in POINTS (POINTS has length 3, §3.11)
// A compile-time constant past the end of a fixed-size array is rejected at compile time.
const POINTS: i32[3] = [10, 20, 30];
type PointId = u32 in POINTS;

const BAD: PointId = 3 as PointId;

fn main() {
    print(BAD);
}
