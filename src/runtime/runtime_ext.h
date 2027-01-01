/* Goose runtime: extern-fn support, spliced in after the generated type
   declarations, since it is written against them: sl_u8 (a u8 slice: data,
   len) and gs_rref (a reference to a resizable: its header and its data
   stack). The runtime object has no generated types, and lays out the ones
   it uses here as codegen does (CodeGen::EmitCoreTypes, CT). An --include
   header follows this and may use what it defines. The generated program
   calls the OS primitives behind stdlib/os.goose (spec §7.10), slice_pool's
   span tree (both defined in runtime_os.h) and std's byte search directly
   from `extern "gs_..." fn` declarations; no prototype is emitted for a
   function declared here. */

#ifdef GS_RUNTIME_OBJECT
#pragma pack(push, 1)
typedef struct { uint8_t *base; int64_t len; } gs_rhdr;
typedef struct { gs_rhdr *hdr; gs_stack *stk; } gs_rref;
typedef struct { uint8_t *data; int64_t len; } sl_u8;
#pragma pack(pop)
#endif

/* Appends n bytes to the u8[>..] a builder reference points at: the
   resizable's elements top its stack, so the bytes go at the stack top and
   the header's count grows. */
static void gs_bld_append(gs_rref b, const void *p, int64_t n) {
    if (n <= 0) return;
    memcpy(b.stk->top, p, (size_t)n);
    b.stk->top += n;
    b.hdr->len += n;
}

/* The AVX2 Base64 decode transform follows aklomp/base64's AVX2 decoder
   (https://github.com/aklomp/base64), under its BSD 2-Clause license:

   Copyright (c) 2005-2007, Nick Galbreath
   Copyright (c) 2015-2018, Wojciech Muła
   Copyright (c) 2016-2017, Matthieu Darbois
   Copyright (c) 2013-2022, Alfred Klomp
   All rights reserved.

   Redistribution and use in source and binary forms, with or without
   modification, are permitted provided that the following conditions are
   met:

   - Redistributions of source code must retain the above copyright notice,
     this list of conditions and the following disclaimer.
   - Redistributions in binary form must reproduce the above copyright
     notice, this list of conditions and the following disclaimer in the
     documentation and/or other materials provided with the distribution.

   THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS "AS
   IS" AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED
   TO, THE IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A
   PARTICULAR PURPOSE ARE DISCLAIMED. IN NO EVENT SHALL THE COPYRIGHT
   HOLDER OR CONTRIBUTORS BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL,
   SPECIAL, EXEMPLARY, OR CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT LIMITED
   TO, PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES; LOSS OF USE, DATA, OR
   PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND ON ANY THEORY OF
   LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT (INCLUDING
   NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE OF THIS
   SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE. */
#if (defined(__x86_64__) || defined(_M_X64)) && !defined(_M_ARM64EC) && \
    (defined(__GNUC__) || defined(__clang__)) && !defined(__TINYC__) && GS_SIMD >= 1
#include <immintrin.h>

#define GS_B64_AVX2 __attribute__((target("avx2")))

static GS_INLINE uint8_t gs_b64_value(uint8_t c) {
    if (c >= 'A' && c <= 'Z') return (uint8_t)(c - 'A');
    if (c >= 'a' && c <= 'z') return (uint8_t)(c - 'a' + 26);
    if (c >= '0' && c <= '9') return (uint8_t)(c - '0' + 52);
    if (c == '+') return 62;
    if (c == '/') return 63;
    return 255;
}

