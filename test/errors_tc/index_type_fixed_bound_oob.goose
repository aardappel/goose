// error: constant 4 is out of range for u32 upto POINTS (POINTS has length 3, §3.11)
// A bound type allows up to the array's length, not past it.
const POINTS: i32[3] = [10, 20, 30];
type PointBound = u32 upto POINTS;

fn main() {
    let b = 4 as PointBound;
    print(b);
}
