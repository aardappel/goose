// Index and bound types for fixed-size global arrays (§3.11): compile-time
// length bounds, static `const` index tables, checkfree indirect indexing,
// range loops over bound types, and from_bytes verification.
import std;

struct Point { x: f32, y: f32 }

const POINTS = [
    Point { 0.0, 0.0 },
    Point { 10.0, 20.0 },
    Point { 30.0, 40.0 },
];

type PointId = u32 in POINTS;
type PointBound = u32 upto POINTS;

const FIRST: PointId = 0 as PointId;
const INDICES: PointId[4] = [
    FIRST,
    2 as PointId,
    1 as PointId,
    2 as PointId,
];

const EMPTY: i32[0] = [];
var TABLE: i32[3] = [100, 200, 300];
type TableId = u16 in TABLE;

checkfree fn sum_x() -> f32 {
    var sum: f32 = 0.0;
    for id in INDICES {
        sum += POINTS[id].x;                              // bce:elide
    }
    return sum;
}

checkfree fn sum_range(lo: PointBound, hi: PointBound) -> f32 {
    var sum: f32 = 0.0;
    for id in lo..hi {
        sum += POINTS[id].y;                              // bce:elide
    }
    return sum;
}

checkfree fn parallel(extra: const f32[:]) -> f32 {
    assert(extra.len >= POINTS.len);
    var sum: f32 = 0.0;
    for id in INDICES {
        sum += extra[id];                                 // bce:elide
    }
    return sum;
}

fn convert(raw: u32[:]) -> f32 {
    var sum: f32 = 0.0;
    for x in raw {
        let id = x as PointId;                            // bce:keep
        sum += POINTS[id].x;                              // bce:elide
    }
    return sum;
}

fn main() {
    print(sum_x(), " ", sum_range(1 as PointBound, 3 as PointBound));   // bce:elide
    let extra: f32[5] = [1.0, 2.0, 3.0, 4.0, 5.0];
    print(parallel(extra));
    let raw: u32[2] = [1, 2];
    print(convert(raw));

    // A mutable fixed-size global array also supports index types.
    TABLE[1] = 250;
    let tid: TableId = 1 as TableId;                      // bce:elide
    print(TABLE[tid]);                                    // bce:elide

    // Empty fixed-size array: bound 0 is valid.
    let e0 = 0 as (u32 upto EMPTY);                       // bce:elide
    print(e0);

    // from_bytes verifies indices against the fixed-size array's length.
    var good: u32[>..] = [0, 2, 1];
    let back, ok = from_bytes<PointId[>..]>(to_bytes(good));
    print(ok, " ", back.len, " ", POINTS[back[1]].x);
    var bad_raw: u32[>..] = [0, 3];
    let bad, ok2 = from_bytes<PointId[>..]>(to_bytes(bad_raw));
    print(ok2, " ", bad.len);
}
