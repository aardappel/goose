// A slice, a call's fixed-size result and a literal of plain integers are not
// built in the array they are appended to, so their expressions may shrink it
// (§§4.2, 5.1).
fn pair(n: i64) -> i64[2] { return [n, 8]; }
fn main() {
    let g: i64[>..] = [5, 6];
    var xs: i64[>..] = [1, 2, 3];
    xs.append({ xs.pop(); g[..] });
    print(xs);
    xs.append(pair(xs.pop()));
    print(xs);
    xs.append([xs.pop(), 9]);
    print(xs);
}
