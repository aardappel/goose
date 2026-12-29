/* The lane layer a `simd for` body lowered by the compiler is written against,
   as a prototype: every operation is spelled gs_v<op>(T, U)(args), T the
   element type and U the loop's lane unit in bits (a loop of unit 32 has
   256 / 32 lanes under AVX2), so one body text serves every instruction set
   and both implementations below.

   1. clang and gcc: GCC's vector extensions. One generic definition per
      operation; a vector wider than the target's registers (8 lanes of i64
      under AVX2) is the C compiler's to split.
   2. MSVC with /arch:AVX2: intrinsics, unit 32 only, the 64-bit types as
      pairs of registers.

   A mask is a vector of signed integers of the unit's width, all ones or
   zero per lane (GS_VM32). */
#ifndef GS_SPMD_PROTO_H
#define GS_SPMD_PROTO_H
#include <stdint.h>
#include <string.h>

#define GS_CAT_(a, b) a##b
#define GS_CAT(a, b) GS_CAT_(a, b)

#if defined(__AVX512F__)
#define GS_VW32 16
#elif defined(__AVX2__)
#define GS_VW32 8
#else
#define GS_VW32 4
#endif

#define GS_REP4(x) x, x, x, x
#define GS_REP8(x) GS_REP4(x), GS_REP4(x)
#define GS_REP16(x) GS_REP8(x), GS_REP8(x)
#define GS_IOTA4 0, 1, 2, 3
#define GS_IOTA8 GS_IOTA4, 4, 5, 6, 7
#define GS_IOTA16 GS_IOTA8, 8, 9, 10, 11, 12, 13, 14, 15

#if (defined(__clang__) || defined(__GNUC__)) && !defined(__TINYC__)
#define GS_SPMD 1
#define GS_SPMD_IMPL "vector extensions"

#define GS_VDEFT(T, CT, W) \
    typedef CT gs_v##T##x##W __attribute__((vector_size(sizeof(CT) * W))); \
    typedef CT gs_vu##T##x##W __attribute__((vector_size(sizeof(CT) * W), aligned(1), may_alias));
#define GS_VDEFW(W) \
    GS_VDEFT(f32, float, W) GS_VDEFT(f64, double, W) GS_VDEFT(i32, int32_t, W) \
    GS_VDEFT(u32, uint32_t, W) GS_VDEFT(i64, int64_t, W) GS_VDEFT(u64, uint64_t, W)
GS_VDEFW(4) GS_VDEFW(8) GS_VDEFW(16)

#define GS_V32(T) GS_CAT(gs_v##T##x, GS_VW32)
#define GS_VU32(T) GS_CAT(gs_vu##T##x, GS_VW32)
#define GS_VM32 GS_V32(i32)
/* The signed integer type as wide as T. */
#define GS_VINT_f32 i32
#define GS_VINT_i32 i32
#define GS_VINT_u32 i32
#define GS_VINT_f64 i64
#define GS_VINT_i64 i64
#define GS_VINT_u64 i64
#define GS_VI32(T) GS_V32_(GS_VINT_##T)
#define GS_V32_(T) GS_V32(T)

#define GS_VOP_ADD(a, b) ((a) + (b))
#define GS_VOP_SUB(a, b) ((a) - (b))
#define GS_VOP_MUL(a, b) ((a) * (b))
#define GS_VOP_AND(a, b) ((a) & (b))
#define GS_VOP_OR(a, b) ((a) | (b))
#define gs_vadd(T, U) GS_VOP_ADD
#define gs_vsub(T, U) GS_VOP_SUB
#define gs_vmul(T, U) GS_VOP_MUL
#define gs_vand(T, U) GS_VOP_AND
#define gs_vor(T, U) GS_VOP_OR

#define gs_vsplat(T, U) GS_VSPLAT_##T##_##U
#define GS_VSPLAT_f32_32(x) ((GS_V32(f32)){ GS_CAT(GS_REP, GS_VW32)(x) })
#define GS_VSPLAT_i32_32(x) ((GS_V32(i32)){ GS_CAT(GS_REP, GS_VW32)(x) })
#define GS_VSPLAT_i64_32(x) ((GS_V32(i64)){ GS_CAT(GS_REP, GS_VW32)(x) })
#define gs_vtrue(U) GS_VSPLAT_i32_##U(-1)

