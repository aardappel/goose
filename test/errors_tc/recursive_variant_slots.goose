// error: variant E.A contains itself by value: the slots of E.B[..3] are all there
enum E { A { xs: E.B[..3] }, B { a: E.A } }
fn main() {
    var es: E..[>..] = [];
    print(es.len);
}
