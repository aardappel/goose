// error: cannot assign through this path (const, or a read-only instantiation, §9.5)
// As par_for_readonly_slice.goose, through a reference: a `const` global's
// array is not written at a marked loop's index either.
struct Box { vals: i64[4] }
const K = Box { vals: [1, 2, 3, 4] };
fn fill(b: Box&) {
    par for i in 4 { b.vals[i] = 7; }
}
fn main() {
    fill(K);
    print(K.vals);
}
