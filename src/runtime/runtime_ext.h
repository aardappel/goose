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
/* std's mul_hi: the high 64 bits of a * b, one instruction (umulh on
   arm64, mul on x86-64) through the divisions' gs_mulhi_u64 where the C
   compiler has 128-bit products, and four 32-bit products elsewhere
   (TinyCC). */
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

/* std's CPU crypto instructions: AES rounds, the carry-less product and the
   SHA-1, SHA-256 and SHA-512 compression functions. A 128-bit block is two
   u64 halves, bytes 0-7 of it little-endian in the low one, so that the
   halves load from memory as they lie. The AES rounds are x86's AESENC,
   AESENCLAST, AESDEC, AESDECLAST and AESIMC; on arm64 a round is AESE with
   a zero key, AESMC and an EOR, which clang folds into the next round's
   AESE once the calls are inlined (aese(x ^ k, 0) is aese(x, k)), so that a
   chain of rounds compiles to the instructions alone.

   Where the instructions are used:
   - x86-64 under GCC and clang (inline assembly, so no target attribute
     keeps the helpers from inlining into code built for the baseline) and
     MSVC (intrinsics), when CPUID reports AES-NI and PCLMULQDQ; the test
     is a const function, so the C compiler hoists it out of loops;
   - arm64 under GCC and clang when the compiler targets the crypto
     extensions (__ARM_FEATURE_AES, __ARM_FEATURE_SHA2, __ARM_FEATURE_SHA512:
     Apple's default target has all three), with no run-time test.
   Everywhere else, and under TinyCC, each function is portable C computing
   the same: the AES rounds and the carry-less product without branches or
   indexes that depend on the data (an S-box from inversion in GF(2^8)),
   slow but constant time. gs_cpu_crypto() reports which are instructions:
   bit 0 AES, 1 the carry-less product, 2 SHA-1, 3 SHA-256, 4 SHA-512, and
   bit 5 that the AES instruction XORs its key in first (arm64's AESE); on
   x86-64 bit 6 is SSE4.1 and bit 7 AVX, which AES-GCM's kernels take. */
#if !defined(__TINYC__) && (defined(__x86_64__) || defined(_M_X64)) && \
    (defined(__GNUC__) || defined(__clang__) || defined(_MSC_VER))
#define GS_CRYPTO_X86 1
#if defined(__GNUC__) || defined(__clang__)
#include <emmintrin.h>
#define GS_CRYPTO_CONST __attribute__((const, noinline))
#else
#include <intrin.h>
#define GS_CRYPTO_CONST
#endif
#elif !defined(__TINYC__) && (defined(__GNUC__) || defined(__clang__)) && \
    defined(__aarch64__) && defined(__AARCH64EL__) && defined(__ARM_FEATURE_AES)
#define GS_CRYPTO_ARM 1
#include <arm_neon.h>
#endif

#if GS_CRYPTO_X86
static GS_NOINLINE uint32_t gs_crypto_detect(void) {
    uint32_t c, f, xcr0 = 0;
#if defined(__GNUC__) || defined(__clang__)
    uint32_t a, b, d;
    __asm__("cpuid" : "=a"(a), "=b"(b), "=c"(c), "=d"(d) : "a"(1), "c"(0));
    if (((c >> 27) & 1) && ((c >> 28) & 1)) {
        uint32_t hi;
        __asm__("xgetbv" : "=a"(xcr0), "=d"(hi) : "c"(0));
        (void)hi;
    }
#else
    int r[4];
    __cpuid(r, 1);
    c = (uint32_t)r[2];
    if (((c >> 27) & 1) && ((c >> 28) & 1)) xcr0 = (uint32_t)_xgetbv(0);
#endif
    /* AES-NI (bit 25) and PCLMULQDQ (bit 1) both, or neither; SSE4.1 (bit
       19); AVX (bit 28) where the OS saves the YMM registers (OSXSAVE, bit
       27, then XCR0's bits 1 and 2). */
    f = ((c >> 25) & (c >> 1) & 1) ? 3u : 0u;
    if ((c >> 19) & 1) f |= 64u;
    if ((xcr0 & 6) == 6) f |= 128u;
    return f;
}

/* Detected at the first call and kept: every thread computes the same, so
   a race between two first calls is harmless. */
static GS_CRYPTO_CONST uint32_t gs_cpu_crypto(void) {
    static volatile uint32_t flags;
    uint32_t f = flags;
    if (!f) flags = f = gs_crypto_detect() | 0x80000000u;
    return f & 0x7fffffffu;
}
#elif GS_CRYPTO_ARM
static uint32_t gs_cpu_crypto(void) {
    return 35u
#ifdef __ARM_FEATURE_SHA2
           | 12u
#endif
#ifdef __ARM_FEATURE_SHA512
           | 16u
#endif
        ;
}
#else
static uint32_t gs_cpu_crypto(void) { return 0; }
#endif

/* The portable forms. A byte's S-box is its inverse in GF(2^8), x^254
   by eleven constant-time products, through the affine map. */
static uint8_t gs_gf8_mul(uint8_t a, uint8_t b) {
    uint8_t r = 0;
    int i;
    for (i = 0; i < 8; i++) {
        r ^= a & (uint8_t)-(b & 1);
        a = (uint8_t)((a << 1) ^ (0x1b & (uint8_t)-(a >> 7)));
        b >>= 1;
    }
    return r;
}
static uint8_t gs_gf8_inv(uint8_t x) {
    uint8_t x2 = gs_gf8_mul(x, x), x3 = gs_gf8_mul(x2, x), x12, x15, x240;
    x12 = gs_gf8_mul(x3, x3);
    x12 = gs_gf8_mul(x12, x12);
    x15 = gs_gf8_mul(x12, x3);
    x240 = gs_gf8_mul(x15, x15);
    x240 = gs_gf8_mul(x240, x240);
    x240 = gs_gf8_mul(x240, x240);
    x240 = gs_gf8_mul(x240, x240);
    return gs_gf8_mul(gs_gf8_mul(x240, x12), x2);
}
static uint8_t gs_rotl8(uint8_t x, int n) { return (uint8_t)((x << n) | (x >> (8 - n))); }
static uint8_t gs_aes_sub(uint8_t x) {
    uint8_t y = gs_gf8_inv(x);
    return (uint8_t)(y ^ gs_rotl8(y, 1) ^ gs_rotl8(y, 2) ^ gs_rotl8(y, 3) ^ gs_rotl8(y, 4) ^ 0x63);
}
static uint8_t gs_aes_inv_sub(uint8_t x) {
    return gs_gf8_inv((uint8_t)(gs_rotl8(x, 1) ^ gs_rotl8(x, 3) ^ gs_rotl8(x, 6) ^ 0x05));
}
static uint8_t gs_xtime(uint8_t x) { return (uint8_t)((x << 1) ^ (0x1b & (uint8_t)-(x >> 7))); }

/* The block's bytes from its halves and back; byte 4 c + r is row r of
   column c. */
static void gs_aes_unpack(uint8_t b[16], uint64_t lo, uint64_t hi) {
    int i;
    for (i = 0; i < 8; i++) {
        b[i] = (uint8_t)(lo >> (8 * i));
        b[8 + i] = (uint8_t)(hi >> (8 * i));
    }
}
static uint64_t gs_aes_pack(const uint8_t b[16], gs_u64 *hi) {
    uint64_t lo = 0, h = 0;
    int i;
    for (i = 7; i >= 0; i--) {
        lo = lo << 8 | b[i];
        h = h << 8 | b[8 + i];
    }
    *hi = h;
    return lo;
}
static void gs_aes_mix(uint8_t b[16], int inverse) {
    int c;
    for (c = 0; c < 4; c++) {
        uint8_t *p = b + 4 * c, a0 = p[0], a1 = p[1], a2 = p[2], a3 = p[3], u, v;
        if (inverse) {
            /* InvMixColumns is MixColumns after adding x^2 (a0 + a2) to
               rows 0 and 2 and x^2 (a1 + a3) to rows 1 and 3 (Daemen and
               Rijmen, The Design of Rijndael, 4.1.3). */
            u = gs_xtime(gs_xtime((uint8_t)(a0 ^ a2)));
            v = gs_xtime(gs_xtime((uint8_t)(a1 ^ a3)));
            a0 ^= u; a1 ^= v; a2 ^= u; a3 ^= v;
        }
        u = (uint8_t)(a0 ^ a1 ^ a2 ^ a3);
        p[0] = (uint8_t)(a0 ^ u ^ gs_xtime((uint8_t)(a0 ^ a1)));
        p[1] = (uint8_t)(a1 ^ u ^ gs_xtime((uint8_t)(a1 ^ a2)));
        p[2] = (uint8_t)(a2 ^ u ^ gs_xtime((uint8_t)(a2 ^ a3)));
        p[3] = (uint8_t)(a3 ^ u ^ gs_xtime((uint8_t)(a3 ^ a0)));
    }
}

/* One round of either direction, as the x86 instruction: (Inv)ShiftRows
   and (Inv)SubBytes, (Inv)MixColumns unless last, then the key. */
static GS_NOINLINE uint64_t gs_aes_round_soft(uint64_t s0, uint64_t s1, uint64_t k0, uint64_t k1, gs_u64 *hi,
                                  int inverse, int last) {
    uint8_t a[16], b[16];
    int r, c;
    gs_aes_unpack(a, s0, s1);
    for (c = 0; c < 4; c++)
        for (r = 0; r < 4; r++) {
            /* Row r turns left by r columns, or right when inverse. */
            uint8_t x = a[4 * ((c + (inverse ? 4 - r : r)) & 3) + r];
            b[4 * c + r] = inverse ? gs_aes_inv_sub(x) : gs_aes_sub(x);
        }
    if (!last) gs_aes_mix(b, inverse);
    {
        uint64_t h, l = gs_aes_pack(b, &h);
        *hi = h ^ k1;
        return l ^ k0;
    }
}
static GS_NOINLINE uint64_t gs_aes_imc_soft(uint64_t s0, uint64_t s1, gs_u64 *hi) {
    uint8_t b[16];
    gs_aes_unpack(b, s0, s1);
    gs_aes_mix(b, 1);
    return gs_aes_pack(b, hi);
}
static GS_NOINLINE uint64_t gs_clmul_soft(uint64_t a, uint64_t b, gs_u64 *hi) {
    uint64_t lo = 0, h = 0;
    int i;
    for (i = 0; i < 64; i++) {
        uint64_t m = (uint64_t)0 - ((b >> i) & 1);
        lo ^= (a << i) & m;
        h ^= i ? (a >> (64 - i)) & m : 0;
    }
    *hi = h;
    return lo;
}

/* The rounds work in place on the block at s: through pointers, so that
   clang keeps a Goose u64[2] in one vector register (it splits a value
   passed as two u64s into two general registers). GCC keeps a u64[2] as
   two u64s whatever is done with it, and a 16-byte load of them would
   stall on their two 8-byte stores; built from the two and taken apart
   into them (GS_V128_LD, GS_V128_ST), the block stays in a vector register
   from one call to the next, GCC folding the two away. */