static GS_B64_AVX2 int64_t gs_base64_decode_avx2(sl_u8 dst, sl_u8 src) {
    if (src.len < 32 || (src.len & 3) != 0 || dst.len != src.len / 4 * 3) return -1;
    if (gs_simd_level() < 1) return -1;

    const __m256i lut_lo = _mm256_setr_epi8(
        0x15, 0x11, 0x11, 0x11, 0x11, 0x11, 0x11, 0x11,
        0x11, 0x11, 0x13, 0x1A, 0x1B, 0x1B, 0x1B, 0x1A,
        0x15, 0x11, 0x11, 0x11, 0x11, 0x11, 0x11, 0x11,
        0x11, 0x11, 0x13, 0x1A, 0x1B, 0x1B, 0x1B, 0x1A);
    const __m256i lut_hi = _mm256_setr_epi8(
        0x10, 0x10, 0x01, 0x02, 0x04, 0x08, 0x04, 0x08,
        0x10, 0x10, 0x10, 0x10, 0x10, 0x10, 0x10, 0x10,
        0x10, 0x10, 0x01, 0x02, 0x04, 0x08, 0x04, 0x08,
        0x10, 0x10, 0x10, 0x10, 0x10, 0x10, 0x10, 0x10);
    const __m256i lut_roll = _mm256_setr_epi8(
        0, 16, 19, 4, -65, -65, -71, -71,
        0, 0, 0, 0, 0, 0, 0, 0,
        0, 16, 19, 4, -65, -65, -71, -71,
        0, 0, 0, 0, 0, 0, 0, 0);
    const __m256i mask_2f = _mm256_set1_epi8(0x2f);

    size_t i = 0;
    size_t o = 0;
    const size_t n = (size_t)src.len;
    for (; i + 32 <= n; i += 32, o += 24) {
        __m256i str = _mm256_loadu_si256((const __m256i *)(const void *)(src.data + i));
        const __m256i hi_nibbles = _mm256_and_si256(_mm256_srli_epi32(str, 4), mask_2f);
        const __m256i lo_nibbles = _mm256_and_si256(str, mask_2f);
        const __m256i hi = _mm256_shuffle_epi8(lut_hi, hi_nibbles);
        const __m256i lo = _mm256_shuffle_epi8(lut_lo, lo_nibbles);
        if (!_mm256_testz_si256(lo, hi)) return 0;

        const __m256i eq_2f = _mm256_cmpeq_epi8(str, mask_2f);
        const __m256i roll = _mm256_shuffle_epi8(lut_roll, _mm256_add_epi8(eq_2f, hi_nibbles));
        str = _mm256_add_epi8(str, roll);

        const __m256i merge = _mm256_maddubs_epi16(str, _mm256_set1_epi32(0x01400140));
        __m256i out = _mm256_madd_epi16(merge, _mm256_set1_epi32(0x00011000));
        out = _mm256_shuffle_epi8(out, _mm256_setr_epi8(
            2, 1, 0, 6, 5, 4, 10, 9, 8, 14, 13, 12, -1, -1, -1, -1,
            2, 1, 0, 6, 5, 4, 10, 9, 8, 14, 13, 12, -1, -1, -1, -1));
        out = _mm256_permutevar8x32_epi32(out, _mm256_setr_epi32(0, 1, 2, 4, 5, 6, -1, -1));

        _mm_storeu_si128((__m128i *)(void *)(dst.data + o), _mm256_castsi256_si128(out));
        _mm_storel_epi64((__m128i *)(void *)(dst.data + o + 16), _mm256_extracti128_si256(out, 1));
    }

    for (; i < n; i += 4, o += 3) {
        const uint8_t c0 = src.data[i], c1 = src.data[i + 1];
        const uint8_t c2 = src.data[i + 2], c3 = src.data[i + 3];
        const uint8_t a = gs_b64_value(c0), b = gs_b64_value(c1);
        const uint8_t c = gs_b64_value(c2), d = gs_b64_value(c3);
        if ((a | b | c | d) == 255) return 0;
        dst.data[o] = (uint8_t)(a << 2 | b >> 4);
        dst.data[o + 1] = (uint8_t)(b << 4 | c >> 2);
        dst.data[o + 2] = (uint8_t)(c << 6 | d);
    }
    return 1;
}
#undef GS_B64_AVX2
#else
static int64_t gs_base64_decode_avx2(sl_u8 dst, sl_u8 src) {
    (void)dst;
    (void)src;
    return -1;
}
#endif

/* ffi's cstr and bytes (stdlib/ffi.goose): the bytes at a pointer a C
   library handed back as a u64, copied into a builder, so nothing foreign
   is a Goose value without a copy. The pointer is trusted as every extern
   call trusts C; a null one appends nothing and is the false result. */
static uint8_t gs_ffi_cstr(uint64_t p, gs_rref out) {
    const char *s = (const char *)(uintptr_t)p;
    if (!s) return 0;
    gs_bld_append(out, s, (int64_t)strlen(s));
    return 1;
}
static uint8_t gs_ffi_bytes(uint64_t p, int64_t n, gs_rref out) {
    if (!p) return 0;
    gs_bld_append(out, (const void *)(uintptr_t)p, n);
    return 1;
}

/* math's sqrt (stdlib/math.goose). Goose has no errno, and C's sqrt has to
   set it for a negative argument: clang and gcc then guard the square root
   instruction with a test and a library call at every use, and will not
   vectorize a loop around one. A compiler that has a square root without
   errno uses that instead; the value is the same correctly rounded root
   either way, and NaN for a negative argument. */
