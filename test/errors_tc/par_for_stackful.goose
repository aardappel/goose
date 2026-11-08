// error: tmp is a variable-size local: the body of a par for keeps fixed-size locals only
fn main() {
    var out: i64[>..] = [0, 0, 0, 0];
    par for &o, i in out {
        var tmp: i64[>..] = [];
        tmp.push(i);
        o = tmp.len;
    }
    print(out);
}