#if defined(__GNUC__) && !defined(__clang__)
#define GS_V128_GCC 1
#endif
static GS_INLINE void gs_aes_enc(gs_u64 *s, const gs_u64 *k);
static GS_INLINE void gs_aes_enc_last(gs_u64 *s, const gs_u64 *k);
static GS_INLINE void gs_aes_dec(gs_u64 *s, const gs_u64 *k);
static GS_INLINE void gs_aes_dec_last(gs_u64 *s, const gs_u64 *k);
#define GS_AES_SOFT(s, k, inv, last)                                     \
    do {                                                                 \
        uint64_t h_;                                                     \
        (s)[0] = gs_aes_round_soft((s)[0], (s)[1], (k)[0], (k)[1], &h_, inv, last); \
        (s)[1] = h_;                                                     \
    } while (0)
#if GS_CRYPTO_X86
#if defined(__GNUC__) || defined(__clang__)
#define GS_X86_OP(op, x, y) __asm__(#op " %1, %0" : "+x"(x) : "x"(y))
#else
#define GS_X86_OP(op, x, y) ((x) = _mm_##op##_si128((x), (y)))
#endif
#if GS_V128_GCC
#define GS_V128_LD(p) ((__m128i){(long long)(p)[0], (long long)(p)[1]})
#define GS_V128_ST(p, v) ((p)[0] = (uint64_t)(v)[0], (p)[1] = (uint64_t)(v)[1])
#else
#define GS_V128_LD(p) _mm_loadu_si128((const __m128i *)(const void *)(p))
#define GS_V128_ST(p, v) _mm_storeu_si128((__m128i *)(void *)(p), (v))
#endif
#if defined(__GNUC__) || defined(__clang__)
#define GS_AES_FN(name, op, inv, last)                                          \
    static GS_INLINE void name(gs_u64 *s, const gs_u64 *k) {                  \
        __m128i x, y;                                                         \
        if (!(gs_cpu_crypto() & 1)) {                                         \
            GS_AES_SOFT(s, k, inv, last);                                     \
            return;                                                           \
        }                                                                     \
        x = GS_V128_LD(s);                                                    \
        y = GS_V128_LD(k);                                                    \
        GS_X86_OP(op, x, y);                                                  \
        GS_V128_ST(s, x);                                                     \
    }
#else
/* MSVC inlines the test and the portable form into every round, and joined
   their results in two general registers, which took four fifths of the
   rounds' speed: here the two join in the vector register, the portable
   form out of line. */
static GS_NOINLINE __m128i gs_aes_soft_v(__m128i x, __m128i y, int inv, int last) {
    gs_u64 s[2], k[2];
    _mm_storeu_si128((__m128i *)(void *)s, x);
    _mm_storeu_si128((__m128i *)(void *)k, y);
    GS_AES_SOFT(s, k, inv, last);
    return _mm_loadu_si128((const __m128i *)(const void *)s);
}
#define GS_AES_FN(name, op, inv, last)                                          \
    static GS_INLINE void name(gs_u64 *s, const gs_u64 *k) {                  \
        __m128i x = GS_V128_LD(s), y = GS_V128_LD(k);                         \
        x = (gs_cpu_crypto() & 1) ? _mm_##op##_si128(x, y)                    \
                                  : gs_aes_soft_v(x, y, inv, last);           \
        GS_V128_ST(s, x);                                                     \
    }
#endif
#elif GS_CRYPTO_ARM
#if GS_V128_GCC
#define GS_V128_LD(p) vreinterpretq_u8_u64((uint64x2_t){(p)[0], (p)[1]})
#define GS_V128_ST(p, v)                                                        \
    do {                                                                      \
        uint64x2_t w_ = vreinterpretq_u64_u8(v);                              \
        (p)[0] = w_[0], (p)[1] = w_[1];                                       \
    } while (0)
#else
#define GS_V128_LD(p) vld1q_u8((const uint8_t *)(p))
#define GS_V128_ST(p, v) vst1q_u8((uint8_t *)(p), (v))
#endif
#define GS_AES_FN(name, op, inv, last)                                          \
    static GS_INLINE void name(gs_u64 *s, const gs_u64 *k) {                  \
        uint8x16_t x = GS_V128_LD(s), z = vdupq_n_u8(0);                      \
        x = op;                                                               \
        GS_V128_ST(s, veorq_u8(x, GS_V128_LD(k)));                            \
    }
#define aesenc vaesmcq_u8(vaeseq_u8(x, z))
#define aesenclast vaeseq_u8(x, z)
#define aesdec vaesimcq_u8(vaesdq_u8(x, z))
#define aesdeclast vaesdq_u8(x, z)
#else
#define GS_AES_FN(name, op, inv, last)                                          \
    static GS_INLINE void name(gs_u64 *s, const gs_u64 *k) { GS_AES_SOFT(s, k, inv, last); }
#endif
GS_AES_FN(gs_aes_enc, aesenc, 0, 0)
GS_AES_FN(gs_aes_enc_last, aesenclast, 0, 1)
GS_AES_FN(gs_aes_dec, aesdec, 1, 0)
GS_AES_FN(gs_aes_dec_last, aesdeclast, 1, 1)
#undef aesenc
#undef aesenclast
#undef aesdec
#undef aesdeclast

static GS_INLINE void gs_aes_imc(gs_u64 *s) {
#if GS_CRYPTO_X86
    __m128i x;
    if (gs_cpu_crypto() & 1) {
        x = GS_V128_LD(s);
#if defined(__GNUC__) || defined(__clang__)
        __asm__("aesimc %0, %0" : "+x"(x));
#else
        x = _mm_aesimc_si128(x);
#endif
        GS_V128_ST(s, x);
        return;
    }
#elif GS_CRYPTO_ARM
    GS_V128_ST(s, vaesimcq_u8(GS_V128_LD(s)));
    return;
#endif
    {
        uint64_t h;
        s[0] = gs_aes_imc_soft(s[0], s[1], &h);
        s[1] = h;
    }
}

/* std's xor_block: a ^= b, one vector instruction (SSE2 is in x86-64's
   baseline). Done in C rather than as two u64 XORs in Goose, so that the
   C compiler sees only whole-block operations on the block and keeps it
   in a vector register. */
static GS_INLINE void gs_xor_block(gs_u64 *a, const gs_u64 *b) {
#if GS_CRYPTO_X86
    __m128i v = _mm_xor_si128(GS_V128_LD(a), GS_V128_LD(b));
    GS_V128_ST(a, v);
#elif GS_CRYPTO_ARM
    /* As bytes, the type the AES intrinsics take: an XOR of another type
       would hide behind a cast from clang's folding it into AESE. */
    uint8x16_t v = veorq_u8(GS_V128_LD(a), GS_V128_LD(b));
    GS_V128_ST(a, v);
#else
    a[0] ^= b[0];
    a[1] ^= b[1];
#endif
}

/* std's load_block and store_block: 16 bytes as a block's two
   little-endian halves, one 16-byte load or store. */
static GS_INLINE void gs_load_block(const uint8_t *p, gs_u64 *x) {
#if GS_CRYPTO_X86
    __m128i v = _mm_loadu_si128((const __m128i *)(const void *)p);
    GS_V128_ST(x, v);
#elif GS_CRYPTO_ARM
    uint8x16_t v = vld1q_u8(p);
    GS_V128_ST(x, v);
#elif defined(__BYTE_ORDER__) && __BYTE_ORDER__ == __ORDER_BIG_ENDIAN__
    int i;
    x[0] = x[1] = 0;
    for (i = 7; i >= 0; i--) x[0] = x[0] << 8 | p[i], x[1] = x[1] << 8 | p[8 + i];
#else
    memcpy((void *)x, p, 16);
#endif
}
static GS_INLINE void gs_store_block(uint8_t *p, const gs_u64 *x) {
#if GS_CRYPTO_X86
    _mm_storeu_si128((__m128i *)(void *)p, GS_V128_LD(x));
#elif GS_CRYPTO_ARM
    vst1q_u8(p, GS_V128_LD(x));
#elif defined(__BYTE_ORDER__) && __BYTE_ORDER__ == __ORDER_BIG_ENDIAN__
    int i;
    for (i = 0; i < 8; i++) p[i] = (uint8_t)(x[0] >> (8 * i)), p[8 + i] = (uint8_t)(x[1] >> (8 * i));
#else
    memcpy(p, (const void *)x, 16);
#endif
}

/* The carry-less product of a and b: the low half, and the high in *hi. */
static GS_INLINE uint64_t gs_clmul(uint64_t a, uint64_t b, gs_u64 *hi) {
#if GS_CRYPTO_X86
    __m128i x, y;
    if (!(gs_cpu_crypto() & 2)) return gs_clmul_soft(a, b, hi);
    x = _mm_cvtsi64_si128((long long)a);
    y = _mm_cvtsi64_si128((long long)b);
#if defined(__GNUC__) || defined(__clang__)
    __asm__("pclmulqdq $0, %1, %0" : "+x"(x) : "x"(y));
#else
    x = _mm_clmulepi64_si128(x, y, 0);
#endif
    *hi = (uint64_t)_mm_cvtsi128_si64(_mm_unpackhi_epi64(x, x));
    return (uint64_t)_mm_cvtsi128_si64(x);
#elif GS_CRYPTO_ARM
    {
        uint64x2_t r = vreinterpretq_u64_p128(vmull_p64((poly64_t)a, (poly64_t)b));
        *hi = vgetq_lane_u64(r, 1);
        return vgetq_lane_u64(r, 0);
    }
#else
    return gs_clmul_soft(a, b, hi);
#endif
}

/* SHA-1, SHA-256 and SHA-512 over whole blocks (64, 64 and 128 bytes): the
   state is updated by each block of p in turn. The round constants: */
