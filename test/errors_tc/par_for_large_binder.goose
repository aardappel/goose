// error: the body of this par for needs a data stack
fn main() {
    var rows: i64[513][4] = [[1; 513]; 4];
    var count = 0;
    par for row in rows { count++; }
    print(count);
}
