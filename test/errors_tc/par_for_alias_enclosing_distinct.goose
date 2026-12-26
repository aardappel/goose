// error: a may alias parameter out, which the iterations of this par for write
// distinct is checked between the arguments of one call (§7.1) and says
// nothing of a variable the block names: as par_for_alias_enclosing_block.
fn pmap<F>(out: distinct i64[:]) {
    par for i in out.len { out[i] = F(i); }
}

fn main() {
    var a: i64[>..] = [1, 2, 3, 4];
    pmap(a) { a[(it + 1) % 4] + 1 }
    print(a);
}