static const uint32_t gs_sha256_k[64] = {
    0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5,
    0xd807aa98, 0x12835b01, 0x243185be, 0x550c7dc3, 0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174,
    0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc, 0x2de92c6f, 0x4a7484aa, 0x5cb0a9dc, 0x76f988da,
    0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147, 0x06ca6351, 0x14292967,
    0x27b70a85, 0x2e1b2138, 0x4d2c6dfc, 0x53380d13, 0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85,
    0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3, 0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070,
    0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f, 0x682e6ff3,
    0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208, 0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2,
};
static const uint64_t gs_sha512_k[80] = {
    0x428a2f98d728ae22ULL, 0x7137449123ef65cdULL, 0xb5c0fbcfec4d3b2fULL, 0xe9b5dba58189dbbcULL,
    0x3956c25bf348b538ULL, 0x59f111f1b605d019ULL, 0x923f82a4af194f9bULL, 0xab1c5ed5da6d8118ULL,
    0xd807aa98a3030242ULL, 0x12835b0145706fbeULL, 0x243185be4ee4b28cULL, 0x550c7dc3d5ffb4e2ULL,
    0x72be5d74f27b896fULL, 0x80deb1fe3b1696b1ULL, 0x9bdc06a725c71235ULL, 0xc19bf174cf692694ULL,
    0xe49b69c19ef14ad2ULL, 0xefbe4786384f25e3ULL, 0x0fc19dc68b8cd5b5ULL, 0x240ca1cc77ac9c65ULL,
    0x2de92c6f592b0275ULL, 0x4a7484aa6ea6e483ULL, 0x5cb0a9dcbd41fbd4ULL, 0x76f988da831153b5ULL,
    0x983e5152ee66dfabULL, 0xa831c66d2db43210ULL, 0xb00327c898fb213fULL, 0xbf597fc7beef0ee4ULL,
    0xc6e00bf33da88fc2ULL, 0xd5a79147930aa725ULL, 0x06ca6351e003826fULL, 0x142929670a0e6e70ULL,
    0x27b70a8546d22ffcULL, 0x2e1b21385c26c926ULL, 0x4d2c6dfc5ac42aedULL, 0x53380d139d95b3dfULL,
    0x650a73548baf63deULL, 0x766a0abb3c77b2a8ULL, 0x81c2c92e47edaee6ULL, 0x92722c851482353bULL,
    0xa2bfe8a14cf10364ULL, 0xa81a664bbc423001ULL, 0xc24b8b70d0f89791ULL, 0xc76c51a30654be30ULL,
    0xd192e819d6ef5218ULL, 0xd69906245565a910ULL, 0xf40e35855771202aULL, 0x106aa07032bbd1b8ULL,
    0x19a4c116b8d2d0c8ULL, 0x1e376c085141ab53ULL, 0x2748774cdf8eeb99ULL, 0x34b0bcb5e19b48a8ULL,
    0x391c0cb3c5c95a63ULL, 0x4ed8aa4ae3418acbULL, 0x5b9cca4f7763e373ULL, 0x682e6ff3d6b2b8a3ULL,
    0x748f82ee5defb2fcULL, 0x78a5636f43172f60ULL, 0x84c87814a1f0ab72ULL, 0x8cc702081a6439ecULL,
    0x90befffa23631e28ULL, 0xa4506cebde82bde9ULL, 0xbef9a3f7b2c67915ULL, 0xc67178f2e372532bULL,
    0xca273eceea26619cULL, 0xd186b8c721c0c207ULL, 0xeada7dd6cde0eb1eULL, 0xf57d4f7fee6ed178ULL,
    0x06f067aa72176fbaULL, 0x0a637dc5a2c898a6ULL, 0x113f9804bef90daeULL, 0x1b710b35131c471bULL,
    0x28db77f523047d84ULL, 0x32caab7b40c72493ULL, 0x3c9ebe0a15c9bebcULL, 0x431d67c49c100d4cULL,
    0x4cc5d4becb3e42b6ULL, 0x597f299cfc657e2aULL, 0x5fcb6fab3ad6faecULL, 0x6c44198c4a475817ULL,
};

static uint32_t gs_be32(const uint8_t *p) {
    return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3];
}
static uint32_t gs_ror32(uint32_t x, int n) { return (x >> n) | (x << (32 - n)); }
static uint64_t gs_ror64(uint64_t x, int n) { return (x >> n) | (x << (64 - n)); }

static void gs_sha1_soft(uint32_t h[5], const uint8_t *p, int64_t n) {
    uint32_t w[80], a, b, c, d, e, f, k, t;
    int i;
    for (; n >= 64; n -= 64, p += 64) {
        for (i = 0; i < 16; i++) w[i] = gs_be32(p + 4 * i);
        for (i = 16; i < 80; i++) w[i] = gs_ror32(w[i - 3] ^ w[i - 8] ^ w[i - 14] ^ w[i - 16], 31);
        a = h[0], b = h[1], c = h[2], d = h[3], e = h[4];
        for (i = 0; i < 80; i++) {
            if (i < 20) f = (b & c) | (~b & d), k = 0x5a827999;
            else if (i < 40) f = b ^ c ^ d, k = 0x6ed9eba1;
            else if (i < 60) f = (b & c) | (b & d) | (c & d), k = 0x8f1bbcdc;
            else f = b ^ c ^ d, k = 0xca62c1d6;
            t = gs_ror32(a, 27) + f + e + k + w[i];
            e = d, d = c, c = gs_ror32(b, 2), b = a, a = t;
        }
        h[0] += a, h[1] += b, h[2] += c, h[3] += d, h[4] += e;
    }
}

static void gs_sha256_soft(uint32_t h[8], const uint8_t *p, int64_t n) {
    uint32_t w[64], s[8], t1, t2;
    int i;
    for (; n >= 64; n -= 64, p += 64) {
        for (i = 0; i < 16; i++) w[i] = gs_be32(p + 4 * i);
        for (i = 16; i < 64; i++)
            w[i] = w[i - 16] + (gs_ror32(w[i - 15], 7) ^ gs_ror32(w[i - 15], 18) ^ (w[i - 15] >> 3)) +
                   w[i - 7] + (gs_ror32(w[i - 2], 17) ^ gs_ror32(w[i - 2], 19) ^ (w[i - 2] >> 10));
        for (i = 0; i < 8; i++) s[i] = h[i];
        for (i = 0; i < 64; i++) {
            t1 = s[7] + (gs_ror32(s[4], 6) ^ gs_ror32(s[4], 11) ^ gs_ror32(s[4], 25)) +
                 ((s[4] & s[5]) ^ (~s[4] & s[6])) + gs_sha256_k[i] + w[i];
            t2 = (gs_ror32(s[0], 2) ^ gs_ror32(s[0], 13) ^ gs_ror32(s[0], 22)) +
                 ((s[0] & s[1]) ^ (s[0] & s[2]) ^ (s[1] & s[2]));
            s[7] = s[6], s[6] = s[5], s[5] = s[4], s[4] = s[3] + t1;
            s[3] = s[2], s[2] = s[1], s[1] = s[0], s[0] = t1 + t2;
        }
        for (i = 0; i < 8; i++) h[i] += s[i];
    }
}

static void gs_sha512_soft(uint64_t h[8], const uint8_t *p, int64_t n) {
    uint64_t w[80], s[8], t1, t2;
    int i;
    for (; n >= 128; n -= 128, p += 128) {
        for (i = 0; i < 16; i++) w[i] = (uint64_t)gs_be32(p + 8 * i) << 32 | gs_be32(p + 8 * i + 4);
        for (i = 16; i < 80; i++)
            w[i] = w[i - 16] + (gs_ror64(w[i - 15], 1) ^ gs_ror64(w[i - 15], 8) ^ (w[i - 15] >> 7)) +
                   w[i - 7] + (gs_ror64(w[i - 2], 19) ^ gs_ror64(w[i - 2], 61) ^ (w[i - 2] >> 6));
        for (i = 0; i < 8; i++) s[i] = h[i];
        for (i = 0; i < 80; i++) {
            t1 = s[7] + (gs_ror64(s[4], 14) ^ gs_ror64(s[4], 18) ^ gs_ror64(s[4], 41)) +
                 ((s[4] & s[5]) ^ (~s[4] & s[6])) + gs_sha512_k[i] + w[i];
            t2 = (gs_ror64(s[0], 28) ^ gs_ror64(s[0], 34) ^ gs_ror64(s[0], 39)) +
                 ((s[0] & s[1]) ^ (s[0] & s[2]) ^ (s[1] & s[2]));
            s[7] = s[6], s[6] = s[5], s[5] = s[4], s[4] = s[3] + t1;
            s[3] = s[2], s[2] = s[1], s[1] = s[0], s[0] = t1 + t2;
        }
        for (i = 0; i < 8; i++) h[i] += s[i];
    }
}

#if GS_CRYPTO_ARM && defined(__ARM_FEATURE_SHA2)
/* The arm64 forms, written out: in arrays indexed by the round, clang
   keeps the message words in memory. Four rounds a step: the words of W
   from 4 i to 4 i + 3 plus their constants (t), with W 16 on made from
   the four steps before (su0, then su1). */
#define GS_SHA1_STEP(op, w, k)                                \
    t = vaddq_u32(w, vdupq_n_u32(k));                        \
    e1 = vsha1h_u32(vgetq_lane_u32(abcd, 0));                \
    abcd = op(abcd, e, t);                                   \
    e = e1;
static void gs_sha1_arm(uint32_t h[5], const uint8_t *p, int64_t n) {
    uint32x4_t abcd = vld1q_u32(h), abcd0, w0, w1, w2, w3, t;
    uint32_t e = h[4], e0, e1;
    for (; n >= 64; n -= 64, p += 64) {
        abcd0 = abcd, e0 = e;
        w0 = vreinterpretq_u32_u8(vrev32q_u8(vld1q_u8(p)));
        w1 = vreinterpretq_u32_u8(vrev32q_u8(vld1q_u8(p + 16)));
        w2 = vreinterpretq_u32_u8(vrev32q_u8(vld1q_u8(p + 32)));
        w3 = vreinterpretq_u32_u8(vrev32q_u8(vld1q_u8(p + 48)));
        GS_SHA1_STEP(vsha1cq_u32, w0, 0x5a827999) w0 = vsha1su1q_u32(vsha1su0q_u32(w0, w1, w2), w3);
        GS_SHA1_STEP(vsha1cq_u32, w1, 0x5a827999) w1 = vsha1su1q_u32(vsha1su0q_u32(w1, w2, w3), w0);
        GS_SHA1_STEP(vsha1cq_u32, w2, 0x5a827999) w2 = vsha1su1q_u32(vsha1su0q_u32(w2, w3, w0), w1);
        GS_SHA1_STEP(vsha1cq_u32, w3, 0x5a827999) w3 = vsha1su1q_u32(vsha1su0q_u32(w3, w0, w1), w2);
        GS_SHA1_STEP(vsha1cq_u32, w0, 0x5a827999) w0 = vsha1su1q_u32(vsha1su0q_u32(w0, w1, w2), w3);
        GS_SHA1_STEP(vsha1pq_u32, w1, 0x6ed9eba1) w1 = vsha1su1q_u32(vsha1su0q_u32(w1, w2, w3), w0);
        GS_SHA1_STEP(vsha1pq_u32, w2, 0x6ed9eba1) w2 = vsha1su1q_u32(vsha1su0q_u32(w2, w3, w0), w1);
        GS_SHA1_STEP(vsha1pq_u32, w3, 0x6ed9eba1) w3 = vsha1su1q_u32(vsha1su0q_u32(w3, w0, w1), w2);
        GS_SHA1_STEP(vsha1pq_u32, w0, 0x6ed9eba1) w0 = vsha1su1q_u32(vsha1su0q_u32(w0, w1, w2), w3);
        GS_SHA1_STEP(vsha1pq_u32, w1, 0x6ed9eba1) w1 = vsha1su1q_u32(vsha1su0q_u32(w1, w2, w3), w0);
        GS_SHA1_STEP(vsha1mq_u32, w2, 0x8f1bbcdc) w2 = vsha1su1q_u32(vsha1su0q_u32(w2, w3, w0), w1);
        GS_SHA1_STEP(vsha1mq_u32, w3, 0x8f1bbcdc) w3 = vsha1su1q_u32(vsha1su0q_u32(w3, w0, w1), w2);
        GS_SHA1_STEP(vsha1mq_u32, w0, 0x8f1bbcdc) w0 = vsha1su1q_u32(vsha1su0q_u32(w0, w1, w2), w3);
        GS_SHA1_STEP(vsha1mq_u32, w1, 0x8f1bbcdc) w1 = vsha1su1q_u32(vsha1su0q_u32(w1, w2, w3), w0);
        GS_SHA1_STEP(vsha1mq_u32, w2, 0x8f1bbcdc) w2 = vsha1su1q_u32(vsha1su0q_u32(w2, w3, w0), w1);
        GS_SHA1_STEP(vsha1pq_u32, w3, 0xca62c1d6) w3 = vsha1su1q_u32(vsha1su0q_u32(w3, w0, w1), w2);
        GS_SHA1_STEP(vsha1pq_u32, w0, 0xca62c1d6)
        GS_SHA1_STEP(vsha1pq_u32, w1, 0xca62c1d6)
        GS_SHA1_STEP(vsha1pq_u32, w2, 0xca62c1d6)
        GS_SHA1_STEP(vsha1pq_u32, w3, 0xca62c1d6)
        abcd = vaddq_u32(abcd, abcd0), e += e0;
    }
    vst1q_u32(h, abcd);
    h[4] = e;
}
#undef GS_SHA1_STEP

