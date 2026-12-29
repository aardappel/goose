// error: this path writes into out, which the enclosing function owns
// Only the element at the iteration's index is the iteration's own (§11.3).
fn main() {
    var out: i64[>..] = [1, 2, 3, 4];
    par for i in out.len - 1 { out[i + 1] = i; }
    print(out);
}