#if defined(__has_builtin)
#if __has_builtin(__builtin_elementwise_sqrt)
#define GS_SQRT_NO_ERRNO 1
#endif
#endif
#ifdef GS_SQRT_NO_ERRNO
static double gs_sqrt(double x) { return __builtin_elementwise_sqrt(x); }
static float gs_sqrtf(float x) { return __builtin_elementwise_sqrt(x); }
#else
static double gs_sqrt(double x) { return sqrt(x); }
static float gs_sqrtf(float x) { return sqrtf(x); }
#endif

/* binary's float reads and writes (stdlib/binary.goose): a value from its
   bits and back, which memcpy keeps exactly, NaN payloads included. */
static float gs_f32_from_bits(uint32_t bits) {
    float x;
    memcpy(&x, &bits, sizeof x);
    return x;
}
static double gs_f64_from_bits(uint64_t bits) {
    double x;
    memcpy(&x, &bits, sizeof x);
    return x;
}
static uint32_t gs_f32_to_bits(float x) {
    uint32_t bits;
    memcpy(&bits, &x, sizeof bits);
    return bits;
}
static uint64_t gs_f64_to_bits(double x) {
    uint64_t bits;
    memcpy(&bits, &x, sizeof bits);
    return bits;
}

/* math's mul_add (stdlib/math.goose): x * y + z, fused into one rounding
   where the code is built for FMA, as two roundings elsewhere
   (GS_MUL_ADD_MODE, runtime.h). A call names the macro, which picks the
   mode where the call is written: a simd function's AVX2 and AVX-512
   versions fuse whatever the target. A function value is resolved at
   compile time, so its calls name the macro too. The function of the same
   name, in the target's mode, is only for C that names it without the
   macro. The fused form is inlined into its caller, so that it is built
   with the caller's FMA. */
static inline double gs_mul_add_separate(double x, double y, double z) { return x * y + z; }
static inline float gs_mul_addf_separate(float x, float y, float z) { return x * y + z; }
#if (defined(__GNUC__) || defined(__clang__)) && !defined(__TINYC__)
static inline __attribute__((always_inline)) double gs_mul_add_fused(double x, double y, double z) {
    return __builtin_fma(x, y, z);
}
static inline __attribute__((always_inline)) float gs_mul_addf_fused(float x, float y, float z) {
    return __builtin_fmaf(x, y, z);
}
#elif defined(_MSC_VER) && defined(GS_SIMD_MSVC) && GS_SIMD_MSVC >= 1
/* MSVC fuses only in a simd fn's AVX2 and AVX-512 versions (runtime_lanes.h
   gives them to it), which run where the CPU has FMA: the instruction, where
   fma() would be a call into the C library. */
static __forceinline double gs_mul_add_fused(double x, double y, double z) {
    return _mm_cvtsd_f64(_mm_fmadd_sd(_mm_set_sd(x), _mm_set_sd(y), _mm_set_sd(z)));
}
static __forceinline float gs_mul_addf_fused(float x, float y, float z) {
    return _mm_cvtss_f32(_mm_fmadd_ss(_mm_set_ss(x), _mm_set_ss(y), _mm_set_ss(z)));
}
#else
static inline double gs_mul_add_fused(double x, double y, double z) { return fma(x, y, z); }
static inline float gs_mul_addf_fused(float x, float y, float z) { return fmaf(x, y, z); }
#endif
#define GS_MUL_ADD_CAT2(a, b) a##b
#define GS_MUL_ADD_CAT(a, b) GS_MUL_ADD_CAT2(a, b)
static double gs_mul_add(double x, double y, double z) {
    return GS_MUL_ADD_CAT(gs_mul_add_, GS_MUL_ADD_BASE)(x, y, z);
}
static float gs_mul_addf(float x, float y, float z) {
    return GS_MUL_ADD_CAT(gs_mul_addf_, GS_MUL_ADD_BASE)(x, y, z);
}
#define gs_mul_add(x, y, z) GS_MUL_ADD_CAT(gs_mul_add_, GS_MUL_ADD_MODE)(x, y, z)
#define gs_mul_addf(x, y, z) GS_MUL_ADD_CAT(gs_mul_addf_, GS_MUL_ADD_MODE)(x, y, z)

