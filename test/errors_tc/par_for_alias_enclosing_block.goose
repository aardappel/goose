// error: a may alias parameter out, which the iterations of this par for write
// A parameter may be the storage of a variable of the caller that a block
// passed along names (§11.3): the block reads a[i + 1] while another
// iteration writes it through out.
fn pmap<F>(out: i64[:]) {
    par for i in out.len { out[i] = F(i); }
}

fn main() {
    var a: i64[>..] = [1, 2, 3, 4];
    pmap(a) { a[(it + 1) % 4] + 1 }
    print(a);
}