#define GS_SHA256_STEP(w, i)                                      \
    t = vaddq_u32(w, vld1q_u32(gs_sha256_k + 4 * (i)));          \
    s = abcd;                                                    \
    abcd = vsha256hq_u32(abcd, efgh, t);                         \
    efgh = vsha256h2q_u32(efgh, s, t);
static void gs_sha256_arm(uint32_t h[8], const uint8_t *p, int64_t n) {
    uint32x4_t abcd = vld1q_u32(h), efgh = vld1q_u32(h + 4), abcd0, efgh0, w0, w1, w2, w3, t, s;
    for (; n >= 64; n -= 64, p += 64) {
        abcd0 = abcd, efgh0 = efgh;
        w0 = vreinterpretq_u32_u8(vrev32q_u8(vld1q_u8(p + 0)));
        w1 = vreinterpretq_u32_u8(vrev32q_u8(vld1q_u8(p + 16)));
        w2 = vreinterpretq_u32_u8(vrev32q_u8(vld1q_u8(p + 32)));
        w3 = vreinterpretq_u32_u8(vrev32q_u8(vld1q_u8(p + 48)));
        GS_SHA256_STEP(w0, 0) w0 = vsha256su1q_u32(vsha256su0q_u32(w0, w1), w2, w3);
        GS_SHA256_STEP(w1, 1) w1 = vsha256su1q_u32(vsha256su0q_u32(w1, w2), w3, w0);
        GS_SHA256_STEP(w2, 2) w2 = vsha256su1q_u32(vsha256su0q_u32(w2, w3), w0, w1);
        GS_SHA256_STEP(w3, 3) w3 = vsha256su1q_u32(vsha256su0q_u32(w3, w0), w1, w2);
        GS_SHA256_STEP(w0, 4) w0 = vsha256su1q_u32(vsha256su0q_u32(w0, w1), w2, w3);
        GS_SHA256_STEP(w1, 5) w1 = vsha256su1q_u32(vsha256su0q_u32(w1, w2), w3, w0);
        GS_SHA256_STEP(w2, 6) w2 = vsha256su1q_u32(vsha256su0q_u32(w2, w3), w0, w1);
        GS_SHA256_STEP(w3, 7) w3 = vsha256su1q_u32(vsha256su0q_u32(w3, w0), w1, w2);
        GS_SHA256_STEP(w0, 8) w0 = vsha256su1q_u32(vsha256su0q_u32(w0, w1), w2, w3);
        GS_SHA256_STEP(w1, 9) w1 = vsha256su1q_u32(vsha256su0q_u32(w1, w2), w3, w0);
        GS_SHA256_STEP(w2, 10) w2 = vsha256su1q_u32(vsha256su0q_u32(w2, w3), w0, w1);
        GS_SHA256_STEP(w3, 11) w3 = vsha256su1q_u32(vsha256su0q_u32(w3, w0), w1, w2);
        GS_SHA256_STEP(w0, 12)
        GS_SHA256_STEP(w1, 13)
        GS_SHA256_STEP(w2, 14)
        GS_SHA256_STEP(w3, 15)
        abcd = vaddq_u32(abcd, abcd0), efgh = vaddq_u32(efgh, efgh0);
    }
    vst1q_u32(h, abcd);
    vst1q_u32(h + 4, efgh);
}
#undef GS_SHA256_STEP
#endif

#if GS_CRYPTO_ARM && defined(__ARM_FEATURE_SHA512)
/* Two rounds a step, on the state in pairs (ab, cd, ef, gh) that change
   roles each step, as in the Arm reference sequence; W from 16 on is made
   from the eight pairs before at the start of a step. */
#define GS_SHA512_STEP(w, i, ab, cd, ef, gh)                                  \
    t = vaddq_u64(w, vld1q_u64(gs_sha512_k + 2 * (i)));                      \
    t = vaddq_u64(vextq_u64(t, t, 1), gh);                                   \
    t = vsha512hq_u64(t, vextq_u64(ef, gh, 1), vextq_u64(cd, ef, 1));        \
    gh = vsha512h2q_u64(t, cd, ab);                                          \
    cd = vaddq_u64(cd, t);
static void gs_sha512_arm(uint64_t h[8], const uint8_t *p, int64_t n) {
    uint64x2_t ab = vld1q_u64(h), cd = vld1q_u64(h + 2), ef = vld1q_u64(h + 4), gh = vld1q_u64(h + 6);
    uint64x2_t ab0, cd0, ef0, gh0, w0, w1, w2, w3, w4, w5, w6, w7, t;
    for (; n >= 128; n -= 128, p += 128) {
        ab0 = ab, cd0 = cd, ef0 = ef, gh0 = gh;
        w0 = vreinterpretq_u64_u8(vrev64q_u8(vld1q_u8(p + 0)));
        w1 = vreinterpretq_u64_u8(vrev64q_u8(vld1q_u8(p + 16)));
        w2 = vreinterpretq_u64_u8(vrev64q_u8(vld1q_u8(p + 32)));
        w3 = vreinterpretq_u64_u8(vrev64q_u8(vld1q_u8(p + 48)));
        w4 = vreinterpretq_u64_u8(vrev64q_u8(vld1q_u8(p + 64)));
        w5 = vreinterpretq_u64_u8(vrev64q_u8(vld1q_u8(p + 80)));
        w6 = vreinterpretq_u64_u8(vrev64q_u8(vld1q_u8(p + 96)));
        w7 = vreinterpretq_u64_u8(vrev64q_u8(vld1q_u8(p + 112)));
        GS_SHA512_STEP(w0, 0, ab, cd, ef, gh)
        GS_SHA512_STEP(w1, 1, gh, ab, cd, ef)
        GS_SHA512_STEP(w2, 2, ef, gh, ab, cd)
        GS_SHA512_STEP(w3, 3, cd, ef, gh, ab)
        GS_SHA512_STEP(w4, 4, ab, cd, ef, gh)
        GS_SHA512_STEP(w5, 5, gh, ab, cd, ef)
        GS_SHA512_STEP(w6, 6, ef, gh, ab, cd)
        GS_SHA512_STEP(w7, 7, cd, ef, gh, ab)
        w0 = vsha512su1q_u64(vsha512su0q_u64(w0, w1), w7, vextq_u64(w4, w5, 1));
        GS_SHA512_STEP(w0, 8, ab, cd, ef, gh)
        w1 = vsha512su1q_u64(vsha512su0q_u64(w1, w2), w0, vextq_u64(w5, w6, 1));
        GS_SHA512_STEP(w1, 9, gh, ab, cd, ef)
        w2 = vsha512su1q_u64(vsha512su0q_u64(w2, w3), w1, vextq_u64(w6, w7, 1));
        GS_SHA512_STEP(w2, 10, ef, gh, ab, cd)
        w3 = vsha512su1q_u64(vsha512su0q_u64(w3, w4), w2, vextq_u64(w7, w0, 1));
        GS_SHA512_STEP(w3, 11, cd, ef, gh, ab)
        w4 = vsha512su1q_u64(vsha512su0q_u64(w4, w5), w3, vextq_u64(w0, w1, 1));
        GS_SHA512_STEP(w4, 12, ab, cd, ef, gh)
        w5 = vsha512su1q_u64(vsha512su0q_u64(w5, w6), w4, vextq_u64(w1, w2, 1));
        GS_SHA512_STEP(w5, 13, gh, ab, cd, ef)
        w6 = vsha512su1q_u64(vsha512su0q_u64(w6, w7), w5, vextq_u64(w2, w3, 1));
        GS_SHA512_STEP(w6, 14, ef, gh, ab, cd)
        w7 = vsha512su1q_u64(vsha512su0q_u64(w7, w0), w6, vextq_u64(w3, w4, 1));
        GS_SHA512_STEP(w7, 15, cd, ef, gh, ab)
        w0 = vsha512su1q_u64(vsha512su0q_u64(w0, w1), w7, vextq_u64(w4, w5, 1));
        GS_SHA512_STEP(w0, 16, ab, cd, ef, gh)
        w1 = vsha512su1q_u64(vsha512su0q_u64(w1, w2), w0, vextq_u64(w5, w6, 1));
        GS_SHA512_STEP(w1, 17, gh, ab, cd, ef)
        w2 = vsha512su1q_u64(vsha512su0q_u64(w2, w3), w1, vextq_u64(w6, w7, 1));
        GS_SHA512_STEP(w2, 18, ef, gh, ab, cd)
        w3 = vsha512su1q_u64(vsha512su0q_u64(w3, w4), w2, vextq_u64(w7, w0, 1));
        GS_SHA512_STEP(w3, 19, cd, ef, gh, ab)
        w4 = vsha512su1q_u64(vsha512su0q_u64(w4, w5), w3, vextq_u64(w0, w1, 1));
        GS_SHA512_STEP(w4, 20, ab, cd, ef, gh)
        w5 = vsha512su1q_u64(vsha512su0q_u64(w5, w6), w4, vextq_u64(w1, w2, 1));
        GS_SHA512_STEP(w5, 21, gh, ab, cd, ef)
        w6 = vsha512su1q_u64(vsha512su0q_u64(w6, w7), w5, vextq_u64(w2, w3, 1));
        GS_SHA512_STEP(w6, 22, ef, gh, ab, cd)
        w7 = vsha512su1q_u64(vsha512su0q_u64(w7, w0), w6, vextq_u64(w3, w4, 1));
        GS_SHA512_STEP(w7, 23, cd, ef, gh, ab)
        w0 = vsha512su1q_u64(vsha512su0q_u64(w0, w1), w7, vextq_u64(w4, w5, 1));
        GS_SHA512_STEP(w0, 24, ab, cd, ef, gh)
        w1 = vsha512su1q_u64(vsha512su0q_u64(w1, w2), w0, vextq_u64(w5, w6, 1));
        GS_SHA512_STEP(w1, 25, gh, ab, cd, ef)
        w2 = vsha512su1q_u64(vsha512su0q_u64(w2, w3), w1, vextq_u64(w6, w7, 1));
        GS_SHA512_STEP(w2, 26, ef, gh, ab, cd)
        w3 = vsha512su1q_u64(vsha512su0q_u64(w3, w4), w2, vextq_u64(w7, w0, 1));
        GS_SHA512_STEP(w3, 27, cd, ef, gh, ab)
        w4 = vsha512su1q_u64(vsha512su0q_u64(w4, w5), w3, vextq_u64(w0, w1, 1));
        GS_SHA512_STEP(w4, 28, ab, cd, ef, gh)
        w5 = vsha512su1q_u64(vsha512su0q_u64(w5, w6), w4, vextq_u64(w1, w2, 1));
        GS_SHA512_STEP(w5, 29, gh, ab, cd, ef)
        w6 = vsha512su1q_u64(vsha512su0q_u64(w6, w7), w5, vextq_u64(w2, w3, 1));
        GS_SHA512_STEP(w6, 30, ef, gh, ab, cd)
        w7 = vsha512su1q_u64(vsha512su0q_u64(w7, w0), w6, vextq_u64(w3, w4, 1));
        GS_SHA512_STEP(w7, 31, cd, ef, gh, ab)
        w0 = vsha512su1q_u64(vsha512su0q_u64(w0, w1), w7, vextq_u64(w4, w5, 1));
        GS_SHA512_STEP(w0, 32, ab, cd, ef, gh)
        w1 = vsha512su1q_u64(vsha512su0q_u64(w1, w2), w0, vextq_u64(w5, w6, 1));
        GS_SHA512_STEP(w1, 33, gh, ab, cd, ef)
        w2 = vsha512su1q_u64(vsha512su0q_u64(w2, w3), w1, vextq_u64(w6, w7, 1));
        GS_SHA512_STEP(w2, 34, ef, gh, ab, cd)
        w3 = vsha512su1q_u64(vsha512su0q_u64(w3, w4), w2, vextq_u64(w7, w0, 1));
        GS_SHA512_STEP(w3, 35, cd, ef, gh, ab)
        w4 = vsha512su1q_u64(vsha512su0q_u64(w4, w5), w3, vextq_u64(w0, w1, 1));
        GS_SHA512_STEP(w4, 36, ab, cd, ef, gh)
        w5 = vsha512su1q_u64(vsha512su0q_u64(w5, w6), w4, vextq_u64(w1, w2, 1));
        GS_SHA512_STEP(w5, 37, gh, ab, cd, ef)
        w6 = vsha512su1q_u64(vsha512su0q_u64(w6, w7), w5, vextq_u64(w2, w3, 1));
        GS_SHA512_STEP(w6, 38, ef, gh, ab, cd)
        w7 = vsha512su1q_u64(vsha512su0q_u64(w7, w0), w6, vextq_u64(w3, w4, 1));
        GS_SHA512_STEP(w7, 39, cd, ef, gh, ab)
        ab = vaddq_u64(ab, ab0), cd = vaddq_u64(cd, cd0), ef = vaddq_u64(ef, ef0), gh = vaddq_u64(gh, gh0);
    }
    vst1q_u64(h, ab);
    vst1q_u64(h + 2, cd);
    vst1q_u64(h + 4, ef);
    vst1q_u64(h + 6, gh);
}
#undef GS_SHA512_STEP
#endif

