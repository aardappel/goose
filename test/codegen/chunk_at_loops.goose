// par-test
// A partition belongs to one execution of a marked loop. The runs may
// be empty, may leave a prefix untouched and may end at the array's end.
// Only an iteration that takes its run needs a valid index.
fn fill_runs(out: i32[:], bounds: const i64[:], n: i64) {
    par for k in n {
        if k < bounds.len - 1 {
            if out.chunk_at(bounds, k).len == 0 { continue; }
            let run = out.chunk_at(bounds, k);
            for &v in run { v = (k + 1) as! i32; }
        }
    }
}

fn run_size(data: const i32[:], bounds: const i64[:], lo: i64, hi: i64) -> i64 {
    var total = 0;
    simd for k in lo..hi {
        total += data.chunk_at(bounds, k).len;
    }
    return total;
}

// The vector body and the scalar tail each enter the inner loop.
fn nested_size(out: distinct i64[:], data: const i32[:], bounds: const i64[:]) {
    simd for i in out.len {
        var n = 0;
        simd for k in bounds.len - 1 {
            n += data.chunk_at(bounds, k).len * (i + 1);
        }
        out[i] = n;
    }
}

// The partition cannot be read until the guard has narrowed p.
struct Partition { bounds: i64[3] }
fn optional_size(data: const i32[:], p: const Partition?) -> i64 {
    var total = 0;
    par for k in 2 {
        if p != null { total += data.chunk_at(p.bounds, k).len; }
    }
    return total;
}

fn main() {
    var data: i32[8] = [0; 8];
    var bounds: i64[>..] = [1, 3, 3, 5];
    bounds.push(data.len);
    fill_runs(data, bounds, 6);
    print(data);
    print(run_size(data, bounds, 1, 4));
    var weighted: i64[19] = [0; 19];
    nested_size(weighted, data, bounds);
    for x, i in weighted { assert(x == 7 * (i + 1)); }

    // A new partition of the same array between two executions.
    bounds[1] = 1;
    fill_runs(data, bounds, 4);
    print(data);
    par simd for k in 2..4 {
        let run = data.chunk_at(bounds, k);
        for &x in run { x += 10; }
    }
    print(data);

    // An empty loop skips the check even for an invalid partition.
    let bad: i64[3] = [0, 3, 2];
    fill_runs(data, bad, 0);
    assert(run_size(data, bad, 3, 2) == 0);
    // With fewer than two bounds there is no run to take, and the
    // guard in fill_runs skips the call.
    let empty: i64[>..] = [];
    let single: i64[1] = [-1];
    fill_runs(data, empty, 2);
    fill_runs(data, single, 2);
    let absent: Partition? = null;
    assert(optional_size(data, absent) == 0);
    var parts = Partition { [0, 2, 5] };
    let present: Partition? = parts;
    assert(optional_size(data, present) == 5);

    // A plain loop can change the bounds before taking each run.
    var changing: i64[3] = [0, 8, 4];
    for k in 2 {
        changing[k + 1] = k + 2;
        print(data.chunk_at(changing, k));
    }
}
