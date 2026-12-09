// The continue abandons the new contents, so xs is empty on the next round, and a push lands at its start (§§4.4, 7.3).
fn main() {
    var xs: i64[>..] = [10, 20, 30];
    var round = 0;
    while round < 2 {
        round++;
        if round == 2 {
            print(xs.len, " ", xs);
            break;
        }
        xs = [1, 2, if round == 1 { continue; } else { 3 }];
    }
    xs.push(5);
    print(xs.len, " ", xs);
}