/* std's sha1_blocks, sha256_blocks and sha512_blocks: the state goes
   through a local copy, since a Goose array may lie at any address. */
static void gs_sha1_blocks(gs_u32 *st, sl_u8 p) {
    uint32_t h[5];
    int i;
    for (i = 0; i < 5; i++) h[i] = st[i];
#if GS_CRYPTO_ARM && defined(__ARM_FEATURE_SHA2)
    gs_sha1_arm(h, p.data, p.len);
#else
    gs_sha1_soft(h, p.data, p.len);
#endif
    for (i = 0; i < 5; i++) st[i] = h[i];
}
static void gs_sha256_blocks(gs_u32 *st, sl_u8 p) {
    uint32_t h[8];
    int i;
    for (i = 0; i < 8; i++) h[i] = st[i];
#if GS_CRYPTO_ARM && defined(__ARM_FEATURE_SHA2)
    gs_sha256_arm(h, p.data, p.len);
#else
    gs_sha256_soft(h, p.data, p.len);
#endif
    for (i = 0; i < 8; i++) st[i] = h[i];
}
static void gs_sha512_blocks(gs_u64 *st, sl_u8 p) {
    uint64_t h[8];
    int i;
    for (i = 0; i < 8; i++) h[i] = st[i];
#if GS_CRYPTO_ARM && defined(__ARM_FEATURE_SHA512)
    gs_sha512_arm(h, p.data, p.len);
#else
    gs_sha512_soft(h, p.data, p.len);
#endif
    for (i = 0; i < 8; i++) st[i] = h[i];
}

/* ---------------------------------------------------------------------
   AES-GCM (NIST SP 800-38D): std's ghash_key, ghash_blocks and
   aes_gcm_blocks. A GHASH value is the 128-bit integer whose big-endian
   bytes are its block, as two u64 halves, the low one first. The hash
   key's powers H^1 to H^8 (std's GhashKey) are, for power p, hp[3 p] and
   hp[3 p + 1] the halves of H^p and hp[3 p + 2] their XOR, the operands
   of Karatsuba's three carry-less products.

   aes_gcm_blocks encrypts or decrypts whole blocks in counter mode and
   folds the ciphertext into the hash in one pass ("stitched"): a pass
   puts six counter blocks through the AES rounds (eight on arm64) and
   multiplies as many ciphertext blocks by powers of H between them, so
   that the AES unit and the carry-less multiplier work at once rather
   than in turn (two passes over the data cost the sum of their times; one
   costs about the larger), the products of a pass sharing one reduction.
   Encryption hashes what it wrote, a chunk behind; decryption what it
   reads, before it overwrites it. The counter is the counter block's last
   four bytes, big-endian, and wraps alone (GCM's inc32).

   The kernels need the AES and carry-less multiply instructions, and on
   x86-64 SSE4.1, which every CPU with AES-NI has. GCC and clang build
   them for those by a target attribute, and once more with AVX's
   three-operand forms, which save the register copies; MSVC compiles the
   intrinsics in any function. Without the instructions, and under TinyCC,
   the same is done a block at a time by the rounds and products above,
   which are then the portable ones: constant time, and slow. The kernels
   clear the registers they used as they return (GS_ZERO_REGS, where the
   compiler has zero_call_used_regs), which held the key schedule and the
   powers of H. */

#if defined(__has_attribute) && !defined(__TINYC__)
#if __has_attribute(zero_call_used_regs)
#define GS_ZERO_REGS __attribute__((zero_call_used_regs("used")))
#endif
#endif
#ifndef GS_ZERO_REGS
#define GS_ZERO_REGS
#endif

#if defined(_MSC_VER) && !defined(__clang__)
#define GS_GCM_BSWAP32(x) _byteswap_ulong(x)
#else
#define GS_GCM_BSWAP32(x) __builtin_bswap32(x)
#endif

static uint64_t gs_gcm_be64(const uint8_t *p) {
    uint64_t r = 0;
    int i;
    for (i = 0; i < 8; i++) r = r << 8 | p[i];
    return r;
}
static void gs_gcm_put_be64(uint8_t *p, uint64_t x) {
    int i;
    for (i = 0; i < 8; i++) p[i] = (uint8_t)(x >> (56 - 8 * i));
}

/* The reduction of a 256-bit carry-less product v3:v2:v1:v0: the products
   are of the operands as integers, so GCM's reflected bit order costs a
   shift by one first, and then x^128 = x^7 + x^2 + x + 1 folds the low half
   into the high. (r1, r0) is the result. */
static GS_INLINE void gs_ghash_reduce(uint64_t v0, uint64_t v1, uint64_t v2, uint64_t v3,
                                      uint64_t *r1, uint64_t *r0) {
    v3 = (v3 << 1) | (v2 >> 63);
    v2 = (v2 << 1) | (v1 >> 63);
    v1 = (v1 << 1) | (v0 >> 63);
    v0 = v0 << 1;
    v2 ^= v0 ^ (v0 >> 1) ^ (v0 >> 2) ^ (v0 >> 7);
    v1 ^= (v0 << 63) ^ (v0 << 62) ^ (v0 << 57);
    v3 ^= v1 ^ (v1 >> 1) ^ (v1 >> 2) ^ (v1 >> 7);
    v2 ^= (v1 << 63) ^ (v1 << 62) ^ (v1 << 57);
    *r1 = v3;
    *r0 = v2;
}

/* y = y * b in GF(2^128), GCM's bit order: Karatsuba's three carry-less
   products, then the reduction. hb holds b's halves and their XOR. */
static void gs_ghash_mul(uint64_t *y1, uint64_t *y0, const gs_u64 *hb) {
    uint64_t lh, hh, mh;
    uint64_t ll = gs_clmul(*y0, hb[0], &lh);
    uint64_t hl = gs_clmul(*y1, hb[1], &hh);
    uint64_t ml = gs_clmul(*y0 ^ *y1, hb[2], &mh);
    uint64_t m0 = ml ^ ll ^ hl, m1 = mh ^ lh ^ hh;
    gs_ghash_reduce(ll, lh ^ m0, hl ^ m1, hh, y1, y0);
}

/* std's ghash_key: H^1 to H^8 of the hash key h (16 bytes) into hp. */
static void gs_ghash_key(gs_u64 *hp, const uint8_t *h) {
    uint64_t y1 = gs_gcm_be64(h), y0 = gs_gcm_be64(h + 8);
    int p;
    hp[0] = y0;
    hp[1] = y1;
    hp[2] = y0 ^ y1;
    for (p = 1; p < 8; p++) {
        gs_ghash_mul(&y1, &y0, hp);
        hp[3 * p] = y0;
        hp[3 * p + 1] = y1;
        hp[3 * p + 2] = y0 ^ y1;
    }
}

/* A block at a time, on the functions above: where the kernels are not. */
static void gs_ghash_blocks_1(const gs_u64 *hp, gs_u64 *y, const uint8_t *p, int64_t nb) {
    uint64_t y1 = y[1], y0 = y[0];
    for (; nb > 0; nb--, p += 16) {
        y1 ^= gs_gcm_be64(p);
        y0 ^= gs_gcm_be64(p + 8);
        gs_ghash_mul(&y1, &y0, hp);
    }
    y[0] = y0;
    y[1] = y1;
}
static void gs_gcm_blocks_1(const gs_u64 *rk, int64_t rounds, const gs_u64 *hp, uint8_t *ctr, gs_u64 *y,
                            uint8_t *p, int64_t nb, int64_t decrypt) {
    uint32_t c = (uint32_t)ctr[12] << 24 | (uint32_t)ctr[13] << 16 | (uint32_t)ctr[14] << 8 | ctr[15];
    uint64_t y1 = y[1], y0 = y[0];
    int64_t i, r;
    for (i = 0; i < nb; i++, p += 16, c++) {
        uint8_t cb[16];
        gs_u64 x[2], d[2];
        memcpy(cb, ctr, 12);
        cb[12] = (uint8_t)(c >> 24); cb[13] = (uint8_t)(c >> 16);
        cb[14] = (uint8_t)(c >> 8); cb[15] = (uint8_t)c;
        gs_load_block(cb, x);
        gs_xor_block(x, rk);
        for (r = 1; r < rounds; r++) gs_aes_enc(x, rk + 2 * r);
        gs_aes_enc_last(x, rk + 2 * rounds);
        if (decrypt) {
            y1 ^= gs_gcm_be64(p);
            y0 ^= gs_gcm_be64(p + 8);
            gs_ghash_mul(&y1, &y0, hp);
        }
        gs_load_block(p, d);
        gs_xor_block(d, x);
        gs_store_block(p, d);
        if (!decrypt) {
            y1 ^= gs_gcm_be64(p);
            y0 ^= gs_gcm_be64(p + 8);
            gs_ghash_mul(&y1, &y0, hp);
        }
    }
    y[0] = y0;
    y[1] = y1;
    ctr[12] = (uint8_t)(c >> 24); ctr[13] = (uint8_t)(c >> 16);
    ctr[14] = (uint8_t)(c >> 8); ctr[15] = (uint8_t)c;
}

#if GS_CRYPTO_X86
#if defined(__GNUC__) || defined(__clang__)
#include <immintrin.h>
#endif

