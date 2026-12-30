// par-test
// The partition is checked before any iteration runs, even when the
// guard would skip every call.
struct Partition { bounds: i64[4] }
fn main() {
    var data: i32[4] = [0; 4];
    let parts = Partition { [0, 3, 1, 4] };
    var enabled: bool[3] = [false; 3];
    print("before loop");
    par for use_run, k in enabled {
        if use_run {
            let run = data.chunk_at(parts.bounds, k);
            for &x in run { x++; }
        }
    }
    print("not reached");
}
