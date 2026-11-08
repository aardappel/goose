// error: bump writes counter, which the enclosing program owns
var counter = 0;
fn bump() { counter++; }
fn main() {
    par for i in 4 { bump(); }
    print(counter);
}
