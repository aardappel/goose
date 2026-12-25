fn main() {
    let vs = embed_shader("vert", """
        layout(location = 2147483647) in vec4 pos;
        void main() { gl_Position = pos; }
        """);
    print(vs.len);
}
// error: vertex input 'pos' needs a location from 0 to 15