/* math's other libm functions (stdlib/math.goose). C has them set errno on a
   domain or range error, so a C compiler takes each call for a write to
   memory: a loop around one loads again after it whatever it had hoisted
   out or kept in registers. Goose has no errno, so gcc and clang are told
   that each depends on its arguments alone. Under clang each is libm's own
   function declared under a name of its own with an asm label, which clang
   still knows as that libm function where symbols take no prefix. Where
   they do (Apple's leading underscore), clang marks the label as a literal
   symbol name, "\01_pow", and no longer knows it as libm's. gcc knows a
   function only by the name it is declared under, so there, and under
   clang on Apple, each name forwards to libm's, redeclared const: the
   compiler then still combines sin and cos of one value into sincos, turns
   pow(x, 2.0) into x * x and folds constant arguments. Since gcc 16, gcc
   turns pow(x, 2.0) into x * x only without -fmath-errno (the call would
   set errno on overflow), so under gcc pow squares a constant 2 itself;
   that is the only one of gcc's folds that errno holds back. Elsewhere the
   name forwards to libm. */
#if defined(__clang__) && !defined(__APPLE__) && !defined(__TINYC__)
#define GS_LIBM_SYM2(p, f) #p #f
#define GS_LIBM_SYM(p, f) GS_LIBM_SYM2(p, f)
#define GS_LIBM
#define GS_LIBM1(f) __asm__(GS_LIBM_SYM(__USER_LABEL_PREFIX__, f)) __attribute__((const));
#define GS_LIBM2(f) GS_LIBM1(f)
#define GS_LIBM_POW(f) GS_LIBM1(f)
#elif defined(__GNUC__) && !defined(__TINYC__)
__attribute__((const)) double sin(double), cos(double), tan(double), asin(double), acos(double),
    atan(double), atan2(double, double), exp(double), log(double), log2(double), log10(double),
    pow(double, double), hypot(double, double), cbrt(double), exp2(double), expm1(double),
    log1p(double), sinh(double), cosh(double), tanh(double);
__attribute__((const)) float sinf(float), cosf(float), tanf(float), asinf(float), acosf(float),
    atanf(float), atan2f(float, float), expf(float), logf(float), log2f(float), log10f(float),
    powf(float, float), hypotf(float, float), cbrtf(float), exp2f(float), expm1f(float),
    log1pf(float), sinhf(float), coshf(float), tanhf(float);
#define GS_LIBM static inline
#define GS_LIBM1(f) { return f(x); }
#define GS_LIBM2(f) { return f(x, y); }
#define GS_LIBM_POW(f) { return __builtin_constant_p(y) && y == 2 ? x * x : f(x, y); }
#else
#define GS_LIBM static
#define GS_LIBM1(f) { return f(x); }
#define GS_LIBM2(f) { return f(x, y); }
#define GS_LIBM_POW(f) GS_LIBM2(f)
#endif
GS_LIBM double gs_sin(double x) GS_LIBM1(sin)
GS_LIBM double gs_cos(double x) GS_LIBM1(cos)
GS_LIBM double gs_tan(double x) GS_LIBM1(tan)
GS_LIBM double gs_asin(double x) GS_LIBM1(asin)
GS_LIBM double gs_acos(double x) GS_LIBM1(acos)
GS_LIBM double gs_atan(double x) GS_LIBM1(atan)
GS_LIBM double gs_atan2(double x, double y) GS_LIBM2(atan2)
GS_LIBM double gs_exp(double x) GS_LIBM1(exp)
GS_LIBM double gs_log(double x) GS_LIBM1(log)
GS_LIBM double gs_log2(double x) GS_LIBM1(log2)
GS_LIBM double gs_log10(double x) GS_LIBM1(log10)
GS_LIBM double gs_pow(double x, double y) GS_LIBM_POW(pow)
GS_LIBM double gs_hypot(double x, double y) GS_LIBM2(hypot)
GS_LIBM double gs_cbrt(double x) GS_LIBM1(cbrt)
GS_LIBM double gs_exp2(double x) GS_LIBM1(exp2)
GS_LIBM double gs_expm1(double x) GS_LIBM1(expm1)
GS_LIBM double gs_log1p(double x) GS_LIBM1(log1p)
GS_LIBM double gs_sinh(double x) GS_LIBM1(sinh)
GS_LIBM double gs_cosh(double x) GS_LIBM1(cosh)
GS_LIBM double gs_tanh(double x) GS_LIBM1(tanh)
GS_LIBM float gs_sinf(float x) GS_LIBM1(sinf)
GS_LIBM float gs_cosf(float x) GS_LIBM1(cosf)
GS_LIBM float gs_tanf(float x) GS_LIBM1(tanf)
GS_LIBM float gs_asinf(float x) GS_LIBM1(asinf)
GS_LIBM float gs_acosf(float x) GS_LIBM1(acosf)
GS_LIBM float gs_atanf(float x) GS_LIBM1(atanf)
GS_LIBM float gs_atan2f(float x, float y) GS_LIBM2(atan2f)
GS_LIBM float gs_expf(float x) GS_LIBM1(expf)
GS_LIBM float gs_logf(float x) GS_LIBM1(logf)
GS_LIBM float gs_log2f(float x) GS_LIBM1(log2f)
GS_LIBM float gs_log10f(float x) GS_LIBM1(log10f)
GS_LIBM float gs_powf(float x, float y) GS_LIBM_POW(powf)
GS_LIBM float gs_hypotf(float x, float y) GS_LIBM2(hypotf)
GS_LIBM float gs_cbrtf(float x) GS_LIBM1(cbrtf)
GS_LIBM float gs_exp2f(float x) GS_LIBM1(exp2f)
GS_LIBM float gs_expm1f(float x) GS_LIBM1(expm1f)
GS_LIBM float gs_log1pf(float x) GS_LIBM1(log1pf)
GS_LIBM float gs_sinhf(float x) GS_LIBM1(sinhf)
GS_LIBM float gs_coshf(float x) GS_LIBM1(coshf)
GS_LIBM float gs_tanhf(float x) GS_LIBM1(tanhf)

