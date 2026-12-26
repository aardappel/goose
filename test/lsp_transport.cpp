// Framing is independent of analysis. Keep assertions active in release.
#ifdef NDEBUG
#undef NDEBUG
#endif
#include "../src/includes.h"
#include "../src/utils.h"
#include "../src/small_vector.h"
#include "../src/lexer.h"
#include "../src/json.h"
// URI helpers in the same header use these; this unit exercises only the
// transport and does not need the build/package implementation headers.
namespace goose {
string ForwardSlashes(string path);
string AbsolutePath(const string &path);
}
#include "../src/lsp_rpc.h"

using namespace goose;

static FILE *Input(const char *path, const string &text) {
    auto f = fopen(path, "w+b");
    assert(f);
    assert(fwrite(text.data(), 1, text.size(), f) == text.size());
    rewind(f);
    return f;
}

int main(int argc, char **argv) {
    assert(argc == 2);
    const string name = "content-length";
    const string body = "{\"id\":\"KeEp-\xf0\x9f\xaa\xbf\",\"method\":\"CaseSensitive\"}";
    string frames;
    // Every casing of the 13 letters, with unrelated headers on either
    // side. Concatenated frames must each consume exactly their own body.
    for (unsigned bits = 0; bits < (1u << 13); bits++) {
        auto header = name;
        unsigned letter = 0;
        for (auto &c : header)
            if (c >= 'a' && c <= 'z') {
                if (bits & (1u << letter)) c -= 'a' - 'A';
                letter++;
            }
        frames += "X-Trace: Content-Length: 1\r\n" + header + ": " + to_string(body.size()) +
                  "\r\nContent-Type: application/vscode-jsonrpc; charset=utf-8\r\n\r\n" + body;
    }
    auto f = Input(argv[1], frames);
    string got;
    for (unsigned i = 0; i < (1u << 13); i++) {
        assert(Transport::ReadMessage(f, got));
        assert(got == body);
    }
    assert(!Transport::ReadMessage(f, got));
    fclose(f);
    // Unknown names must not masquerade as the length. Keep the existing
    // missing/oversized/truncated-frame rejection, for every common casing.
    for (const string header : { "Content-Length", "content-length", "CONTENT-LENGTH" }) {
        for (const auto &text : {
                 header + "-Extra: 2\r\n\r\n{}",
                 "X-" + header + ": 2\r\n\r\n{}",
                 header + ": 67108865\r\n\r\n",
                 header + ": 3\r\n\r\n{}" }) {
            f = Input(argv[1], text);
            assert(!Transport::ReadMessage(f, got));
            fclose(f);
        }
    }
    remove(argv[1]);
    puts("8192 header casings and 12 rejected frames");
}