/* A block's bytes as the 128-bit integer they are big-endian: lane 0 the
   low half (bytes 8-15), lane 1 the high (bytes 0-7). */
#define GS_GCM_X_BSWAP(v) _mm_shuffle_epi8((v), bswap_mask)
#define GS_GCM_X_LD(p) _mm_loadu_si128((const __m128i *)(const void *)(p))
#define GS_GCM_X_ST(p, v) _mm_storeu_si128((__m128i *)(void *)(p), (v))

/* lo, hi, mid += the block at s (^ y for the first) times power p (pw[p]
   and its halves' XOR kw[p]: the kernel's own form of hp, below). */
#define GS_GCM_X_ACC(s, p)                                                           \
    do {                                                                              \
        __m128i a_ = GS_GCM_X_BSWAP(GS_GCM_X_LD(s));                                  \
        __m128i t_;                                                                   \
        if ((p) == 5) a_ = _mm_xor_si128(a_, yv);                                     \
        t_ = _mm_xor_si128(a_, _mm_shuffle_epi32(a_, 0x4e));                          \
        lo = _mm_xor_si128(lo, _mm_clmulepi64_si128(a_, pw[p], 0x00));                \
        hi = _mm_xor_si128(hi, _mm_clmulepi64_si128(a_, pw[p], 0x11));                \
        mid = _mm_xor_si128(mid, _mm_clmulepi64_si128(t_, kw[p], 0x00));              \
    } while (0)

/* GS_GCM_X_ACC for a power chosen at run time, y XORed into the first. */
#define GS_GCM_X_ACCK(s, p, first)                                                   \
    do {                                                                              \
        __m128i a_ = GS_GCM_X_BSWAP(GS_GCM_X_LD(s));                                  \
        __m128i t_;                                                                   \
        if (first) a_ = _mm_xor_si128(a_, yv);                                        \
        t_ = _mm_xor_si128(a_, _mm_shuffle_epi32(a_, 0x4e));                          \
        lo = _mm_xor_si128(lo, _mm_clmulepi64_si128(a_, pw[p], 0x00));                \
        hi = _mm_xor_si128(hi, _mm_clmulepi64_si128(a_, pw[p], 0x11));                \
        mid = _mm_xor_si128(mid, _mm_clmulepi64_si128(t_, kw[p], 0x00));              \
    } while (0)

#define GS_GCM_X_ROUND(r)                                                            \
    do {                                                                              \
        __m128i k_ = GS_GCM_X_LD(rk + 2 * (r));                                       \
        x0 = _mm_aesenc_si128(x0, k_); x1 = _mm_aesenc_si128(x1, k_);                 \
        x2 = _mm_aesenc_si128(x2, k_); x3 = _mm_aesenc_si128(x3, k_);                 \
        x4 = _mm_aesenc_si128(x4, k_); x5 = _mm_aesenc_si128(x5, k_);                 \
    } while (0)

/* Counter block n of the chunk, its key XORed in. While the counter's last
   byte does not wrap within the chunk (fast), the block is cv (the chunk's
   first) plus n in that byte, an addition to the top byte of lane 3;
   otherwise the counter is put in whole. */
#define GS_GCM_X_CTR(n)                                                              \
    _mm_xor_si128(fast ? _mm_add_epi32(cv, _mm_set_epi32((n) << 24, 0, 0, 0))         \
                       : _mm_insert_epi32(base, (int)GS_GCM_BSWAP32(b + (n)), 3), k0)

#define GS_GCM_X_OUT(d, n, x)                                                        \
    GS_GCM_X_ST((d) + 16 * (n), _mm_xor_si128(GS_GCM_X_LD((d) + 16 * (n)), _mm_aesenclast_si128((x), klast)))

/* The reduction of lo, hi, mid into the new y. The powers are in
   POLYVAL's domain (each H^k times x: see GS_GCM_X_POWERS), so the
   product needs no shift by one and its reduction is POLYVAL's (RFC
   8452): two carry-less products by the polynomial's top half, each
   folding 64 bits. */
#define GS_GCM_X_FOLD()                                                              \
    do {                                                                              \
        __m128i m_ = _mm_xor_si128(mid, _mm_xor_si128(lo, hi));                       \
        __m128i l_ = _mm_xor_si128(lo, _mm_slli_si128(m_, 8));                        \
        __m128i h_ = _mm_xor_si128(hi, _mm_srli_si128(m_, 8));                        \
        l_ = _mm_xor_si128(_mm_clmulepi64_si128(l_, poly, 0x10), _mm_shuffle_epi32(l_, 0x4e)); \
        l_ = _mm_xor_si128(_mm_clmulepi64_si128(l_, poly, 0x10), _mm_shuffle_epi32(l_, 0x4e)); \
        yv = _mm_xor_si128(h_, l_);                                                   \
    } while (0)

/* One chunk of six blocks: encrypt the six at d, hashing the six at s,
   interleaved: rounds 1 to 6 each carry one block's products. Six, not
   eight as on arm64: x86 has 16 vector registers, and eight blocks with
   the hash's accumulators spill. Six still cover AESENC's latency. */
#define GS_GCM_X_CHUNK(d, s)                                                         \
    do {                                                                              \
        __m128i x0, x1, x2, x3, x4, x5, lo, hi, mid;                                  \
        uint32_t b = c;                                                               \
        int fast = (c & 255) <= 250;                                                  \
        if (!fast) cv = _mm_insert_epi32(base, (int)GS_GCM_BSWAP32(c), 3);            \
        lo = hi = mid = _mm_setzero_si128();                                          \
        x0 = GS_GCM_X_CTR(0); x1 = GS_GCM_X_CTR(1); x2 = GS_GCM_X_CTR(2);             \
        x3 = GS_GCM_X_CTR(3); x4 = GS_GCM_X_CTR(4); x5 = GS_GCM_X_CTR(5);             \
        GS_GCM_X_ROUND(1); GS_GCM_X_ACC((s) + 0, 5);                                  \
        GS_GCM_X_ROUND(2); GS_GCM_X_ACC((s) + 16, 4);                                 \
        GS_GCM_X_ROUND(3); GS_GCM_X_ACC((s) + 32, 3);                                 \
        GS_GCM_X_ROUND(4); GS_GCM_X_ACC((s) + 48, 2);                                 \
        GS_GCM_X_ROUND(5); GS_GCM_X_ACC((s) + 64, 1);                                 \
        GS_GCM_X_ROUND(6); GS_GCM_X_ACC((s) + 80, 0);                                 \
        GS_GCM_X_ROUND(7); GS_GCM_X_ROUND(8); GS_GCM_X_ROUND(9);                      \
        if (rounds > 10) { GS_GCM_X_ROUND(10); GS_GCM_X_ROUND(11); }                  \
        if (rounds > 12) { GS_GCM_X_ROUND(12); GS_GCM_X_ROUND(13); }                  \
        GS_GCM_X_FOLD();                                                              \
        GS_GCM_X_OUT(d, 0, x0); GS_GCM_X_OUT(d, 1, x1); GS_GCM_X_OUT(d, 2, x2);       \
        GS_GCM_X_OUT(d, 3, x3); GS_GCM_X_OUT(d, 4, x4); GS_GCM_X_OUT(d, 5, x5);       \
        c += 6;                                                                       \
        cv = fast && (c & 255) >= 6 ? _mm_add_epi32(cv, _mm_set_epi32(6 << 24, 0, 0, 0)) \
                                    : _mm_insert_epi32(base, (int)GS_GCM_BSWAP32(c), 3); \
    } while (0)

#define GS_GCM_X_ENC_ONLY(d)                                                         \
    do {                                                                              \
        __m128i x0, x1, x2, x3, x4, x5;                                               \
        uint32_t b = c;                                                               \
        int fast = (c & 255) <= 250;                                                  \
        x0 = GS_GCM_X_CTR(0); x1 = GS_GCM_X_CTR(1); x2 = GS_GCM_X_CTR(2);             \
        x3 = GS_GCM_X_CTR(3); x4 = GS_GCM_X_CTR(4); x5 = GS_GCM_X_CTR(5);             \
        GS_GCM_X_ROUND(1); GS_GCM_X_ROUND(2); GS_GCM_X_ROUND(3); GS_GCM_X_ROUND(4);   \
        GS_GCM_X_ROUND(5); GS_GCM_X_ROUND(6); GS_GCM_X_ROUND(7); GS_GCM_X_ROUND(8);   \
        GS_GCM_X_ROUND(9);                                                            \
        if (rounds > 10) { GS_GCM_X_ROUND(10); GS_GCM_X_ROUND(11); }                  \
        if (rounds > 12) { GS_GCM_X_ROUND(12); GS_GCM_X_ROUND(13); }                  \
        GS_GCM_X_OUT(d, 0, x0); GS_GCM_X_OUT(d, 1, x1); GS_GCM_X_OUT(d, 2, x2);       \
        GS_GCM_X_OUT(d, 3, x3); GS_GCM_X_OUT(d, 4, x4); GS_GCM_X_OUT(d, 5, x5);       \
        c += 6;                                                                       \
        cv = fast && (c & 255) >= 6 ? _mm_add_epi32(cv, _mm_set_epi32(6 << 24, 0, 0, 0)) \
                                    : _mm_insert_epi32(base, (int)GS_GCM_BSWAP32(c), 3); \
    } while (0)

#define GS_GCM_X_HASH_ONLY(s)                                                        \
    do {                                                                              \
        __m128i lo, hi, mid;                                                          \
        lo = hi = mid = _mm_setzero_si128();                                          \
        GS_GCM_X_ACC((s) + 0, 5); GS_GCM_X_ACC((s) + 16, 4); GS_GCM_X_ACC((s) + 32, 3); \
        GS_GCM_X_ACC((s) + 48, 2); GS_GCM_X_ACC((s) + 64, 1); GS_GCM_X_ACC((s) + 80, 0); \
        GS_GCM_X_FOLD();                                                              \
    } while (0)

/* The last k (1 to 5) whole blocks, as a short chunk: their counter
   blocks through the rounds side by side, and their hash against H^k down
   to H^1 with one fold (the input for decryption, the output for
   encryption). */
#define GS_GCM_X_REM(d, k)                                                           \
    do {                                                                              \
        __m128i xr[5], lo, hi, mid;                                                   \
        int64_t j_, r_;                                                               \
        lo = hi = mid = _mm_setzero_si128();                                          \
        for (j_ = 0; j_ < (k); j_++)                                                  \
            xr[j_] = _mm_xor_si128(_mm_insert_epi32(base, (int)GS_GCM_BSWAP32(c + (uint32_t)j_), 3), k0); \
        if (decrypt) for (j_ = 0; j_ < (k); j_++) GS_GCM_X_ACCK((d) + 16 * j_, (k) - 1 - j_, j_ == 0); \
        for (r_ = 1; r_ < rounds; r_++) {                                             \
            __m128i k_ = GS_GCM_X_LD(rk + 2 * r_);                                    \
            for (j_ = 0; j_ < (k); j_++) xr[j_] = _mm_aesenc_si128(xr[j_], k_);       \
        }                                                                             \
        for (j_ = 0; j_ < (k); j_++)                                                  \
            GS_GCM_X_ST((d) + 16 * j_, _mm_xor_si128(GS_GCM_X_LD((d) + 16 * j_), _mm_aesenclast_si128(xr[j_], klast))); \
        if (!decrypt) for (j_ = 0; j_ < (k); j_++) GS_GCM_X_ACCK((d) + 16 * j_, (k) - 1 - j_, j_ == 0); \
        GS_GCM_X_FOLD();                                                              \
        c += (uint32_t)(k);                                                           \
    } while (0)

