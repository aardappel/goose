fn main() {
    let shader = """
        void main() { float x = 1.0; }
        """;
    let a = embed_shader("frag", shader);
}

// lsp: error 5
// lsp: token 3:9 type+defaultLibrary
// lsp: token 3:14 function
