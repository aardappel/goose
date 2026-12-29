// error: the body of this par for needs a data stack
fn main() {
    var a: i64[4] = [0; 4];
    par for i in 4 {
        var tmp: i64[513] = [1; 513];
        a[i] = tmp[i];
    }
    print(a);
}
