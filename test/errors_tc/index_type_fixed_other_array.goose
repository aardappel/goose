// error: cannot pass u32 in POINTS as u32 in OTHER
// Two fixed-size arrays of the same length still have distinct index types (§3.11).
const POINTS: i32[3] = [1, 2, 3];
const OTHER: i32[3] = [4, 5, 6];

fn take_other(i: u32 in OTHER) -> i32 { OTHER[i] }

fn main() {
    let p = 1 as (u32 in POINTS);
    print(take_other(p));
}