/* y into yv, and the powers H^1 to H^6 times x (POLYVAL's mulX: a shift
   left by one, the polynomial XORed in when a bit carries out) with their
   halves' XOR for Karatsuba's middle product. */
#define GS_GCM_X_POWERS                                                              \
    const __m128i bswap_mask = _mm_set_epi8(0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15); \
    const __m128i poly = _mm_set_epi64x((long long)0xc200000000000000ULL, 1);          \
    __m128i yv = _mm_set_epi64x((long long)y[1], (long long)y[0]);                    \
    __m128i pw[6], kw[6];                                                             \
    int64_t i;                                                                        \
    for (i = 0; i < 6; i++) {                                                         \
        uint64_t h0 = hp[3 * i], h1 = hp[3 * i + 1], m = 0 - (h1 >> 63);              \
        uint64_t s0 = (h0 << 1) ^ (m & 1), s1 = ((h1 << 1) | (h0 >> 63)) ^ (m & 0xc200000000000000ULL); \
        pw[i] = _mm_set_epi64x((long long)s1, (long long)s0);                         \
        kw[i] = _mm_cvtsi64_si128((long long)(s0 ^ s1));                              \
    }

/* The whole run, for one instruction set (the body is the same for the AVX
   build, whose three-operand forms save the register copies). */
#define GS_GCM_X_BODY                                                                \
    GS_GCM_X_POWERS                                                                   \
    uint32_t c = (uint32_t)ctr[12] << 24 | (uint32_t)ctr[13] << 16 | (uint32_t)ctr[14] << 8 | ctr[15]; \
    int64_t n6 = nb / 6;                                                              \
    __m128i base = GS_GCM_X_LD(ctr);                                                  \
    __m128i k0 = GS_GCM_X_LD(rk);                                                     \
    __m128i klast = GS_GCM_X_LD(rk + 2 * rounds);                                     \
    __m128i cv = _mm_insert_epi32(base, (int)GS_GCM_BSWAP32(c), 3);                   \
    if (decrypt) {                                                                    \
        for (i = 0; i < n6; i++) GS_GCM_X_CHUNK(p + 96 * i, p + 96 * i);              \
    } else if (n6 > 0) {                                                              \
        GS_GCM_X_ENC_ONLY(p);                                                         \
        for (i = 1; i < n6; i++) GS_GCM_X_CHUNK(p + 96 * i, p + 96 * (i - 1));        \
        GS_GCM_X_HASH_ONLY(p + 96 * (n6 - 1));                                        \
    }                                                                                 \
    if (nb % 6) GS_GCM_X_REM(p + 96 * n6, nb % 6);                                    \
    y[0] = (uint64_t)_mm_cvtsi128_si64(yv);                                           \
    y[1] = (uint64_t)_mm_extract_epi64(yv, 1);                                        \
    ctr[12] = (uint8_t)(c >> 24); ctr[13] = (uint8_t)(c >> 16);                       \
    ctr[14] = (uint8_t)(c >> 8); ctr[15] = (uint8_t)c;

/* The hash alone, six blocks to a fold, then the last few as one. */
#define GS_GHASH_X_BODY                                                              \
    GS_GCM_X_POWERS                                                                   \
    int64_t n6 = nb / 6;                                                              \
    for (i = 0; i < n6; i++) GS_GCM_X_HASH_ONLY(p + 96 * i);                          \
    if (nb % 6) {                                                                     \
        __m128i lo, hi, mid;                                                          \
        int64_t j_, k_ = nb % 6;                                                      \
        lo = hi = mid = _mm_setzero_si128();                                          \
        for (j_ = 0; j_ < k_; j_++) GS_GCM_X_ACCK(p + 96 * n6 + 16 * j_, k_ - 1 - j_, j_ == 0); \
        GS_GCM_X_FOLD();                                                              \
    }                                                                                 \
    y[0] = (uint64_t)_mm_cvtsi128_si64(yv);                                           \
    y[1] = (uint64_t)_mm_extract_epi64(yv, 1);

#if defined(__GNUC__) || defined(__clang__)
#define GS_GCM_SSE __attribute__((target("sse4.1,aes,pclmul")))
static __attribute__((target("avx,aes,pclmul"))) GS_NOINLINE GS_ZERO_REGS void
gs_gcm_blocks6_avx(const gs_u64 *rk, int64_t rounds, const gs_u64 *hp, uint8_t *ctr, gs_u64 *y, uint8_t *p,
                   int64_t nb, int64_t decrypt) {
    GS_GCM_X_BODY
}
#else
#define GS_GCM_SSE
#endif
static GS_GCM_SSE GS_NOINLINE GS_ZERO_REGS void gs_gcm_blocks6_sse(const gs_u64 *rk, int64_t rounds, const gs_u64 *hp,
                                                                  uint8_t *ctr, gs_u64 *y, uint8_t *p, int64_t nb,
                                                                  int64_t decrypt) {
    GS_GCM_X_BODY
}
static GS_GCM_SSE GS_NOINLINE GS_ZERO_REGS void gs_ghash6_sse(const gs_u64 *hp, gs_u64 *y, const uint8_t *p,
                                                             int64_t nb) {
    GS_GHASH_X_BODY
}
#undef GS_GCM_SSE
#undef GS_GHASH_X_BODY
#undef GS_GCM_X_BODY
#undef GS_GCM_X_POWERS
#undef GS_GCM_X_REM
#undef GS_GCM_X_HASH_ONLY
#undef GS_GCM_X_ENC_ONLY
#undef GS_GCM_X_CHUNK
#undef GS_GCM_X_FOLD
#undef GS_GCM_X_OUT
#undef GS_GCM_X_CTR
#undef GS_GCM_X_ROUND
#undef GS_GCM_X_ACCK
#undef GS_GCM_X_ACC
#undef GS_GCM_X_ST
#undef GS_GCM_X_LD
#undef GS_GCM_X_BSWAP
#endif

#if GS_CRYPTO_ARM
/* Lane 0 the low half of the block as a big-endian integer, lane 1 the
   high, as on x86: each 8-byte half reversed, then the halves swapped. */
static GS_INLINE uint64x2_t gs_gcm_a_bswap(uint8x16_t v) {
    uint64x2_t r = vreinterpretq_u64_u8(vrev64q_u8(v));
    return vextq_u64(r, r, 1);
}

#define GS_GCM_A_ACC(s, p)                                                           \
    do {                                                                              \
        uint64x2_t a_ = gs_gcm_a_bswap(vld1q_u8(s));                                  \
        uint64x2_t h_ = vld1q_u64(hp + 3 * (p));                                      \
        uint64x2_t t_;                                                                \
        if ((p) == 7) a_ = veorq_u64(a_, yv);                                         \
        t_ = veorq_u64(a_, vextq_u64(a_, a_, 1));                                     \
        lo = veorq_u64(lo, vreinterpretq_u64_p128(vmull_p64((poly64_t)vgetq_lane_u64(a_, 0), \
                                                            (poly64_t)vgetq_lane_u64(h_, 0)))); \
        hi = veorq_u64(hi, vreinterpretq_u64_p128(vmull_high_p64(vreinterpretq_p64_u64(a_), \
                                                                 vreinterpretq_p64_u64(h_)))); \
        mid = veorq_u64(mid, vreinterpretq_u64_p128(vmull_p64((poly64_t)vgetq_lane_u64(t_, 0), \
                                                              (poly64_t)hp[3 * (p) + 2]))); \
    } while (0)

/* GS_GCM_A_ACC for a power chosen at run time, y XORed into the first. */
#define GS_GCM_A_ACCK(s, p, first)                                                   \
    do {                                                                              \
        uint64x2_t a_ = gs_gcm_a_bswap(vld1q_u8(s));                                  \
        uint64x2_t h_ = vld1q_u64(hp + 3 * (p));                                      \
        uint64x2_t t_;                                                                \
        if (first) a_ = veorq_u64(a_, yv);                                            \
        t_ = veorq_u64(a_, vextq_u64(a_, a_, 1));                                     \
        lo = veorq_u64(lo, vreinterpretq_u64_p128(vmull_p64((poly64_t)vgetq_lane_u64(a_, 0), \
                                                            (poly64_t)vgetq_lane_u64(h_, 0)))); \
        hi = veorq_u64(hi, vreinterpretq_u64_p128(vmull_high_p64(vreinterpretq_p64_u64(a_), \
                                                                 vreinterpretq_p64_u64(h_)))); \
        mid = veorq_u64(mid, vreinterpretq_u64_p128(vmull_p64((poly64_t)vgetq_lane_u64(t_, 0), \
                                                              (poly64_t)hp[3 * (p) + 2]))); \
    } while (0)

/* AESE XORs the key in first: x86's round r is AESE with key r - 1, then
   AESMC; the last is AESE with the second-to-last key, then the XOR. */
#define GS_GCM_A_ROUND(r)                                                            \
    do {                                                                              \
        uint8x16_t k_ = vld1q_u8((const uint8_t *)(rk + 2 * (r)));                    \
        x0 = vaesmcq_u8(vaeseq_u8(x0, k_)); x1 = vaesmcq_u8(vaeseq_u8(x1, k_));       \
        x2 = vaesmcq_u8(vaeseq_u8(x2, k_)); x3 = vaesmcq_u8(vaeseq_u8(x3, k_));       \
        x4 = vaesmcq_u8(vaeseq_u8(x4, k_)); x5 = vaesmcq_u8(vaeseq_u8(x5, k_));       \
        x6 = vaesmcq_u8(vaeseq_u8(x6, k_)); x7 = vaesmcq_u8(vaeseq_u8(x7, k_));       \
    } while (0)

#define GS_GCM_A_CTR(n) vreinterpretq_u8_u32(vsetq_lane_u32(GS_GCM_BSWAP32(b + (n)), base, 3))

#define GS_GCM_A_OUT(d, n, x)                                                        \
    vst1q_u8((d) + 16 * (n), veorq_u8(vld1q_u8((d) + 16 * (n)), veorq_u8(vaeseq_u8((x), kpen), klast)))

/* The reduction of lo, hi, mid into the new y, as gs_ghash_reduce: the
   256-bit product shifted by one for GCM's bit order, then folded. */
#define GS_GCM_A_FOLD()                                                              \
    do {                                                                              \
        uint64x2_t z_ = vdupq_n_u64(0);                                               \
        uint64x2_t m_ = veorq_u64(mid, veorq_u64(lo, hi));                            \
        uint64x2_t l_ = veorq_u64(lo, vextq_u64(z_, m_, 1));                          \
        uint64x2_t h_ = veorq_u64(hi, vextq_u64(m_, z_, 1));                          \
        uint64x2_t cl_ = vshrq_n_u64(l_, 63), ch_ = vshrq_n_u64(h_, 63);              \
        uint64x2_t x_, b_, g_;                                                        \
        l_ = vorrq_u64(vshlq_n_u64(l_, 1), vextq_u64(z_, cl_, 1));                    \
        h_ = vorrq_u64(vorrq_u64(vshlq_n_u64(h_, 1), vextq_u64(z_, ch_, 1)), vextq_u64(cl_, z_, 1)); \
        x_ = veorq_u64(veorq_u64(vshlq_n_u64(l_, 63), vshlq_n_u64(l_, 62)), vshlq_n_u64(l_, 57)); \
        b_ = veorq_u64(l_, vextq_u64(z_, x_, 1));                                     \
        g_ = veorq_u64(veorq_u64(b_, vshrq_n_u64(b_, 1)), veorq_u64(vshrq_n_u64(b_, 2), vshrq_n_u64(b_, 7))); \
        yv = veorq_u64(veorq_u64(h_, g_), vextq_u64(x_, z_, 1));                      \
    } while (0)