/* A compare gives lanes of its operands' width: brought to the unit's. */
#define gs_vlt(T, U) GS_VLT_##U
#define gs_vle(T, U) GS_VLE_##U
#define GS_VLT_32(a, b) __builtin_convertvector((a) < (b), GS_VM32)
#define GS_VLE_32(a, b) __builtin_convertvector((a) <= (b), GS_VM32)

/* a where the mask is set, b elsewhere: the mask at T's width, then bits. */
#define gs_vsel(T, U) GS_VSEL_##T##_##U
#define GS_VSELX(VT, VI, m, a, b) \
    ((VT)(((VI)(a) & __builtin_convertvector((m), VI)) | ((VI)(b) & ~__builtin_convertvector((m), VI))))
#define GS_VSEL_f32_32(m, a, b) GS_VSELX(GS_V32(f32), GS_V32(i32), m, a, b)
#define GS_VSEL_i32_32(m, a, b) GS_VSELX(GS_V32(i32), GS_V32(i32), m, a, b)
#define GS_VSEL_i64_32(m, a, b) GS_VSELX(GS_V32(i64), GS_V32(i64), m, a, b)

#if defined(__clang__)
#define GS_VANYX(m) (__builtin_reduce_or(m) != 0)
#else
#define GS_VANYX(m) \
    (__extension__({ __typeof__(m) m_ = (m); int r_ = 0; \
        for (unsigned l_ = 0; l_ < sizeof(m_) / sizeof(m_[0]); l_++) r_ |= m_[l_] != 0; r_; }))
#endif
#define gs_vany(U) GS_VANYX

#define gs_vload(T, U) GS_VLOAD_##T##_##U
#define gs_vstore(T, U) GS_VSTORE_##T##_##U
#define GS_VLOAD_f32_32(p) (*(const GS_VU32(f32) *)(const void *)(p))
#define GS_VSTORE_f32_32(p, v) ((void)(*(GS_VU32(f32) *)(void *)(p) = (v)))
#define GS_VSTORE_i32_32(p, v) ((void)(*(GS_VU32(i32) *)(void *)(p) = (v)))
#define GS_VSTORE_i64_32(p, v) ((void)(*(GS_VU32(i64) *)(void *)(p) = (v)))

/* (f32)(i + lane), as the scalar conversion of each lane's i64 rounds it:
   through i32 where the lanes fit one, which converts the same value. */
#define gs_vlin_f32(U) GS_VLIN_F32_##U
#define GS_VLIN_F32_32(i) \
    (__extension__({ int64_t i_ = (i); GS_V32(f32) r_; \
        if (i_ >= -2147483647 - 1 && i_ + GS_VW32 <= 2147483647) \
            r_ = __builtin_convertvector((GS_V32(i32)){ GS_CAT(GS_REP, GS_VW32)((int32_t)i_) } + \
                                         (GS_V32(i32)){ GS_CAT(GS_IOTA, GS_VW32) }, GS_V32(f32)); \
        else for (int l_ = 0; l_ < GS_VW32; l_++) r_[l_] = (float)(i_ + l_); \
        r_; }))

#elif defined(_MSC_VER) && defined(__AVX2__) && !defined(__AVX512F__)
#define GS_SPMD 1
#define GS_SPMD_IMPL "AVX2 intrinsics"
#include <immintrin.h>

typedef __m256 gs_vf32x8;
typedef __m256i gs_vi32x8;
typedef struct { __m256i a, b; } gs_vi64x8;
#define GS_V32(T) GS_CAT(gs_v##T##x, GS_VW32)
#define GS_VM32 gs_vi32x8

static __forceinline gs_vi64x8 gs_v64(__m256i a, __m256i b) { gs_vi64x8 r; r.a = a; r.b = b; return r; }
/* A mask at 64-bit lanes from the unit's, and back. */
static __forceinline gs_vi64x8 gs_vwiden(__m256i m) {
    return gs_v64(_mm256_cvtepi32_epi64(_mm256_castsi256_si128(m)),
                  _mm256_cvtepi32_epi64(_mm256_extracti128_si256(m, 1)));
}
static __forceinline __m256i gs_vnarrow(gs_vi64x8 m) {
    const __m256i idx = _mm256_setr_epi32(0, 2, 4, 6, 0, 2, 4, 6);
    __m128i lo = _mm256_castsi256_si128(_mm256_permutevar8x32_epi32(m.a, idx));
    __m128i hi = _mm256_castsi256_si128(_mm256_permutevar8x32_epi32(m.b, idx));
    return _mm256_inserti128_si256(_mm256_castsi128_si256(lo), hi, 1);
}