/* std's find_any and find_pair over a slice (gs_scan_any, gs_scan_pair); a
   set is a pointer to std's ByteSet. */
static int64_t gs_find_any(sl_u8 s, const void *set) { return gs_scan_any(s.data, s.len, set); }
static int64_t gs_find_pair(sl_u8 s, const void *a, int64_t d, const void *b) {
    return gs_scan_pair(s.data, s.len, a, d, b);
}

/* std's popcount, clz and ctz (64 for zero): the instruction where the C
   compiler has one, and counting under TinyCC. MSVC's popcount is an
   instruction past x86-64's baseline, which /arch:AVX and up promise. */
#if defined(_MSC_VER) && !defined(__clang__)
#include <intrin.h>
#endif
static int64_t gs_popcount(uint64_t x) {
#if (defined(__GNUC__) || defined(__clang__)) && !defined(__TINYC__)
    return __builtin_popcountll(x);
#elif defined(_MSC_VER) && defined(_M_X64) && defined(__AVX__)
    return (int64_t)__popcnt64(x);
#else
    int64_t n = 0;
    while (x) {
        x &= x - 1;
        n++;
    }
    return n;
#endif
}
static int64_t gs_clz(uint64_t x) {
#if (defined(__GNUC__) || defined(__clang__)) && !defined(__TINYC__)
    return x ? __builtin_clzll(x) : 64;
#elif defined(_MSC_VER) && (defined(_M_X64) || defined(_M_ARM64))
    unsigned long i;
    return _BitScanReverse64(&i, x) ? 63 - (int64_t)i : 64;
#else
    int64_t n = 0;
    if (!x) return 64;
    while (!(x >> 63)) {
        x <<= 1;
        n++;
    }
    return n;
#endif
}
static int64_t gs_ctz(uint64_t x) {
#if (defined(__GNUC__) || defined(__clang__)) && !defined(__TINYC__)
    return x ? __builtin_ctzll(x) : 64;
#elif defined(_MSC_VER) && (defined(_M_X64) || defined(_M_ARM64))
    unsigned long i;
    return _BitScanForward64(&i, x) ? (int64_t)i : 64;
#else
    int64_t n = 0;
    if (!x) return 64;
    while (!(x & 1)) {
        x >>= 1;
        n++;
    }
    return n;
#endif
}
/* A program TinyCC compiles against the separate runtime (goose run) calls
   the runtime's copies of std's mul_hi, mul_wide, add_carry and sub_borrow
   (gs_rt_mul_hi and kin, below): TinyCC has neither the 128-bit product nor
   add with carry, so its own code for them takes four multiplications or a
   pair of comparisons, where the runtime, compiled with Goose itself, takes
   one instruction. */
