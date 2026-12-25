// error: embed_shader: NUL character in file path
fn main() { print(embed_shader("probe.frag\0ignored.frag").len); }
