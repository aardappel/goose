// error: note writes hits, which the enclosing function owns
fn main() {
    var hits = 0;
    fn note() { hits++; }
    par for i in 4 { note(); }
    print(hits);
}