#if defined(__TINYC__) && defined(GS_SEPARATE_RUNTIME) && !defined(GS_RUNTIME_OBJECT)
#define gs_mul_hi gs_rt_mul_hi
#define gs_mul_wide gs_rt_mul_wide
#define gs_add_carry gs_rt_add_carry
#define gs_sub_borrow gs_rt_sub_borrow
#else
/* std's mul_hi: the high 64 bits of a * b, one instruction (umulh on
   arm64, mul on x86-64) through the divisions' gs_mulhi_u64 where the C
   compiler has 128-bit products, and four 32-bit products elsewhere
   (TinyCC, which under goose run calls the runtime's copy instead, below). */
static uint64_t gs_mul_hi(uint64_t a, uint64_t b) {
#if GS_HAVE_U128
    return gs_mulhi_u64(a, b);
#else
    uint64_t a0 = a & 0xFFFFFFFF, a1 = a >> 32, b0 = b & 0xFFFFFFFF, b1 = b >> 32;
    uint64_t p00 = a0 * b0, p01 = a0 * b1, p10 = a1 * b0;
    uint64_t mid = (p00 >> 32) + (p01 & 0xFFFFFFFF) + (p10 & 0xFFFFFFFF);
    return a1 * b1 + (p01 >> 32) + (p10 >> 32) + (mid >> 32);
#endif
}

/* std's mul_wide: the 128-bit product of a and b, its low half through lo.
   Under clang and GCC 14 on one unsigned __int128 product (mul on x86-64,
   mul and umulh on arm64), which keeps the halves together in the carry
   chains that follow: with GCC 16 on an i7-8700 RSA ran 8-22% and the NIST
   curves 5-9% faster than with the halves apart. GCC 9 made slower code of
   it than of the high half from gs_mul_hi and the low one from a * b, which
   older GCCs keep. */
static uint64_t gs_mul_wide(uint64_t a, uint64_t b, uint64_t *lo) {
#if (defined(__clang__) || (defined(__GNUC__) && __GNUC__ >= 14)) && defined(__SIZEOF_INT128__)
    unsigned __int128 p = (unsigned __int128)a * b;
    *lo = (uint64_t)p;
    return (uint64_t)(p >> 64);
#elif defined(_MSC_VER) && _MSC_VER >= 1920 && defined(_M_X64)
    uint64_t hi;
    *lo = _umul128(a, b, &hi);
    return hi;
#else
    *lo = a * b;
    return gs_mul_hi(a, b);
#endif
}

/* std's add_carry and sub_borrow: a + b + c with its carry out through k,
   and a - b - c with its borrow out, where any nonzero c counts as 1. c is
   normalized on every path because MSVC's intrinsics read only a byte of
   it, as zero or nonzero, while the builtins and the comparisons would add
   all of it. In a chain c is the last call's 0 or 1, and the C compiler
   drops the test. Sum and carry come from
   one call, so that the C compiler sees one addition with carry in and out:
   clang's (and GCC 14's) __builtin_addcll and __builtin_subcll, which LLVM
   chains through the flags (adc and sbb on x86-64, adcs and sbcs on arm64),
   MSVC's _addcarry_u64 and _subborrow_u64, and elsewhere unsigned
   comparisons. With the sum and the carry apart, as comparisons on a sum
   computed again, clang left a setb or cset and an add at every limb: P-256
   ECDH ran 10.8k op/s against 13.7k on an i7-8700 (clang 17), and 10.5k
   against 16.2k on an Apple M1. */
#if defined(__has_builtin) && !defined(__TINYC__)
#if __has_builtin(__builtin_addcll) && __has_builtin(__builtin_subcll)
#define GS_ADDC_BUILTIN 1
#endif
#endif
#if !defined(GS_ADDC_BUILTIN) && defined(_MSC_VER) && !defined(__clang__) && defined(_M_X64)
#include <intrin.h>
#define GS_ADDC_MSVC 1
#endif
static uint64_t gs_add_carry(uint64_t a, uint64_t b, uint64_t c, uint64_t *k) {
    c = c != 0;
#if defined(GS_ADDC_BUILTIN)
    unsigned long long co;
    uint64_t s = __builtin_addcll(a, b, c, &co);
    *k = co;
    return s;
#elif defined(GS_ADDC_MSVC)
    unsigned long long s;
    *k = _addcarry_u64((unsigned char)c, a, b, &s);
    return s;
#else
    uint64_t s = a + b;
    uint64_t t = s + c;
    *k = (uint64_t)(s < a) | (uint64_t)(t < s);
    return t;
#endif
}

