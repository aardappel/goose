// lsp: fixture for test/lsp_protocol.py: the GLSL tokens of the source
// strings written directly in embed_shader calls. The string global
// both the literal and the `shared_shader` variable below are highlighted.
let shared_shader = """
    float helper(float x) { return x * 2.0; }
    """;

fn main() {
    let a = embed_shader("frag", """
        #include "../gfx/probe_common.glsl"
        #define SCALE 2.0
        layout(location = 0) out vec4 result;
        // a line comment
        /* a
           block comment */
        void main() {
            float x = doubled(SCALE);
            result = vec4(x * 1.0);
        }
        """);
    let b = embed_shader("frag", shared_shader, "void main() { }");
}

// lsp: token 5:5 type+defaultLibrary
// lsp: token 5:11 function
// lsp: token 10:9 macro
// lsp: token 10:18 string
// lsp: token 11:17 macro
// lsp: token 11:23 number
// lsp: token 12:9 keyword
// lsp: token 12:16 keyword
// lsp: token 12:34 type+defaultLibrary
// lsp: token 12:39 variable
// lsp: token 13:9 comment
// lsp: token 15:1 comment
// lsp: token 16:9 type+defaultLibrary
// lsp: token 16:14 function
// lsp: token 17:13 type+defaultLibrary
// lsp: token 17:19 variable
// lsp: token 17:23 function
// lsp: token 17:31 macro
// lsp: token 18:29 operator
// lsp: token 21:50 type+defaultLibrary
// lsp: token 21:55 function
