// A function a prototype declares must be defined.
fn main() {
    let cs = embed_shader("comp", """
        layout(local_size_x = 1) in;
        float weight(float x);
        void main() { }
        """);
    print(cs.len);
}
// error: function 'weight' is declared but never defined