static uint64_t gs_sub_borrow(uint64_t a, uint64_t b, uint64_t c, uint64_t *k) {
    c = c != 0;
#if defined(GS_ADDC_BUILTIN)
    unsigned long long bo;
    uint64_t d = __builtin_subcll(a, b, c, &bo);
    *k = bo;
    return d;
#elif defined(GS_ADDC_MSVC)
    unsigned long long d;
    *k = _subborrow_u64((unsigned char)c, a, b, &d);
    return d;
#else
    uint64_t d = a - b;
    *k = (uint64_t)(a < b) | (uint64_t)(d < c);
    return d - c;
#endif
}
#endif

#ifdef GS_SEPARATE_RUNTIME
GS_API uint64_t gs_rt_mul_hi(uint64_t a, uint64_t b);
GS_API uint64_t gs_rt_mul_wide(uint64_t a, uint64_t b, uint64_t *lo);
GS_API uint64_t gs_rt_add_carry(uint64_t a, uint64_t b, uint64_t c, uint64_t *k);
GS_API uint64_t gs_rt_sub_borrow(uint64_t a, uint64_t b, uint64_t c, uint64_t *k);
#ifdef GS_RUNTIME_OBJECT
/* Their definitions, in the runtime object alone: extern by the
   declarations above (no GS_API here, which the JIT's symbol table would
   list a second time). */
uint64_t gs_rt_mul_hi(uint64_t a, uint64_t b) { return gs_mul_hi(a, b); }
uint64_t gs_rt_mul_wide(uint64_t a, uint64_t b, uint64_t *lo) { return gs_mul_wide(a, b, lo); }
uint64_t gs_rt_add_carry(uint64_t a, uint64_t b, uint64_t c, uint64_t *k) { return gs_add_carry(a, b, c, k); }
uint64_t gs_rt_sub_borrow(uint64_t a, uint64_t b, uint64_t c, uint64_t *k) { return gs_sub_borrow(a, b, c, k); }
#endif
#endif

/* std's rotl, rotr and byte_swap, so each is one instruction rather than an
   idiom the C compiler may or may not recognize: MSVC's intrinsics, GCC's
   and clang's byte-swap builtins, and the rotate idiom both GCC and clang
   turn into rol/ror. Under TinyCC they are plain shifts. The count is taken
   modulo the width, so a negative one turns the other way. */
static uint32_t gs_rotl32(uint32_t x, int64_t n) {
#if defined(_MSC_VER) && !defined(__clang__)
    return _rotl(x, (int)(n & 31));
#else
    uint32_t s = (uint32_t)n & 31;
    return (x << s) | (x >> (-s & 31));
#endif
}
static uint64_t gs_rotl64(uint64_t x, int64_t n) {
#if defined(_MSC_VER) && !defined(__clang__)
    return _rotl64(x, (int)(n & 63));
#else
    uint32_t s = (uint32_t)n & 63;
    return (x << s) | (x >> (-s & 63));
#endif
}
static uint32_t gs_rotr32(uint32_t x, int64_t n) {
#if defined(_MSC_VER) && !defined(__clang__)
    return _rotr(x, (int)(n & 31));
#else
    uint32_t s = (uint32_t)n & 31;
    return (x >> s) | (x << (-s & 31));
#endif
}
static uint64_t gs_rotr64(uint64_t x, int64_t n) {
#if defined(_MSC_VER) && !defined(__clang__)
    return _rotr64(x, (int)(n & 63));
#else
    uint32_t s = (uint32_t)n & 63;
    return (x >> s) | (x << (-s & 63));
#endif
}
static uint16_t gs_byte_swap16(uint16_t x) {
#if (defined(__GNUC__) || defined(__clang__)) && !defined(__TINYC__)
    return __builtin_bswap16(x);
#elif defined(_MSC_VER)
    return _byteswap_ushort(x);
#else
    return (uint16_t)((x << 8) | (x >> 8));
#endif
}
static uint32_t gs_byte_swap32(uint32_t x) {
#if (defined(__GNUC__) || defined(__clang__)) && !defined(__TINYC__)
    return __builtin_bswap32(x);
#elif defined(_MSC_VER)
    return _byteswap_ulong(x);
#else
    return (x << 24) | ((x & 0xFF00) << 8) | ((x >> 8) & 0xFF00) | (x >> 24);
#endif
}
static uint64_t gs_byte_swap64(uint64_t x) {
#if (defined(__GNUC__) || defined(__clang__)) && !defined(__TINYC__)
    return __builtin_bswap64(x);
#elif defined(_MSC_VER)
    return _byteswap_uint64(x);
#else
    return ((uint64_t)gs_byte_swap32((uint32_t)x) << 32) | gs_byte_swap32((uint32_t)(x >> 32));
#endif
}

