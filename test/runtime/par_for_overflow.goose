// runtime-define: GS_DEBUG=1
fn main() {
    var n = 9223372036854775807;
    print(n);
    par for i in 1 { n++; }
    print(n);
}
