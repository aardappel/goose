// Content-addressed cache of generated C for the host test runner.
#pragma once

namespace goose::hosttest {

// SHA-256. Keep cache identity independent of std::hash, executable mtimes,
// and compiler version strings (which can be shared by different builds).
struct CacheDigest {
    uint32_t h[8] { 0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a,
                    0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19 };
    uint64_t bytes = 0;
    unsigned char block[64];

    void Compress() {
        static constexpr uint32_t k[] = {
            0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5,
            0xd807aa98, 0x12835b01, 0x243185be, 0x550c7dc3, 0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174,
            0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc, 0x2de92c6f, 0x4a7484aa, 0x5cb0a9dc, 0x76f988da,
            0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147, 0x06ca6351, 0x14292967,
            0x27b70a85, 0x2e1b2138, 0x4d2c6dfc, 0x53380d13, 0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85,
            0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3, 0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070,
            0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f, 0x682e6ff3,
            0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208, 0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2,
        };
        uint32_t w[64] {};
        for (unsigned i = 0; i < 64; ++i) w[i / 4] = (w[i / 4] << 8) | block[i];
        for (unsigned i = 16; i < 64; ++i) {
            auto a = w[i-15], b = w[i-2];
            w[i] = w[i-16] + (std::rotr(a, 7) ^ std::rotr(a, 18) ^ (a >> 3)) + w[i-7] +
                   (std::rotr(b, 17) ^ std::rotr(b, 19) ^ (b >> 10));
        }
        auto [a,b,c,d,e,f,g,j] = h;
        for (unsigned i = 0; i < 64; ++i) {
            auto t = j + (std::rotr(e, 6) ^ std::rotr(e, 11) ^ std::rotr(e, 25)) +
                     ((e & f) ^ (~e & g)) + k[i] + w[i];
            auto u = (std::rotr(a, 2) ^ std::rotr(a, 13) ^ std::rotr(a, 22)) + ((a & b) ^ (a & c) ^ (b & c));
            j = g; g = f; f = e; e = d + t; d = c; c = b; b = a; a = t + u;
        }
        uint32_t add[] { a,b,c,d,e,f,g,j };
        for (unsigned i = 0; i < 8; ++i) h[i] += add[i];
    }
    void Feed(string_view s) {
        while (!s.empty()) {
            size_t i = bytes % 64, n = min(s.size(), 64 - i);
            memcpy(block + i, s.data(), n);
            bytes += n;
            s.remove_prefix(n);
            if (bytes % 64 == 0) Compress();
        }
    }
    void Field(string_view s) { Feed(to_string(s.size())); Feed(":"); Feed(s); }
    string Finish() {
        uint64_t bits = bytes * 8;
        unsigned char pad[72] { 0x80 };
        size_t n = 64 - bytes % 64;
        if (n < 9) n += 64;
        for (size_t i = 1; i <= 8; ++i) { pad[n-i] = (unsigned char)bits; bits >>= 8; }
        Feed({ (const char *)pad, n });
        char out[65];
        for (size_t i = 0; i < 8; ++i) snprintf(out + i * 8, 9, "%08x", (unsigned)h[i]);
        return out;
    }
};

inline string CacheFileDigest(const string &path) {
    unique_ptr<FILE, decltype(&fclose)> f(fopen(path.c_str(), "rb"), fclose);
    if (!f) return {};
    CacheDigest d;
    char buf[16384];
    for (size_t n; (n = fread(buf, 1, sizeof buf, f.get()));) d.Feed({ buf, n });
    return ferror(f.get()) ? string() : d.Finish();
}

}  // namespace goose::hosttest