GS_API uint8_t gs_os_read_file(sl_u8 path, gs_rref out);
GS_API int64_t gs_os_read_file_range(sl_u8 path, int64_t offset, int64_t max, gs_rref out);
GS_API uint8_t gs_os_write_file(sl_u8 path, sl_u8 data);
GS_API uint8_t gs_os_write_file_atomic(sl_u8 path, sl_u8 data);
GS_API uint8_t gs_os_append_file(sl_u8 path, sl_u8 data);
GS_API uint8_t gs_os_file_exists(sl_u8 path);
GS_API uint8_t gs_os_remove_file(sl_u8 path);
GS_API uint8_t gs_os_rename_file(sl_u8 from, sl_u8 to);
GS_API uint8_t gs_os_make_dir(sl_u8 path);
GS_API uint8_t gs_os_is_dir(sl_u8 path);
GS_API uint8_t gs_os_remove_dir(sl_u8 path);
GS_API uint8_t gs_os_list_dir(sl_u8 path, gs_rref out);
GS_API void gs_os_write_stdout(sl_u8 s);
GS_API void gs_os_write_stderr(sl_u8 s);
GS_API void gs_os_flush_stdout(void);
GS_API uint8_t gs_os_read_line(gs_rref out);
GS_API void gs_os_read_stdin(gs_rref out);
GS_API uint8_t gs_os_read_stdin_max(gs_rref out, int64_t max);
GS_API int64_t gs_os_arg_count(void);
GS_API void gs_os_arg(int64_t i, gs_rref out);
GS_API uint8_t gs_os_getenv(sl_u8 name, gs_rref out);
GS_API uint8_t gs_os_resource_dir(gs_rref out);
GS_API uint8_t gs_os_list_sep(void);
GS_API uint8_t gs_os_temp_dir(gs_rref out);
GS_API uint8_t gs_os_home_dir(gs_rref out);
GS_API int64_t gs_os_time_ns(void);
GS_API int64_t gs_os_clock_ns(void);
GS_API void gs_os_sleep_ms(int64_t ms);
GS_API uint64_t gs_os_random_u64(void);
GS_API uint8_t gs_os_random_bytes(sl_u8 out);
/* os.trim_memory: discards unused complete pages of this thread program's
   data stacks. Defined with the region registry it walks (runtime_impl.h),
   but declared here like the other os primitives, so that no prototype is
   emitted for it. For generated code only, whose callers write back their
   cached tops first; C called from Goose must not call it. 0 means an OS
   request failed; a top outside its region panics. */
GS_API uint8_t gs_trim_memory(void);
/* The shortest digits of a finite double, by magnitude: the ones print
   writes (runtime_impl.h's gs_float_digits), into dig, which holds at least
   17. Their count, and in *point the power of ten they are a fraction of:
   they spell 0.d1 d2 ... * 10^*point. 0 for zero, NaN and the infinities.
   Behind std's float_text::shortest_digits, for json's format_number. */
GS_API int64_t gs_f64_digits(double x, sl_u8 dig, int64_t *point);
/* std's slice_pool (stdlib/slice_pool_internal.goose) keeps its freelist in
   a checked copy of the runtime's span tree (runtime_os.h): `nodes` is a
   node[>..] of GS_SPAN_NODE-byte nodes, and `tree` its header, a field
   beside it. A corrupt tree is reported at `at`, where the program called
   slice_pool (SFunction::takesloc). */
GS_API int64_t gs_slice_pool_place(gs_rref nodes, void *tree, int64_t len, int64_t cnt,
                                   const gs_loc *at);
GS_API void gs_slice_pool_free(gs_rref nodes, void *tree, int64_t idx, int64_t cnt,
                               const gs_loc *at);
GS_API int64_t gs_slice_pool_regrow(gs_rref nodes, void *tree, int64_t len, int64_t idx,
                                    int64_t ol, int64_t cnt, const gs_loc *at);
/* slice_pool's trim: discards the complete pages inside every free span of
   `items`, elements of `elem` bytes; 0 means an OS request failed. */
GS_API uint8_t gs_slice_pool_trim(gs_rref nodes, void *tree, sl_u8 items, int64_t elem,
                                  const gs_loc *at);