#define GS_GCM_A_CTR8()                                                              \
    x0 = GS_GCM_A_CTR(0); x1 = GS_GCM_A_CTR(1); x2 = GS_GCM_A_CTR(2); x3 = GS_GCM_A_CTR(3); \
    x4 = GS_GCM_A_CTR(4); x5 = GS_GCM_A_CTR(5); x6 = GS_GCM_A_CTR(6); x7 = GS_GCM_A_CTR(7)

#define GS_GCM_A_TAIL(d)                                                             \
    if (rounds > 10) { GS_GCM_A_ROUND(9); GS_GCM_A_ROUND(10); }                       \
    if (rounds > 12) { GS_GCM_A_ROUND(11); GS_GCM_A_ROUND(12); }                      \
    GS_GCM_A_OUT(d, 0, x0); GS_GCM_A_OUT(d, 1, x1); GS_GCM_A_OUT(d, 2, x2); GS_GCM_A_OUT(d, 3, x3); \
    GS_GCM_A_OUT(d, 4, x4); GS_GCM_A_OUT(d, 5, x5); GS_GCM_A_OUT(d, 6, x6); GS_GCM_A_OUT(d, 7, x7); \
    c += 8

static GS_NOINLINE GS_ZERO_REGS void gs_gcm_blocks8_arm(const gs_u64 *rk, int64_t rounds, const gs_u64 *hp,
                                                       uint8_t *ctr, gs_u64 *y, uint8_t *p, int64_t nb,
                                                       int64_t decrypt) {
    int64_t n8 = nb / 8, k = nb % 8;
    uint32_t c = (uint32_t)ctr[12] << 24 | (uint32_t)ctr[13] << 16 | (uint32_t)ctr[14] << 8 | ctr[15];
    uint32x4_t base = vreinterpretq_u32_u8(vld1q_u8(ctr));
    uint8x16_t kpen = vld1q_u8((const uint8_t *)(rk + 2 * (rounds - 1)));
    uint8x16_t klast = vld1q_u8((const uint8_t *)(rk + 2 * rounds));
    uint64x2_t yv = vcombine_u64(vcreate_u64(y[0]), vcreate_u64(y[1]));
    int64_t i;
    for (i = 0; i <= n8; i++) {
        uint8_t *d = p + 128 * i;
        /* Encryption hashes the chunk before; decryption this one. */
        uint8_t *s = decrypt ? d : d - 128;
        int crypt = i < n8, hash = decrypt ? crypt : i > 0;
        uint8x16_t x0, x1, x2, x3, x4, x5, x6, x7;
        uint32_t b = c;
        if (crypt && hash) {
            uint64x2_t lo = vdupq_n_u64(0), hi = vdupq_n_u64(0), mid = vdupq_n_u64(0);
            GS_GCM_A_CTR8();
            GS_GCM_A_ROUND(0); GS_GCM_A_ACC(s + 0, 7);
            GS_GCM_A_ROUND(1); GS_GCM_A_ACC(s + 16, 6);
            GS_GCM_A_ROUND(2); GS_GCM_A_ACC(s + 32, 5);
            GS_GCM_A_ROUND(3); GS_GCM_A_ACC(s + 48, 4);
            GS_GCM_A_ROUND(4); GS_GCM_A_ACC(s + 64, 3);
            GS_GCM_A_ROUND(5); GS_GCM_A_ACC(s + 80, 2);
            GS_GCM_A_ROUND(6); GS_GCM_A_ACC(s + 96, 1);
            GS_GCM_A_ROUND(7); GS_GCM_A_ACC(s + 112, 0);
            GS_GCM_A_ROUND(8);
            GS_GCM_A_FOLD();
            GS_GCM_A_TAIL(d);
        } else if (crypt) {
            GS_GCM_A_CTR8();
            GS_GCM_A_ROUND(0); GS_GCM_A_ROUND(1); GS_GCM_A_ROUND(2); GS_GCM_A_ROUND(3);
            GS_GCM_A_ROUND(4); GS_GCM_A_ROUND(5); GS_GCM_A_ROUND(6); GS_GCM_A_ROUND(7);
            GS_GCM_A_ROUND(8);
            GS_GCM_A_TAIL(d);
        } else if (hash) {
            uint64x2_t lo = vdupq_n_u64(0), hi = vdupq_n_u64(0), mid = vdupq_n_u64(0);
            GS_GCM_A_ACC(s + 0, 7); GS_GCM_A_ACC(s + 16, 6); GS_GCM_A_ACC(s + 32, 5); GS_GCM_A_ACC(s + 48, 4);
            GS_GCM_A_ACC(s + 64, 3); GS_GCM_A_ACC(s + 80, 2); GS_GCM_A_ACC(s + 96, 1); GS_GCM_A_ACC(s + 112, 0);
            GS_GCM_A_FOLD();
        }
    }
    /* The last k (1 to 7) whole blocks, as a short chunk. */
    if (k) {
        uint8_t *d = p + 128 * n8;
        uint8x16_t xr[7];
        uint64x2_t lo = vdupq_n_u64(0), hi = vdupq_n_u64(0), mid = vdupq_n_u64(0);
        int64_t j, r;
        for (j = 0; j < k; j++) xr[j] = vreinterpretq_u8_u32(vsetq_lane_u32(GS_GCM_BSWAP32(c + (uint32_t)j), base, 3));
        if (decrypt) for (j = 0; j < k; j++) GS_GCM_A_ACCK(d + 16 * j, k - 1 - j, j == 0);
        for (r = 0; r < rounds - 1; r++) {
            uint8x16_t k_ = vld1q_u8((const uint8_t *)(rk + 2 * r));
            for (j = 0; j < k; j++) xr[j] = vaesmcq_u8(vaeseq_u8(xr[j], k_));
        }
        for (j = 0; j < k; j++) vst1q_u8(d + 16 * j, veorq_u8(vld1q_u8(d + 16 * j), veorq_u8(vaeseq_u8(xr[j], kpen), klast)));
        if (!decrypt) for (j = 0; j < k; j++) GS_GCM_A_ACCK(d + 16 * j, k - 1 - j, j == 0);
        GS_GCM_A_FOLD();
        c += (uint32_t)k;
    }
    y[0] = vgetq_lane_u64(yv, 0);
    y[1] = vgetq_lane_u64(yv, 1);
    ctr[12] = (uint8_t)(c >> 24); ctr[13] = (uint8_t)(c >> 16);
    ctr[14] = (uint8_t)(c >> 8); ctr[15] = (uint8_t)c;
}

/* The hash alone, eight blocks to a fold, then the last few as one. */
static GS_NOINLINE GS_ZERO_REGS void gs_ghash8_arm(const gs_u64 *hp, gs_u64 *y, const uint8_t *p, int64_t nb) {
    int64_t n8 = nb / 8, k = nb % 8, i, j;
    uint64x2_t yv = vcombine_u64(vcreate_u64(y[0]), vcreate_u64(y[1]));
    for (i = 0; i < n8; i++) {
        const uint8_t *s = p + 128 * i;
        uint64x2_t lo = vdupq_n_u64(0), hi = vdupq_n_u64(0), mid = vdupq_n_u64(0);
        GS_GCM_A_ACC(s + 0, 7); GS_GCM_A_ACC(s + 16, 6); GS_GCM_A_ACC(s + 32, 5); GS_GCM_A_ACC(s + 48, 4);
        GS_GCM_A_ACC(s + 64, 3); GS_GCM_A_ACC(s + 80, 2); GS_GCM_A_ACC(s + 96, 1); GS_GCM_A_ACC(s + 112, 0);
        GS_GCM_A_FOLD();
    }
    if (k) {
        const uint8_t *s = p + 128 * n8;
        uint64x2_t lo = vdupq_n_u64(0), hi = vdupq_n_u64(0), mid = vdupq_n_u64(0);
        for (j = 0; j < k; j++) GS_GCM_A_ACCK(s + 16 * j, k - 1 - j, j == 0);
        GS_GCM_A_FOLD();
    }
    y[0] = vgetq_lane_u64(yv, 0);
    y[1] = vgetq_lane_u64(yv, 1);
}
#undef GS_GCM_A_TAIL
#undef GS_GCM_A_CTR8
#undef GS_GCM_A_FOLD
#undef GS_GCM_A_OUT
#undef GS_GCM_A_CTR
#undef GS_GCM_A_ROUND
#undef GS_GCM_A_ACCK
#undef GS_GCM_A_ACC
#endif

/* std's ghash_blocks and aes_gcm_blocks: y is the GHASH value's 16-byte
   block, taken apart into the halves the kernels work on and put back. */
static void gs_ghash_blocks(const gs_u64 *hp, uint8_t *yb, sl_u8 blocks) {
    gs_u64 y[2];
    int64_t nb = blocks.len / 16;
    if (nb <= 0) return;
    y[1] = gs_gcm_be64(yb);
    y[0] = gs_gcm_be64(yb + 8);
#if GS_CRYPTO_X86
    if ((gs_cpu_crypto() & 66) == 66) gs_ghash6_sse(hp, y, blocks.data, nb);
    else gs_ghash_blocks_1(hp, y, blocks.data, nb);
#elif GS_CRYPTO_ARM
    gs_ghash8_arm(hp, y, blocks.data, nb);
#else
    gs_ghash_blocks_1(hp, y, blocks.data, nb);
#endif
    gs_gcm_put_be64(yb, y[1]);
    gs_gcm_put_be64(yb + 8, y[0]);
}

static void gs_aes_gcm_blocks(const gs_u64 *rk, int64_t rounds, const gs_u64 *hp, uint8_t *ctr, uint8_t *yb,
                              sl_u8 data, int64_t decrypt) {
    gs_u64 y[2];
    int64_t nb = data.len / 16;
    if (nb <= 0) return;
    y[1] = gs_gcm_be64(yb);
    y[0] = gs_gcm_be64(yb + 8);
#if GS_CRYPTO_X86
    if ((gs_cpu_crypto() & 67) != 67)
        gs_gcm_blocks_1(rk, rounds, hp, ctr, y, data.data, nb, decrypt);
#if defined(__GNUC__) || defined(__clang__)
    else if (gs_cpu_crypto() & 128)
        gs_gcm_blocks6_avx(rk, rounds, hp, ctr, y, data.data, nb, decrypt);
#endif
    else
        gs_gcm_blocks6_sse(rk, rounds, hp, ctr, y, data.data, nb, decrypt);
#elif GS_CRYPTO_ARM
    gs_gcm_blocks8_arm(rk, rounds, hp, ctr, y, data.data, nb, decrypt);
#else
    gs_gcm_blocks_1(rk, rounds, hp, ctr, y, data.data, nb, decrypt);
#endif
    gs_gcm_put_be64(yb, y[1]);
    gs_gcm_put_be64(yb + 8, y[0]);
}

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