#define gs_vadd(T, U) GS_VADD_##T##_##U
#define gs_vsub(T, U) GS_VSUB_##T##_##U
#define gs_vmul(T, U) GS_VMUL_##T##_##U
#define gs_vand(T, U) _mm256_and_si256
#define gs_vor(T, U) _mm256_or_si256
#define GS_VADD_f32_32 _mm256_add_ps
#define GS_VSUB_f32_32 _mm256_sub_ps
#define GS_VMUL_f32_32 _mm256_mul_ps
#define GS_VADD_i32_32 _mm256_add_epi32
static __forceinline gs_vi64x8 GS_VADD_i64_32(gs_vi64x8 x, gs_vi64x8 y) {
    return gs_v64(_mm256_add_epi64(x.a, y.a), _mm256_add_epi64(x.b, y.b));
}

#define gs_vsplat(T, U) GS_VSPLAT_##T##_##U
#define GS_VSPLAT_f32_32 _mm256_set1_ps
#define GS_VSPLAT_i32_32 _mm256_set1_epi32
static __forceinline gs_vi64x8 GS_VSPLAT_i64_32(int64_t x) {
    return gs_v64(_mm256_set1_epi64x(x), _mm256_set1_epi64x(x));
}
#define gs_vtrue(U) _mm256_set1_epi32(-1)

#define gs_vlt(T, U) GS_VLT_##T##_##U
#define gs_vle(T, U) GS_VLE_##T##_##U
#define GS_VLT_i32_32(a, b) _mm256_cmpgt_epi32(b, a)
#define GS_VLE_f32_32(a, b) _mm256_castps_si256(_mm256_cmp_ps(a, b, _CMP_LE_OQ))
static __forceinline __m256i GS_VLT_i64_32(gs_vi64x8 x, gs_vi64x8 y) {
    return gs_vnarrow(gs_v64(_mm256_cmpgt_epi64(y.a, x.a), _mm256_cmpgt_epi64(y.b, x.b)));
}

#define gs_vsel(T, U) GS_VSEL_##T##_##U
#define GS_VSEL_f32_32(m, a, b) _mm256_blendv_ps(b, a, _mm256_castsi256_ps(m))
#define GS_VSEL_i32_32(m, a, b) _mm256_blendv_epi8(b, a, m)
static __forceinline gs_vi64x8 GS_VSEL_i64_32(__m256i m, gs_vi64x8 x, gs_vi64x8 y) {
    gs_vi64x8 w = gs_vwiden(m);
    return gs_v64(_mm256_blendv_epi8(y.a, x.a, w.a), _mm256_blendv_epi8(y.b, x.b, w.b));
}

static __forceinline int GS_VANYX(__m256i m) { return !_mm256_testz_si256(m, m); }
#define gs_vany(U) GS_VANYX

#define gs_vload(T, U) GS_VLOAD_##T##_##U
#define gs_vstore(T, U) GS_VSTORE_##T##_##U
#define GS_VLOAD_f32_32(p) _mm256_loadu_ps((const float *)(p))
#define GS_VSTORE_f32_32(p, v) _mm256_storeu_ps((float *)(p), v)
#define GS_VSTORE_i32_32(p, v) _mm256_storeu_si256((__m256i *)(p), v)
static __forceinline void GS_VSTORE_i64_32(int64_t *p, gs_vi64x8 v) {
    _mm256_storeu_si256((__m256i *)p, v.a);
    _mm256_storeu_si256((__m256i *)(p + 4), v.b);
}

#define gs_vlin_f32(U) GS_VLIN_F32_##U
static __forceinline __m256 GS_VLIN_F32_32(int64_t i) {
    if (i >= -2147483647 - 1 && i + GS_VW32 <= 2147483647)
        return _mm256_cvtepi32_ps(_mm256_add_epi32(_mm256_set1_epi32((int32_t)i),
                                                   _mm256_setr_epi32(GS_IOTA8)));
    {
        float r[8];
        for (int l = 0; l < 8; l++) r[l] = (float)(i + l);
        return _mm256_loadu_ps(r);
    }
}

#else
#define GS_SPMD 0
#define GS_SPMD_IMPL "none"
#endif
#endif
