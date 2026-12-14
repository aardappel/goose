// error: constant -1 is out of range for u32 in POINTS (POINTS has length 3, §3.11)
const POINTS: i32[3] = [10, 20, 30];
type PointId = u32 in POINTS;

fn main() {
    let i = (-1) as PointId;
    print(i);
}
