// error: the body of this par for needs a data stack
fn main() {
    let rows: i64[513][4] = [[1; 513]; 4];
    var count = 0;
    par for i in 4 {
        for row in rows { count++; }
    }
    print(count);
}
