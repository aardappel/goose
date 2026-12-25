// error: NUL character in shader source
fn main() { print(embed_shader("frag", "void main() {}\0ignored").len); }
