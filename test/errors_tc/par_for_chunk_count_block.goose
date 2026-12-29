// error: the count of a chunk must be the same in every iteration of a par for
// As par_for_chunk_count_call, the count coming out of a block that reads
// a variable of the iteration's own.
fn call<F>() -> i64 { return F(); }

fn main() {
    var a: i64[>..] = [0, 0, 0, 0];
    par for i in 2 {
        let k = i + 1;
        let c = a.chunk(i, call() { k });
        for &x in c { x = x * 10 + i + 1; }
    }
    print(a);
}
