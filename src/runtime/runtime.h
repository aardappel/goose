/* Goose runtime — the part every compiler-generated C file starts with.
   Plain C99 (+ #pragma pack, alignment typedefs); compiles with MSVC,
   gcc, clang, and tcc. Kept deliberately small: per-operation behavior (push,
   indexing, field access) is emitted inline by the compiler; only genuinely
   shared machinery lives in the runtime (data stacks, varints, printing,
   aborts, threads/queues, byte search).

   This file holds what a program's own translation unit needs: types,
   macros, the configuration, the helpers that must inline (arithmetic,
   checks, varints), the data stack state the emitted code reads, and
   declarations of the rest. That rest (runtime_impl.h,
   runtime_threads.h, and runtime_os.h after runtime_ext.h) needs the
   platform's headers, which no program's unit includes, and is built one
   of two ways:

   - Standalone (`goose --standalone`): one translation
     unit holds it all, and everything the runtime defines is static.
   - Separate (JIT and `goose -o`'s default): the program's unit declares the rest
     extern (GS_SEPARATE_RUNTIME), and `goose --emit-runtime` writes it out
     as a C file of its own (GS_RUNTIME_OBJECT), compiled once and linked
     with every program. JIT uses the same interface to the runtime built
     into Goose. That object takes no configuration of its own: the
     program hands it the data stack sizes as it starts (gs_rt_init), it
     always supports threads, and it holds the checks of debug and release
     builds alike, so one object serves every program a compiler emits.
     GS_RUNTIME_VERSION names gs_rt_start after the runtime's text, so a
     program linked with another compiler's runtime fails to link. */

/* SRW locks, condition variables, and GetTickCount64 require Windows Vista.
   Set the target before any system header can supply an older default. */
#ifdef _WIN32
#ifndef _WIN32_WINNT
#define _WIN32_WINNT 0x0600
#elif _WIN32_WINNT < 0x0600
#error "Goose requires Windows Vista or later (_WIN32_WINNT >= 0x0600)"
#endif
#endif

/* The OS layer (runtime_os.h) opens files on Windows with _wfopen, which the
   Microsoft CRT deprecates in favour of its own _s variant. */
#ifndef _CRT_SECURE_NO_WARNINGS
#define _CRT_SECURE_NO_WARNINGS 1
#endif

/* The POSIX and BSD declarations the runtime uses (sigaltstack, stack_t,
   MAP_ANONYMOUS, ...) are what glibc's headers declare by default, but a
   strict ISO mode (-std=c11, -std=c23) hides them unless this comes before
   the first system header. */
#if !defined(_WIN32) && !defined(_DEFAULT_SOURCE)
#define _DEFAULT_SOURCE 1
#endif

#ifndef GS_EMBEDDED_JIT
#include <stdint.h>
#include <stddef.h>
#include <string.h>
#include <stdio.h>
#include <stdlib.h>
#include <math.h>
#endif

/* Goose values can start at any byte, including scalars reached through a
   reference or slice. GCC and Clang must retain that alignment on the
   pointee type, even after taking a packed member's address. MSVC and
   TinyCC already permit these accesses on the supported targets. The
   aliases keep the underlying C types and their calling conventions. */
#if (defined(__GNUC__) || defined(__clang__)) && !defined(__TINYC__)
#define GS_ALIGN1 __attribute__((aligned(1)))
#else
#define GS_ALIGN1
#endif
typedef int16_t gs_i16 GS_ALIGN1;
typedef int32_t gs_i32 GS_ALIGN1;
typedef int64_t gs_i64 GS_ALIGN1;
typedef uint16_t gs_u16 GS_ALIGN1;
typedef uint32_t gs_u32 GS_ALIGN1;
typedef uint64_t gs_u64 GS_ALIGN1;
typedef float gs_f32 GS_ALIGN1;
typedef double gs_f64 GS_ALIGN1;

/* Every float operation rounds on its own. A C compiler may otherwise
   contract a multiply and an add into one fused rounding wherever the target
   has FMA (arm64, and x86-64 once AVX-512 or -march=native turns it on):
   clang within one expression, gcc across statements too. The program would
   then print other digits there than TinyCC and other targets give it. */
#if defined(__clang__)
#pragma clang fp contract(off)
#elif defined(__GNUC__) && !defined(__TINYC__)
#pragma GCC optimize("fp-contract=off")
#elif defined(_MSC_VER)
#pragma fp_contract(off)
#endif

/* The function a dynamic extern is called through (§7.10). Its pointer has
   the Goose declaration's C types, which match the library's in layout but
   not in name (struct Point_g for the library's Point), so clang's
   -fsanitize=function would report a call that the ABI makes sound. */
#if defined(__clang__)
#define GS_DL_CALL __attribute__((no_sanitize("function")))
#else
#define GS_DL_CALL
#endif

#ifndef GS_NEED_THREADS
#define GS_NEED_THREADS 0
#endif
/* par for (§11.3) forks its iterations onto a pool of native threads
   (runtime_threads.h): the compiler defines GS_NEED_PAR for a program with
   one, and the runtime object has the pool as it has the workers. The
   in-process TinyCC backend cannot place thread-local storage, so there a
   marked loop runs as the plain loop it also is (GS_PAR 0). */
#ifndef GS_NEED_PAR
#define GS_NEED_PAR 0
#endif
#if (GS_NEED_THREADS || GS_NEED_PAR) && !defined(__TINYC__)
#define GS_PAR 1
#else
#define GS_PAR 0
#endif
#ifndef GS_DEBUG
#define GS_DEBUG 0          /* 1: overflow, `as` range, and tag checks (§9.3). */
#endif

/* Configuration; all overridable from the compile command line. */
/* The most data stacks the compiler lets one thread program use at once:
   a static count past this is a compile error. The runtime takes the
   counts from the program and never checks this itself. */
#ifndef GS_MAX_STACKS
#define GS_MAX_STACKS 1024
#endif
#ifndef GS_STACK_RESERVE
#define GS_STACK_RESERVE (2048ull << 20)  /* Address space reserved per stack. */
#endif
#ifndef GS_STACK_GAP
#define GS_STACK_GAP (1ull << 20)   /* Unmapped tail so runaway growth aborts. */
#endif
/* The address space the program means to spend on data stack regions over
   every thread program at once, which is what caps hardware_threads()
   (§11.2): the regions it holds, less the main program's, divided by a
   worker's. Not enforced at reservation; what the platform refuses is
   retried smaller (gs_reserve_region). */
#ifndef GS_STACK_BUDGET
#define GS_STACK_BUDGET (32ull << 40)
#endif
#ifndef GS_STACK_STATS
#define GS_STACK_STATS 0    /* 1: each thread program reports its stack use as it ends. */
#endif
#ifndef GS_ABORT_ON_FAIL
#define GS_ABORT_ON_FAIL 0  /* 1: runtime errors abort() rather than _Exit(1). */
#endif
/* §10.4 caps a stack reservation at 2^48 bytes, which is what lets the
   compiler treat every size, count and index as fitting in 48 bits: the
   guard region enforces it, so no growth path needs its own check. */
#if GS_STACK_RESERVE > (1ull << 48)
#error "GS_STACK_RESERVE exceeds the 2^48 limit (goose_spec.md 10.4)"
#endif

#ifdef _MSC_VER
#define GS_NORETURN __declspec(noreturn)
#define GS_NOINLINE __declspec(noinline)
#else
#define GS_NORETURN __attribute__((noreturn))
#define GS_NOINLINE __attribute__((noinline))
#endif
/* Of an `extern pure fn` (§7.10): two calls with nothing written between
   them give one result. */
#if defined(__GNUC__) || defined(__clang__)
#define GS_PURE __attribute__((pure))
#else
#define GS_PURE
#endif
/* Inlined at every call: the byte search's helpers (runtime_impl.h), and a
   function Goose wanted to inline but could not (FnSpec::cinline). */
#if defined(__GNUC__) || defined(__clang__)
#define GS_INLINE __attribute__((always_inline)) inline
#elif defined(_MSC_VER)
#define GS_INLINE __forceinline
#else
#define GS_INLINE inline
#endif

#if GS_NEED_THREADS || GS_PAR
#ifdef _MSC_VER
#define GS_TLS __declspec(thread)
#else
#define GS_TLS __thread
#endif
#else
#define GS_TLS
#endif

/* The linkage of everything the runtime defines outside this file. */
#ifdef GS_SEPARATE_RUNTIME
#define GS_API extern
#else
#define GS_API static
#endif

#define GS_CAT_(a, b) a##b
#define GS_CAT(a, b) GS_CAT_(a, b)
#ifdef GS_RUNTIME_VERSION
#define gs_rt_start GS_CAT(gs_rt_start_, GS_RUNTIME_VERSION)
#endif

/* ---------------------------------------------------------------------------
   Aborts (§9.3). Not catchable; message + nonzero exit, or in a contained
   worker message + the end of that worker. Compiler-emitted checks carry an
   error id plus a file (a static string in the generated code) and line;
   runtime-internal failures use gs_panic, which always exits. The int64_t
   returns let checks sit inside expressions. */

enum {
    GS_E_CAPACITY,     /* limited array capacity exceeded */
    GS_E_SLICE,        /* slice bounds out of range */
    GS_E_RELOFF,       /* relative reference offset overflow */
    GS_E_ASSERT,       /* assert failed */
    GS_E_CAPRANGE,     /* invalid capacity */
    GS_E_RESIZEFILL,   /* resize growth requires a fill value */
    GS_E_RESIZENEG,    /* resize to a negative length */
    GS_E_POP,          /* pop on empty array */
    GS_E_THREADID,     /* thread_wait on an unknown thread id */
    GS_E_THREADSELF,   /* a worker cannot wait for itself */
    GS_E_TAG,          /* corrupt ADT tag (debug builds only) */
    GS_E_ENDIAN,       /* serialization on a big-endian host */
    GS_E_SLICELEN,     /* slice pool length negative or beyond any data stack */
    GS_E_POOLSLICE,    /* a slice handed to a slice pool is not one of its runs */
    GS_E_RELNULL,      /* a non-null optional self-relative target has offset zero */
    GS_E_POPN,         /* pop_n of a negative count or more than the length */
    GS_E_QBOUND,       /* a queue limit of zero or less */
    GS_E_ARRAYLEN,     /* array element count negative or beyond a data stack */
    GS_E_ARRAYSLICE,   /* a nonempty slice is not wholly inside the array */
    GS_E_SPANTREE,     /* a stdlib slice_pool's nodes and tree are no span tree */
    GS_E_CORODONE,     /* resume of a coroutine that has finished */
    GS_E_COROSTATE,    /* resume of a corrupt coroutine frame */
    GS_E_COROANSWER,   /* a resume passed an answer the coroutine's yield does not accept */
    GS_E_CHUNK,        /* chunk(k, n) with k outside 0..n, or n not positive */
    GS_E_CHUNKBOUNDS,  /* chunk_at's bounds are not non-decreasing inside the array */
    GS_E_REQUIRES,     /* a call that does not meet the function's requires clause */
};

/* A place in the program's source: where a standard library function
   called from there reports its failures (codegen.h CallerLoc). */
typedef struct {
    const char *file;
    int line;
} gs_loc;

GS_API GS_NORETURN void gs_panic(const char *msg);
GS_API GS_NORETURN void gs_abort(int err, const char *file, int line);
/* The program's own abort(msg) (§9.3): the message is Goose bytes, not a C
   string, so it goes out with an explicit length. */
GS_API GS_NORETURN void gs_abort_msg(const uint8_t *msg, int64_t len, const char *file,
                                     int line);
GS_API GS_NORETURN void gs_exit(int64_t code);
/* Growth from the data stack whose top is `at` that no region could hold,
   reported as the fault handler reports an overrun into the guard gap. */
GS_API GS_NORETURN void gs_stack_overflow(const void *at);
GS_API GS_NORETURN void gs_idxfail(int64_t i, int64_t n, const char *file, int line);
/* chunk(k, n) and chunk_at(bounds, k) (§3.3): the k-th run's bounds, lo
   and one past its end. chunk cuts len into n runs whose lengths differ by
   at most one, the longer ones first; chunk_at takes the k-th pair of a
   non-decreasing bounds array that stays inside the length. For a marked
   loop, gs_chunk_bounds can check the partition once ahead of the loop. */
GS_API void gs_chunk(int64_t len, int64_t k, int64_t n, int64_t *lo, int64_t *hi,
                     const char *file, int line);
GS_API void gs_chunk_bounds(int64_t len, const gs_i64 *bounds, int64_t nbounds,
                            const char *file, int line);
GS_API void gs_chunk_at(int64_t len, const gs_i64 *bounds, int64_t nbounds, int64_t k,
                        int checked, int64_t *lo, int64_t *hi, const char *file, int line);
GS_API GS_NORETURN void gs_divfail(const char *file, int line);
GS_API GS_NORETURN void gs_divovf(const char *file, int line);
/* The debug build's failing overflow and `as` checks. */
GS_API GS_NORETURN void gs_ovf(int64_t a, const char *op, int64_t b, const char *type,
                               const char *file, int line);
GS_API GS_NORETURN void gs_ovf_neg(int64_t a, const char *type, const char *file, int line);
GS_API GS_NORETURN void gs_asfail_i(const char *why, int64_t v, const char *type,
                                    const char *file, int line);
GS_API GS_NORETURN void gs_asfail_u(const char *why, uint64_t v, const char *type,
                                    const char *file, int line);
/* f32: d is an f32's value, and takes that type's text form. */
GS_API GS_NORETURN void gs_asfail_f(const char *why, double d, int f32, const char *type,
                                    const char *file, int line);

/* Bounds check as one unsigned compare; the index operand must be side-effect
   free (the compiler guarantees this at emission). The failing arm's int64_t
   gives the result the type of (i) and an int64_t together, and its call is
   one the C compiler knows does not return, also where gs_idxfail is in the
   runtime object. */
#define GS_IDX(i, n, f, l) \
    ((uint64_t)(i) < (uint64_t)(n) ? (i) \
                                   : (gs_idxfail((int64_t)(i), (n), (f), (l)), (int64_t)0))

/* Statically unreachable spots (e.g. an ADT tag no variant matches): checked
   in debug builds, an optimizer hint in release. */
#if GS_DEBUG
#define GS_UNREACHABLE(f, l) gs_abort(GS_E_TAG, (f), (l))
#elif defined(_MSC_VER)
#define GS_UNREACHABLE(f, l) __assume(0)
#elif defined(__GNUC__)
#define GS_UNREACHABLE(f, l) __builtin_unreachable()
#else
#define GS_UNREACHABLE(f, l) ((void)0)
#endif

/* A coroutine's resume jumps into the middle of its function, where every C
   local but the ones its frame keeps is uninitialized. One read there by
   mistake would hold what the previous resume left at the same depth of the
   C stack, and so look right; a debug build overwrites that stack before
   each resume (codegen_calls.h EmitSpecCall), so that it does not. */
#if GS_DEBUG
static GS_NOINLINE void gs_coro_scribble(void) {
    volatile uint8_t pad[8192];
    for (size_t i = 0; i < sizeof(pad); i++) pad[i] = 0xA5;
}
#define GS_CORO_SCRIBBLE() gs_coro_scribble()
#else
#define GS_CORO_SCRIBBLE() ((void)0)
#endif

/* Versions (§7.12, §11.3): the compiler writes the body of a simd fn, and of
   every function that holds a simd for, once per instruction-set level, the
   baseline under the function's name, and the baseline calls the highest
   version the CPU supports. The levels are 0, the target's own (SSE2 on
   x86-64), 1, AVX2 (with FMA, BMI1, BMI2, LZCNT and POPCNT, which the
   detection below asks for one by one), and 2, AVX-512 (F, BW, CD, DQ and
   VL: x86-64-v4).

   GS_SIMD_BASE is the level the translation unit is built for, as its flags
   say (-mavx2, /arch:AVX2): the baseline's. GS_SIMD is the highest level
   built, 2 unless -DGS_SIMD says 0 or 1, and a function has a version for
   each level above the base up to it (GS_SIMD_HAS, GS_SIMD_VERSION), so a
   program built for its highest level has no versions and chooses nothing.
   The compiler's --simd sets all of it: the C compiler's flags, GS_SIMD,
   and GS_SIMD_MIN, the base those flags have to give.

   clang and gcc build a version through the target attribute, and find the
   CPU's level through inline assembly for cpuid; the contraction pragma
   above keeps a version's float results the baseline's, though it has FMA:
   only math's mul_add uses it (GS_MUL_ADD_MODE, below). MSVC has no target
   attribute, and takes the intrinsics of any level in any function, so a
   version there differs from the baseline in its lowered loops alone: a
   function has versions where it has a lowered loop, in a program that
   therefore has runtime_lanes.h, which turns them on. Elsewhere (arm64,
   TinyCC) there is the one level. */
/* Whole-vector elementwise arithmetic (spec §6.1). Where the C compiler has
   GCC's vector extensions, an elementwise operation on a struct or fixed
   array of 2 to 16 floats of one width, 16, 32 or 64 bytes with no padding,
   is one operation on a vector type of the same layout. Lane by lane it
   computes what the members do. Elsewhere (MSVC, TinyCC, or -DGS_VEC=0) the
   operation stays member by member.

   The vector types are aligned(1), since such a value may sit at any
   address (structs are packed), and may_alias, since the generated code
   reads and writes the value's memory through them. It uses them only
   inside expressions: GS_VLD, GS_VST and vector literals, never as a local
   (the generated code gathers declarations at the top of a function,
   outside the GS_VEC test) and never as a parameter or result, so code
   built for one instruction set never hands a vector to code built for
   another, which the x86-64 ABI forbids for wide vectors. */
#if !defined(GS_VEC) && (defined(__clang__) || defined(__GNUC__)) && !defined(__TINYC__)
#define GS_VEC 1
#endif
#if GS_VEC
typedef double gs_vf64_2 __attribute__((vector_size(16), aligned(1), may_alias));
typedef double gs_vf64_4 __attribute__((vector_size(32), aligned(1), may_alias));
typedef double gs_vf64_8 __attribute__((vector_size(64), aligned(1), may_alias));
typedef float gs_vf32_4 __attribute__((vector_size(16), aligned(1), may_alias));
typedef float gs_vf32_8 __attribute__((vector_size(32), aligned(1), may_alias));
typedef float gs_vf32_16 __attribute__((vector_size(64), aligned(1), may_alias));
#define GS_VLD(V, p) (*(const V *)(const void *)(p))
#define GS_VST(V, p, x) ((void)(*(V *)(void *)(p) = (x)))
#else
#undef GS_VEC
#define GS_VEC 0
#endif

#if (defined(__x86_64__) || defined(_M_X64)) && !defined(__TINYC__)
#if defined(__AVX512F__) && defined(__AVX512BW__) && defined(__AVX512DQ__) && defined(__AVX512VL__)
#define GS_SIMD_BASE 2
#elif defined(__AVX2__)
#define GS_SIMD_BASE 1
#else
#define GS_SIMD_BASE 0
#endif
#if defined(GS_SIMD_MIN) && GS_SIMD_BASE < GS_SIMD_MIN
#error "this C was generated by goose --simd for AVX2 or AVX-512: compile it with /arch:AVX2 or -mavx2 -mfma -mbmi -mbmi2 -mlzcnt -mpopcnt, and for AVX-512 with /arch:AVX512 or -mavx512f -mavx512bw -mavx512cd -mavx512dq -mavx512vl as well"
#endif
#else
#define GS_SIMD_BASE 0
#endif

#if (defined(__clang__) || defined(__GNUC__)) && (defined(__x86_64__) || defined(_M_X64)) && \
    !defined(__TINYC__)
#ifndef GS_SIMD
#define GS_SIMD 2
#endif
#else
/* MSVC on x64: the level asked for, which runtime_lanes.h builds. */
#if defined(_MSC_VER) && defined(_M_X64) && defined(GS_SIMD) && !defined(GS_SIMD_MSVC)
#if GS_SIMD >= 2
#define GS_SIMD_MSVC 2
#elif GS_SIMD >= 1
#define GS_SIMD_MSVC 1
#else
#define GS_SIMD_MSVC 0
#endif
#endif
#undef GS_SIMD
#define GS_SIMD 0
#endif

/* Whether level lv is built above the baseline, and whether a function has
   a version at it (EmitSimdVersions), given whether it is a simd fn
   (declared) and whether it holds a simd for the compiler lowered to lanes
   (lowered); a function with neither has a simd for left to the C
   compiler's vectorizer. Under MSVC a version is the baseline's code but
   for the lanes, so only a lowered loop earns one. Under clang and gcc the
   target attribute widens all of a function's code: a simd fn always has
   its versions, and a function that has them for its loops does outside a
   debug build, which vectorizes nothing. */
#define GS_SIMD_HAS(lv) (GS_SIMD >= (lv) && GS_SIMD_BASE < (lv))
#if defined(_MSC_VER) && !defined(__clang__)
#define GS_SIMD_VERSION(lv, declared, lowered) ((lowered) && GS_SPMD && GS_SIMD_HAS(lv))
#else
#define GS_SIMD_VERSION(lv, declared, lowered) (((declared) || !GS_DEBUG) && GS_SIMD_HAS(lv))
#endif
/* simd for (§11.3): the compiler checked that the loop's iterations are
   independent, so the C compiler may vectorize it without proving that
   itself: each compiler's "ignore vector dependencies" pragma, directly
   before the for. Under a compiler without one the loop is as any other. */
#if defined(__clang__) && !defined(__TINYC__)
#define GS_SIMD_LOOP _Pragma("clang loop vectorize(assume_safety)")
#elif defined(__GNUC__) && !defined(__TINYC__)
#define GS_SIMD_LOOP _Pragma("GCC ivdep")
#elif defined(_MSC_VER)
#define GS_SIMD_LOOP __pragma(loop(ivdep))
#else
#define GS_SIMD_LOOP
#endif
/* The same of a loop nobody marked, whose iterations the compiler found
   independent: a statement of it, and no request to vectorize. Clang's
   pragma is both, and overrides a cost model that is often right about a
   loop nobody asked lanes of, so there the loop is as any other; it tests
   for overlap at run time instead. */
#if defined(__clang__) || defined(__TINYC__)
#define GS_INDEP_LOOP
#elif defined(__GNUC__)
#define GS_INDEP_LOOP _Pragma("GCC ivdep")
#elif defined(_MSC_VER)
#define GS_INDEP_LOOP __pragma(loop(ivdep))
#else
#define GS_INDEP_LOOP
#endif
/* C compiler bug workaround [msvc-dead-loop-guard] (test/cc_bugs/README.md).
   DO NOT REMOVE, and do not take it for a leftover: it does nothing for the
   program, but without it cl up to 19.51 stops with an internal error (C1001)
   on correct C.
   GS_MSVC_BUG_LOOP_END stands between two loops in a row that run the same
   number of times. For such two cl makes one test of whether they run at all,
   and stops where nothing uses what the first one computed. The barrier
   compiles to nothing, but keeps the loops from being in a row. */
#if defined(_MSC_VER) && _MSC_VER < 1952 && !defined(__clang__)
void _WriteBarrier(void);
#pragma intrinsic(_WriteBarrier)
#define GS_MSVC_BUG_LOOP_END _WriteBarrier();
#else
#define GS_MSVC_BUG_LOOP_END
#endif

#if GS_SIMD >= 1
#define GS_SIMD_TARGET1 __attribute__((target("avx2,fma,bmi,bmi2,lzcnt,popcnt")))
#define GS_SIMD_TARGET2 \
    __attribute__((target("avx512f,avx512bw,avx512cd,avx512dq,avx512vl,avx2,fma,bmi,bmi2,lzcnt,popcnt")))
#endif

#if (defined(__x86_64__) || defined(_M_X64)) && !defined(__TINYC__)
#if defined(_MSC_VER) && !defined(__clang__)
#include <intrin.h>
static inline void gs_cpuid(uint32_t leaf, uint32_t r[4]) {
    int v[4];
    __cpuidex(v, (int)leaf, 0);
    r[0] = (uint32_t)v[0], r[1] = (uint32_t)v[1], r[2] = (uint32_t)v[2], r[3] = (uint32_t)v[3];
}
static inline uint32_t gs_xcr0(void) { return (uint32_t)_xgetbv(0); }
#else
static inline void gs_cpuid(uint32_t leaf, uint32_t r[4]) {
    __asm__ volatile("cpuid" : "=a"(r[0]), "=b"(r[1]), "=c"(r[2]), "=d"(r[3]) : "a"(leaf), "c"(0));
}
static inline uint32_t gs_xcr0(void) {
    uint32_t lo, hi;
    __asm__ volatile("xgetbv" : "=a"(lo), "=d"(hi) : "c"(0));
    (void)hi;
    return lo;
}
#endif

/* The highest level both the CPU and the operating system support (the OS
   has to save the wider registers: XGETBV's XCR0). */
static inline int gs_simd_detect(void) {
    uint32_t r[4], b7, xcr0;
    gs_cpuid(0, r);
    if (r[0] < 7) return 0;
    gs_cpuid(1, r);
    /* OSXSAVE, AVX, POPCNT, FMA. */
    if ((r[2] & (1u << 27 | 1u << 28 | 1u << 23 | 1u << 12)) !=
        (1u << 27 | 1u << 28 | 1u << 23 | 1u << 12))
        return 0;
    xcr0 = gs_xcr0();
    if ((xcr0 & 0x6) != 0x6) return 0;                  /* XMM and YMM state. */
    gs_cpuid(7, r);
    b7 = r[1];
    if ((b7 & (1u << 5 | 1u << 3 | 1u << 8)) != (1u << 5 | 1u << 3 | 1u << 8))
        return 0;                                       /* AVX2, BMI1, BMI2. */
    gs_cpuid(0x80000000u, r);
    if (r[0] < 0x80000001u) return 0;
    gs_cpuid(0x80000001u, r);
    if (!(r[2] & (1u << 5))) return 0;                  /* LZCNT. */
    if ((xcr0 & 0xe0) != 0xe0) return 1;                /* Opmask and ZMM state. */
    /* AVX512F, DQ, CD, BW, VL. */
    if ((b7 & (1u << 16 | 1u << 17 | 1u << 28 | 1u << 30 | 1u << 31)) !=
        (1u << 16 | 1u << 17 | 1u << 28 | 1u << 30 | 1u << 31))
        return 1;
    return 2;
}
#endif

/* The level a function's versions are chosen by: the CPU's, capped at
   GS_SIMD, detected at the first call and kept. Every thread computes the
   same level, so a relaxed atomic is all a race between two first calls
   needs. (MSVC's is in runtime_lanes.h, where GS_SIMD is known.) */
#if GS_SIMD >= 1
static inline int gs_simd_level(void) {
    static int level = -1;
    int l = __atomic_load_n(&level, __ATOMIC_RELAXED);
    if (l < 0) {
        l = gs_simd_detect();
        if (l > GS_SIMD) l = GS_SIMD;
        __atomic_store_n(&level, l, __ATOMIC_RELAXED);
    }
    return l;
}
#endif

/* A program built for a level above the target's own (GS_SIMD_BASE) asks at
   entry whether the CPU has it (EmitMain), and says so where it does not,
   in place of stopping at the first instruction the CPU does not know. */
#if GS_SIMD_BASE >= 1
static inline void gs_simd_require(void) {
    if (gs_simd_detect() < GS_SIMD_BASE)
        gs_panic(GS_SIMD_BASE >= 2
                     ? "this program was built for AVX-512 (goose --simd), which this CPU or its "
                       "operating system does not support"
                     : "this program was built for AVX2 (goose --simd), which this CPU or its "
                       "operating system does not support");
}
#define GS_SIMD_REQUIRE() gs_simd_require()
#else
#define GS_SIMD_REQUIRE() ((void)0)
#endif

/* math's mul_add (runtime_ext.h): x * y + z, rounded once where the code
   is built for FMA and twice where it is not, so its results are the
   implementation's (§7.12). GS_MUL_ADD_BASE says which for code built for
   the target as a whole: fused on arm64 and on x86-64 built for AVX2 or
   past it (-march=x86-64-v3, clang-cl's /arch:AVX2), separate everywhere
   else, under TinyCC and under MSVC. MSVC compiles fma() to a call into the
   C library, even with /arch:AVX2, which also keeps a loop around it from
   vectorizing: a matrix multiply ran 2.7x slower fused than separate. A
   simd function's AVX2 and AVX-512 versions have FMA whatever the target,
   so the compiler sets GS_MUL_ADD_MODE to fused around them, and back to
   the base after (EmitSimdVersions). */
#if !defined(__TINYC__) && !(defined(_MSC_VER) && !defined(__clang__)) && \
    (defined(__FMA__) || defined(__aarch64__) || defined(_M_ARM64))
#define GS_MUL_ADD_BASE fused
#else
#define GS_MUL_ADD_BASE separate
#endif
#define GS_MUL_ADD_MODE GS_MUL_ADD_BASE

/* The generated code's memcpy and memset of zeros. Most move or clear the
   1 to 32 bytes of a field, an element or a reference, a constant size the
   optimizing backends turn into a few moves. TinyCC calls the C library for
   every memcpy and memset, so under it a constant size of up to 32 bytes
   is written out as loads and stores, overlapping where the size is not a
   power of two (which needs the runs not to overlap, as memcpy's do not).
   TinyCC generates only the arm a constant condition selects, so these
   macros compile to the stores alone or to the library call alone; the
   stores name d and s several times, which the compiler's operands allow
   (addresses of locals, fields, elements and data-stack tops). */
#ifdef __TINYC__
#define GS_KSZ(n, lo, hi) (__builtin_constant_p(n) && (n) >= (lo) && (n) <= (hi))
#define GS_AT(T, p, k) (*(T *)((uint8_t *)(p) + (k)))
#define GS_CP(T, d, s, k) (GS_AT(T, d, k) = GS_AT(const T, s, k))
#define GS_MEMCPY(d, s, n) \
    (GS_KSZ(n, 8, 8) ? (void)GS_CP(uint64_t, d, s, 0) \
     : GS_KSZ(n, 4, 4) ? (void)GS_CP(uint32_t, d, s, 0) \
     : GS_KSZ(n, 1, 1) ? (void)GS_CP(uint8_t, d, s, 0) \
     : GS_KSZ(n, 2, 2) ? (void)GS_CP(uint16_t, d, s, 0) \
     : GS_KSZ(n, 3, 3) ? (void)(GS_CP(uint16_t, d, s, 0), GS_CP(uint8_t, d, s, 2)) \
     : GS_KSZ(n, 5, 7) ? (void)(GS_CP(uint32_t, d, s, 0), GS_CP(uint32_t, d, s, (n) - 4)) \
     : GS_KSZ(n, 9, 16) ? (void)(GS_CP(uint64_t, d, s, 0), GS_CP(uint64_t, d, s, (n) - 8)) \
     : GS_KSZ(n, 17, 32) ? (void)(GS_CP(uint64_t, d, s, 0), GS_CP(uint64_t, d, s, 8), \
                                  GS_CP(uint64_t, d, s, (n) - 16), GS_CP(uint64_t, d, s, (n) - 8)) \
     : (void)memcpy((d), (s), (n)))
#define GS_MEMZERO(d, n) \
    (GS_KSZ(n, 8, 8) ? (void)(GS_AT(uint64_t, d, 0) = 0) \
     : GS_KSZ(n, 4, 4) ? (void)(GS_AT(uint32_t, d, 0) = 0) \
     : GS_KSZ(n, 1, 1) ? (void)(GS_AT(uint8_t, d, 0) = 0) \
     : GS_KSZ(n, 2, 2) ? (void)(GS_AT(uint16_t, d, 0) = 0) \
     : GS_KSZ(n, 3, 3) ? (void)(GS_AT(uint16_t, d, 0) = 0, GS_AT(uint8_t, d, 2) = 0) \
     : GS_KSZ(n, 5, 7) ? (void)(GS_AT(uint32_t, d, 0) = 0, GS_AT(uint32_t, d, (n) - 4) = 0) \
     : GS_KSZ(n, 9, 16) ? (void)(GS_AT(uint64_t, d, 0) = 0, GS_AT(uint64_t, d, (n) - 8) = 0) \
     : GS_KSZ(n, 17, 32) ? (void)(GS_AT(uint64_t, d, 0) = 0, GS_AT(uint64_t, d, 8) = 0, \
                                  GS_AT(uint64_t, d, (n) - 16) = 0, GS_AT(uint64_t, d, (n) - 8) = 0) \
     : (void)memset((d), 0, (n)))
#else
#define GS_MEMCPY(d, s, n) memcpy((d), (s), (n))
#define GS_MEMZERO(d, n) memset((d), 0, (n))
#endif

/* Unaligned loads of 4 and 8 bytes. */
#ifdef __TINYC__
#define gs_ld32(p) GS_AT(const uint32_t, p, 0)
#define gs_ld64(p) GS_AT(const uint64_t, p, 0)
#else
static uint32_t gs_ld32(const void *p) { uint32_t v; memcpy(&v, p, 4); return v; }
static uint64_t gs_ld64(const void *p) { uint64_t v; memcpy(&v, p, 8); return v; }
#endif

/* The low k bytes of a word set (none for k <= 0, all for k >= 8): which
   bytes of a little-endian load lie within a length. */
static uint64_t gs_bytemask(int64_t k) {
    return k >= 8 ? ~(uint64_t)0 : k <= 0 ? 0 : ((uint64_t)1 << (k * 8)) - 1;
}

/* memcpy, memmove and memcmp for a slice's elements. An empty slice's data
   pointer is NULL where the slice was zero-filled (default<T>(), a default
   element), and C leaves all three undefined on a null pointer even for
   zero bytes. A copy of up to 16 bytes loads both overlapping halves before
   it stores them, and one of up to 256 bytes moves 16 at a time, the last 16
   overlapping, where the library's memcpy would take a call and a dispatch
   on the length; as the C library's memcpy, it takes runs that do not
   overlap. */
static void gs_memcpy(void *dst, const void *src, size_t n) {
    uint8_t *d = (uint8_t *)dst;
    const uint8_t *s = (const uint8_t *)src;
    if (n <= 16) {
        if (n >= 8) {
            uint64_t a = gs_ld64(s), b = gs_ld64(s + n - 8);
            GS_MEMCPY(d, &a, 8);
            GS_MEMCPY(d + n - 8, &b, 8);
        } else if (n >= 4) {
            uint32_t a = gs_ld32(s), b = gs_ld32(s + n - 4);
            GS_MEMCPY(d, &a, 4);
            GS_MEMCPY(d + n - 4, &b, 4);
        } else if (n) {
            uint8_t a = s[0], b = s[n >> 1], c = s[n - 1];
            d[0] = a;
            d[n >> 1] = b;
            d[n - 1] = c;
        }
        return;
    }
    if (n <= 256) {
        for (size_t i = 0; i + 16 < n; i += 16) GS_MEMCPY(d + i, s + i, 16);
        GS_MEMCPY(d + n - 16, s + n - 16, 16);
        return;
    }
    memcpy(dst, src, n);
}

static void gs_memmove(void *dst, const void *src, size_t n) {
    if (n) memmove(dst, src, n);
}

/* Whether n bytes at a and b are equal: two overlapping loads per side up
   to 16 bytes, where keys and names mostly are, then 16 bytes a step with
   the last 16 overlapping, up to 256, the library's memcmp beyond. Below
   that a call and memcmp's own dispatch cost more than the compare. The
   longer compares are a function of their own, so that gs_memeq stays small
   enough for the C compiler to inline where the length is known. */
static GS_NOINLINE int gs_memeq_long(const uint8_t *p, const uint8_t *q, size_t n) {
    if (n > 256) return memcmp(p, q, n) == 0;
    for (size_t i = 0; i + 16 < n; i += 16)
        if ((gs_ld64(p + i) ^ gs_ld64(q + i)) | (gs_ld64(p + i + 8) ^ gs_ld64(q + i + 8)))
            return 0;
    return ((gs_ld64(p + n - 16) ^ gs_ld64(q + n - 16)) |
            (gs_ld64(p + n - 8) ^ gs_ld64(q + n - 8))) == 0;
}

static int gs_memeq(const void *a, const void *b, size_t n) {
    const uint8_t *p = (const uint8_t *)a, *q = (const uint8_t *)b;
    if (n >= 8 && n <= 16)
        return ((gs_ld64(p) ^ gs_ld64(q)) | (gs_ld64(p + n - 8) ^ gs_ld64(q + n - 8))) == 0;
    if (n >= 4 && n < 8)
        return ((gs_ld32(p) ^ gs_ld32(q)) | (gs_ld32(p + n - 4) ^ gs_ld32(q + n - 4))) == 0;
    if (n < 4)
        return n == 0 || ((p[0] ^ q[0]) | (p[n >> 1] ^ q[n >> 1]) | (p[n - 1] ^ q[n - 1])) == 0;
    return gs_memeq_long(p, q, n);
}

/* ---------------------------------------------------------------------------
   Integer semantics (§6.2): every operation runs at its operands' type. The
   operations compute wide (so wrap is defined in C), truncate back, and — when
   the generated C is compiled with -DGS_DEBUG=1 — abort when the wide result
   does not fit the type. Shifts mask their count to the width; division is
   zero-checked always.

   In a release build every operation is a macro whose body is the
   expression the debug function would have returned. An optimizing backend
   inlines either form to the same instruction, but a backend that does not
   inline (libtcc, or any -O0 build) would otherwise pay a call for every
   arithmetic operation in the program — which measured as 13-37% of total
   runtime across the benchmarks.

   The signed types' add, sub, mul and neg also take the file and line of the
   operation, for the debug build's overflow message; the release macros
   drop them unevaluated. */

/* Division and modulo, both builds: the zero check is not optional, `%` is
   Euclidean, and i64.min / -1 aborts. They are macros for the reason the
   other operations are, but each names its operands more than once, so the
   compiler passes side-effect-free ones (as GS_IDX's index); a signed
   modulo also takes t, an int64_t of the caller's that holds the C
   remainder while its sign is fixed. Operands convert to the operation's
   type first, as a function's parameters would. Only the debug build's
   narrow signed division, which also checks that the quotient fits (-128 /
   -1 in i8), is a function. */
#define GS_DIVU(T, a, b, f, l) \
    ((T)(b) ? (T)((T)(a) / (T)(b)) : (gs_divfail((f), (l)), (T)0))
#define GS_MODU(T, a, b, f, l) \
    ((T)(b) ? (T)((T)(a) % (T)(b)) : (gs_divfail((f), (l)), (T)0))
#define GS_DIVS(T, a, b, f, l) \
    ((T)(b) ? (T)((int64_t)(T)(a) / (int64_t)(T)(b)) : (gs_divfail((f), (l)), (T)0))
#define GS_MODS(T, t, a, b, f, l) \
    ((T)(b) == 0 ? (gs_divfail((f), (l)), (T)0) \
     : (T)(((t) = (int64_t)(T)(a) % (int64_t)(T)(b)) < 0 \
               ? (t) + ((T)(b) < 0 ? -(int64_t)(T)(b) : (int64_t)(T)(b)) : (t)))

#define gs_div_u8(a, b, f, l)  GS_DIVU(uint8_t, a, b, f, l)
#define gs_div_u16(a, b, f, l) GS_DIVU(uint16_t, a, b, f, l)
#define gs_div_u32(a, b, f, l) GS_DIVU(uint32_t, a, b, f, l)
#define gs_div_u64(a, b, f, l) GS_DIVU(uint64_t, a, b, f, l)
#define gs_mod_u8(a, b, f, l)  GS_MODU(uint8_t, a, b, f, l)
#define gs_mod_u16(a, b, f, l) GS_MODU(uint16_t, a, b, f, l)
#define gs_mod_u32(a, b, f, l) GS_MODU(uint32_t, a, b, f, l)
#define gs_mod_u64(a, b, f, l) GS_MODU(uint64_t, a, b, f, l)
#define gs_mod_i8(t, a, b, f, l)  GS_MODS(int8_t, t, a, b, f, l)
#define gs_mod_i16(t, a, b, f, l) GS_MODS(int16_t, t, a, b, f, l)
#define gs_mod_i32(t, a, b, f, l) GS_MODS(int32_t, t, a, b, f, l)
#define gs_div_i64(a, b, f, l) \
    ((int64_t)(b) == 0 ? (gs_divfail((f), (l)), (int64_t)0) \
     : (int64_t)(a) == INT64_MIN && (int64_t)(b) == -1 ? (gs_divovf((f), (l)), (int64_t)0) \
     : (int64_t)(a) / (int64_t)(b))
/* i64.min % -1 would trap, and is exactly 0 as every x % -1 is; |b| is
   unsigned, so a divisor of i64.min (unrepresentable negated) works. */
#define gs_mod_i64(t, a, b, f, l) \
    ((int64_t)(b) == 0 ? (gs_divfail((f), (l)), (int64_t)0) \
     : (int64_t)(b) == -1 ? (int64_t)0 \
     : ((t) = (int64_t)(a) % (int64_t)(b)) < 0 \
         ? (int64_t)((uint64_t)(t) + ((int64_t)(b) < 0 ? 0u - (uint64_t)(int64_t)(b) \
                                                       : (uint64_t)(int64_t)(b))) \
         : (t))

/* C compiler bug workaround [clang-uniform-division] (test/cc_bugs/README.md).
   GS_DIVQ(T, q): the result q, of type T, of a division by a divisor that is
   not a literal. LLVM's loop vectorizer, in clang 17 through at least 23 (and
   differently in 4 through 11), miscompiles a division whose operands are the
   same in every iteration but that only some iterations do, where the result
   feeds an address: the vector loop uses lane 0's result for all lanes, and
   computes it only when lane 0 does the division
   (test/cc_bugs/clang_uniform_division_report.md). The empty asm is an
   instruction it cannot vectorize, so it leaves alone a loop that still
   divides inside;
   where every iteration does the same division, LICM takes division and asm
   out of the loop before the vectorizer runs, and the loop vectorizes as
   before. A division by a literal does not need it, as the vectorizer
   computes one in every lane; a divisor that becomes a constant only once
   clang inlines a call keeps it, and the loop around it stays scalar. Apple's
   clang numbers its versions its own way, so every one is taken to be
   affected. */
#if defined(__clang__) && !defined(__TINYC__) && \
    (__clang_major__ < 12 || __clang_major__ > 16 || defined(__apple_build_version__))
#define GS_DIVQ(T, q) (__extension__({ T gs_q_ = (q); __asm__("" : "+r"(gs_q_)); gs_q_; }))
#else
#define GS_DIVQ(T, q) (q)
#endif

#if GS_DEBUG
#define GS_DIVOPS_S(SFX, T, MIN, MAX) \
static T gs_div_##SFX(T a, T b, const char *file, int line) { \
    if (b == 0) gs_divfail(file, line); \
    int64_t r = (int64_t)a / (int64_t)b; \
    if (r < (MIN) || r > (MAX)) gs_ovf(a, "/", b, #SFX, file, line); \
    return (T)r; }
GS_DIVOPS_S(i8, int8_t, -128, 127)
GS_DIVOPS_S(i16, int16_t, -32768, 32767)
GS_DIVOPS_S(i32, int32_t, INT32_MIN, INT32_MAX)
#else
#define gs_div_i8(a, b, f, l)  GS_DIVS(int8_t, a, b, f, l)
#define gs_div_i16(a, b, f, l) GS_DIVS(int16_t, a, b, f, l)
#define gs_div_i32(a, b, f, l) GS_DIVS(int32_t, a, b, f, l)
#endif

#if GS_DEBUG

/* Signed narrow types (8/16/32 bits): 64-bit signed math covers every
   intermediate result. */
#define GS_INTOPS_S(SFX, T, MIN, MAX, BITS) \
static T gs_add_##SFX(T a, T b, const char *file, int line) { \
    int64_t r = (int64_t)a + (int64_t)b; \
    if (r < MIN || r > MAX) gs_ovf(a, "+", b, #SFX, file, line); \
    return (T)r; } \
static T gs_sub_##SFX(T a, T b, const char *file, int line) { \
    int64_t r = (int64_t)a - (int64_t)b; \
    if (r < MIN || r > MAX) gs_ovf(a, "-", b, #SFX, file, line); \
    return (T)r; } \
static T gs_mul_##SFX(T a, T b, const char *file, int line) { \
    int64_t r = (int64_t)a * (int64_t)b; \
    if (r < MIN || r > MAX) gs_ovf(a, "*", b, #SFX, file, line); \
    return (T)r; } \
static T gs_neg_##SFX(T a, const char *file, int line) { \
    int64_t r = -(int64_t)a; \
    if (r < MIN || r > MAX) gs_ovf_neg(a, #SFX, file, line); \
    return (T)r; } \
static T gs_shl_##SFX(T a, int64_t n) { \
    return (T)((uint64_t)a << (n & (BITS - 1))); } \
static T gs_shr_##SFX(T a, int64_t n) { \
    return (T)((int64_t)a >> (n & (BITS - 1))); }

/* Unsigned types wrap modulo 2^width by definition (§6.2) in every build:
   plain C unsigned arithmetic, truncated back to the width. */
#define GS_INTOPS_U(SFX, T, MAX, BITS) \
static T gs_add_##SFX(T a, T b) { return (T)(a + b); } \
static T gs_sub_##SFX(T a, T b) { return (T)(a - b); } \
static T gs_mul_##SFX(T a, T b) { return (T)((uint64_t)a * (uint64_t)b); } \
static T gs_shl_##SFX(T a, int64_t n) { \
    return (T)((uint64_t)a << (n & (BITS - 1))); } \
static T gs_shr_##SFX(T a, int64_t n) { \
    return (T)((uint64_t)a >> (n & (BITS - 1))); }

GS_INTOPS_S(i8,  int8_t,  -128, 127, 8)
GS_INTOPS_S(i16, int16_t, -32768, 32767, 16)
GS_INTOPS_S(i32, int32_t, INT32_MIN, INT32_MAX, 32)
GS_INTOPS_U(u8,  uint8_t,  255u, 8)
GS_INTOPS_U(u16, uint16_t, 65535u, 16)
GS_INTOPS_U(u32, uint32_t, 4294967295u, 32)

/* The 64-bit types detect overflow on the value itself. */
static int64_t gs_add_i64(int64_t a, int64_t b, const char *file, int line) {
    int64_t r = (int64_t)((uint64_t)a + (uint64_t)b);
    if (((a ^ r) & (b ^ r)) < 0) gs_ovf(a, "+", b, "i64", file, line);
    return r;
}
static int64_t gs_sub_i64(int64_t a, int64_t b, const char *file, int line) {
    int64_t r = (int64_t)((uint64_t)a - (uint64_t)b);
    if (((a ^ b) & (a ^ r)) < 0) gs_ovf(a, "-", b, "i64", file, line);
    return r;
}
static int64_t gs_mul_i64(int64_t a, int64_t b, const char *file, int line) {
    int64_t r = (int64_t)((uint64_t)a * (uint64_t)b);
    if (a && b &&
        ((a == -1 && b == INT64_MIN) || (b == -1 && a == INT64_MIN) || r / b != a))
        gs_ovf(a, "*", b, "i64", file, line);
    return r;
}
static int64_t gs_neg_i64(int64_t a, const char *file, int line) {
    if (a == INT64_MIN) gs_ovf_neg(a, "i64", file, line);
    return (int64_t)(0u - (uint64_t)a);
}
static int64_t gs_shl_i64(int64_t a, int64_t n) {
    return (int64_t)((uint64_t)a << (n & 63));
}
static int64_t gs_shr_i64(int64_t a, int64_t n) { return a >> (n & 63); }
static uint64_t gs_add_u64(uint64_t a, uint64_t b) { return a + b; }
static uint64_t gs_sub_u64(uint64_t a, uint64_t b) { return a - b; }
static uint64_t gs_mul_u64(uint64_t a, uint64_t b) { return a * b; }
static uint64_t gs_shl_u64(uint64_t a, int64_t n) { return a << (n & 63); }
static uint64_t gs_shr_u64(uint64_t a, int64_t n) { return a >> (n & 63); }

#else  /* release: each operation is the expression the function returned */

#define gs_add_i8(a, b, f, l)  ((int8_t)((int64_t)(a) + (int64_t)(b)))
#define gs_sub_i8(a, b, f, l)  ((int8_t)((int64_t)(a) - (int64_t)(b)))
#define gs_mul_i8(a, b, f, l)  ((int8_t)((int64_t)(a) * (int64_t)(b)))
#define gs_neg_i8(a, f, l)     ((int8_t)(-(int64_t)(a)))
#define gs_shl_i8(a, n)  ((int8_t)((uint64_t)(a) << ((n) & 7)))
#define gs_shr_i8(a, n)  ((int8_t)((int64_t)(a) >> ((n) & 7)))

#define gs_add_i16(a, b, f, l) ((int16_t)((int64_t)(a) + (int64_t)(b)))
#define gs_sub_i16(a, b, f, l) ((int16_t)((int64_t)(a) - (int64_t)(b)))
#define gs_mul_i16(a, b, f, l) ((int16_t)((int64_t)(a) * (int64_t)(b)))
#define gs_neg_i16(a, f, l)    ((int16_t)(-(int64_t)(a)))
#define gs_shl_i16(a, n) ((int16_t)((uint64_t)(a) << ((n) & 15)))
#define gs_shr_i16(a, n) ((int16_t)((int64_t)(a) >> ((n) & 15)))

#define gs_add_i32(a, b, f, l) ((int32_t)((int64_t)(a) + (int64_t)(b)))
#define gs_sub_i32(a, b, f, l) ((int32_t)((int64_t)(a) - (int64_t)(b)))
#define gs_mul_i32(a, b, f, l) ((int32_t)((int64_t)(a) * (int64_t)(b)))
#define gs_neg_i32(a, f, l)    ((int32_t)(-(int64_t)(a)))
#define gs_shl_i32(a, n) ((int32_t)((uint64_t)(a) << ((n) & 31)))
#define gs_shr_i32(a, n) ((int32_t)((int64_t)(a) >> ((n) & 31)))

#define gs_add_u8(a, b)  ((uint8_t)((uint32_t)(a) + (uint32_t)(b)))
#define gs_sub_u8(a, b)  ((uint8_t)((uint32_t)(a) - (uint32_t)(b)))
#define gs_mul_u8(a, b)  ((uint8_t)((uint64_t)(a) * (uint64_t)(b)))
#define gs_shl_u8(a, n)  ((uint8_t)((uint64_t)(a) << ((n) & 7)))
#define gs_shr_u8(a, n)  ((uint8_t)((uint64_t)(a) >> ((n) & 7)))

#define gs_add_u16(a, b) ((uint16_t)((uint32_t)(a) + (uint32_t)(b)))
#define gs_sub_u16(a, b) ((uint16_t)((uint32_t)(a) - (uint32_t)(b)))
#define gs_mul_u16(a, b) ((uint16_t)((uint64_t)(a) * (uint64_t)(b)))
#define gs_shl_u16(a, n) ((uint16_t)((uint64_t)(a) << ((n) & 15)))
#define gs_shr_u16(a, n) ((uint16_t)((uint64_t)(a) >> ((n) & 15)))

#define gs_add_u32(a, b) ((uint32_t)((uint32_t)(a) + (uint32_t)(b)))
#define gs_sub_u32(a, b) ((uint32_t)((uint32_t)(a) - (uint32_t)(b)))
#define gs_mul_u32(a, b) ((uint32_t)((uint64_t)(a) * (uint64_t)(b)))
#define gs_shl_u32(a, n) ((uint32_t)((uint64_t)(a) << ((n) & 31)))
#define gs_shr_u32(a, n) ((uint32_t)((uint64_t)(a) >> ((n) & 31)))

#define gs_add_i64(a, b, f, l) ((int64_t)((uint64_t)(a) + (uint64_t)(b)))
#define gs_sub_i64(a, b, f, l) ((int64_t)((uint64_t)(a) - (uint64_t)(b)))
#define gs_mul_i64(a, b, f, l) ((int64_t)((uint64_t)(a) * (uint64_t)(b)))
#define gs_neg_i64(a, f, l)    ((int64_t)(0u - (uint64_t)(a)))
#define gs_shl_i64(a, n) ((int64_t)((uint64_t)(a) << ((n) & 63)))
#define gs_shr_i64(a, n) ((int64_t)((int64_t)(a) >> ((n) & 63)))

#define gs_add_u64(a, b) ((uint64_t)((uint64_t)(a) + (uint64_t)(b)))
#define gs_sub_u64(a, b) ((uint64_t)((uint64_t)(a) - (uint64_t)(b)))
#define gs_mul_u64(a, b) ((uint64_t)((uint64_t)(a) * (uint64_t)(b)))
#define gs_shl_u64(a, n) ((uint64_t)((uint64_t)(a) << ((n) & 63)))
#define gs_shr_u64(a, n) ((uint64_t)((uint64_t)(a) >> ((n) & 63)))

#endif  /* GS_DEBUG */

/* C compiler bug workaround [msvc-shifted-one-guard] (test/cc_bugs/README.md).
   DO NOT SIMPLIFY to a gs_shl_* or a plain `<<`: cl 19.51 then silently
   computes wrong results.
   GS_MSVC_BUG_SHL(T, SFX, a, n) is gs_shl_SFX(a, n), of type T, for a shift by
   anything but a literal. In a loop whose condition compares `1 << i`, cl
   19.51 keeps the shifted value in a register that it doubles each time
   around, and the test of whether the loop runs at all reads that register
   before it is set to 1, so the loop may end at once. It takes `1 << i` for
   that also where the 1 comes out of an inlined call. The intrinsic is the
   same shl instruction, but is not one of the shifts cl does that to. */
#if defined(_MSC_VER) && _MSC_VER == 1951 && defined(_M_X64) && !defined(__clang__)
unsigned __int64 __ll_lshift(unsigned __int64, int);
#pragma intrinsic(__ll_lshift)
#define GS_MSVC_BUG_SHL(T, SFX, a, n) \
    ((T)__ll_lshift((uint64_t)(a), (int)((n) & (int64_t)(sizeof(T) * 8 - 1))))
#else
#define GS_MSVC_BUG_SHL(T, SFX, a, n) gs_shl_##SFX(a, n)
#endif

/* Unsigned division by a divisor a loop does not change, in libdivide's
   form: computed once before the loop (gs_divu_gen), x / d is then the high
   half of a product, adjusted where GS_DIVU_ADD is in `more` and shifted
   (gs_divu_q). A zero divisor, and a C compiler without 128-bit products,
   get GS_DIVU_NONE, and their divisions the plain operator, which reports a
   zero divisor where the division is. */
#define GS_DIVU_NONE 255
#define GS_DIVU_ADD 64
#define GS_DIVU_SHIFT 63
#if defined(__TINYC__)
#define GS_HAVE_U128 0
#elif defined(__SIZEOF_INT128__)
#define GS_HAVE_U128 1
static uint64_t gs_mulhi_u64(uint64_t a, uint64_t b) {
    return (uint64_t)(((unsigned __int128)a * b) >> 64);
}
/* (hi * 2^64) / d and its remainder, for hi < d. Clang targeting the
   Microsoft ABI links no 128-bit division routine, so x86-64 divides with
   the instruction itself. */
static uint64_t gs_div128_u64(uint64_t hi, uint64_t d, uint64_t *rem) {
#if defined(__x86_64__)
    uint64_t q, r;
    __asm__("divq %[d]" : "=a"(q), "=d"(r) : [d] "r"(d), "a"((uint64_t)0), "d"(hi));
    *rem = r;
    return q;
#else
    unsigned __int128 n = (unsigned __int128)hi << 64;
    *rem = (uint64_t)(n % d);
    return (uint64_t)(n / d);
#endif
}
#elif defined(_MSC_VER) && _MSC_VER >= 1920 && defined(_M_X64)
#include <intrin.h>
#define GS_HAVE_U128 1
static uint64_t gs_mulhi_u64(uint64_t a, uint64_t b) { return __umulh(a, b); }
static uint64_t gs_div128_u64(uint64_t hi, uint64_t d, uint64_t *rem) {
    return _udiv128(hi, 0, d, rem);
}
#else
#define GS_HAVE_U128 0
#endif

static uint64_t gs_divu_gen(uint64_t d, uint8_t *more) {
#if GS_HAVE_U128
    int k = 63;
    uint64_t rem, m;
    if (d == 0) { *more = GS_DIVU_NONE; return 0; }
    while (!(d >> k)) k--;
    if (!(d & (d - 1))) { *more = (uint8_t)k; return 0; }
    /* floor(2^(64+k) / d), which fits since d > 2^k; then the smallest
       power that works, or the 65-bit form one past it. */
    m = gs_div128_u64((uint64_t)1 << k, d, &rem);
    if (d - rem < ((uint64_t)1 << k)) {
        *more = (uint8_t)k;
    } else {
        uint64_t twice = rem + rem;
        m += m;
        if (twice >= d || twice < rem) m++;
        *more = (uint8_t)(k | GS_DIVU_ADD);
    }
    return m + 1;
#else
    (void)d;
    *more = GS_DIVU_NONE;
    return 0;
#endif
}

static uint64_t gs_divu_q(uint64_t x, uint64_t magic, uint8_t more) {
#if GS_HAVE_U128
    uint64_t q;
    if (!magic) return x >> more;
    q = gs_mulhi_u64(magic, x);
    if (more & GS_DIVU_ADD) return (((x - q) >> 1) + q) >> (more & GS_DIVU_SHIFT);
    return q >> more;
#else
    (void)magic;
    return x >> more;   /* Never called: GS_DIVU_NONE takes the operator. */
#endif
}

/* The same for a dividend and divisor that fit in 32 bits, with a 32-bit
   magic: x / d is the high half of a 32x32 product, which a C compiler
   vectorizes where it keeps the 64x64 one scalar, and which needs no
   128-bit arithmetic, so only a zero divisor gets GS_DIVU_NONE. */
static uint32_t gs_divu32_gen(uint32_t d, uint8_t *more) {
    int k = 31;
    uint64_t n;
    uint32_t m, rem;
    if (d == 0) { *more = GS_DIVU_NONE; return 0; }
    while (!(d >> k)) k--;
    if (!(d & (d - 1))) { *more = (uint8_t)k; return 0; }
    n = (uint64_t)1 << (32 + k);
    m = (uint32_t)(n / d);
    rem = (uint32_t)(n % d);
    if (d - rem < ((uint32_t)1 << k)) {
        *more = (uint8_t)k;
    } else {
        uint32_t twice = rem + rem;
        m += m;
        if (twice >= d || twice < rem) m++;
        *more = (uint8_t)(k | GS_DIVU_ADD);
    }
    return m + 1;
}

static uint32_t gs_divu32_q(uint32_t x, uint32_t magic, uint8_t more) {
    uint32_t q;
    if (!magic) return x >> more;
    q = (uint32_t)(((uint64_t)magic * x) >> 32);
    if (more & GS_DIVU_ADD) return (((x - q) >> 1) + q) >> (more & GS_DIVU_SHIFT);
    return q >> more;
}

/* `as!` float-to-int: truncate toward zero, wrap modulo 2^64 (§6.3). Defined
   the same on every platform, unlike a raw C cast of an out-of-range value.
   A value lies in the i64 range exactly when its truncation does, and there
   the C cast truncates by itself (one hardware conversion, where trunc() is
   a libm call on baseline x86-64), so only NaN and the values beyond the
   range take the wrap, out of line. */
static GS_NOINLINE int64_t gs_f2iwrap_slow(double d) {
    if (!(d > -INFINITY && d < INFINITY)) return 0;
    d = fmod(trunc(d), 18446744073709551616.0);
    if (d < 0) d += 18446744073709551616.0;
    return (int64_t)(uint64_t)d;
}
static int64_t gs_f2iwrap(double d) {
    if (d >= -9223372036854775808.0 && d < 9223372036854775808.0) return (int64_t)d;
    return gs_f2iwrap_slow(d);
}

/* `as` conversion checks (§6.3): abort in debug builds whenever the
   conversion would change the value, naming the value, the target type and
   the cast's file and line; identity/plain casts in release, which drop all
   three unevaluated. A conversion to a float is a plain C cast in every build
   and has none. */
#if GS_DEBUG

static int64_t gs_rangechk(int64_t v, int64_t lo, int64_t hi, const char *type,
                           const char *file, int line) {
    if (v < lo || v > hi) gs_asfail_i("out of range", v, type, file, line);
    return v;
}
static uint64_t gs_rangechk_u(uint64_t v, uint64_t hi, const char *type, const char *file,
                              int line) {
    if (v > hi) gs_asfail_u("out of range", v, type, file, line);
    return v;
}
/* To a signed type or a narrower unsigned one, whose range is lo..hi. */
static int64_t gs_f2ichk(double d, int f32, int64_t lo, int64_t hi, const char *type,
                         const char *file, int line) {
    if (!(d >= -9223372036854775808.0 && d < 9223372036854775808.0))
        gs_asfail_f("out of range", d, f32, type, file, line);
    int64_t v = (int64_t)d;
    if (v < lo || v > hi) gs_asfail_f("out of range", d, f32, type, file, line);
    if ((double)v != d) gs_asfail_f("changes the value", d, f32, type, file, line);
    return v;
}
static uint64_t gs_f2uchk(double d, int f32, const char *file, int line) {
    if (!(d >= 0 && d < 18446744073709551616.0))
        gs_asfail_f("out of range", d, f32, "u64", file, line);
    uint64_t v = (uint64_t)d;
    if ((double)v != d) gs_asfail_f("changes the value", d, f32, "u64", file, line);
    return v;
}
#define GS_RANGE(v, lo, hi, t, f, l) gs_rangechk((v), (lo), (hi), (t), (f), (l))
#define GS_RANGE_U(v, hi, t, f, l)   gs_rangechk_u((v), (hi), (t), (f), (l))
#define GS_F2I(d, s, lo, hi, t, f, l) gs_f2ichk((d), (s), (lo), (hi), (t), (f), (l))
#define GS_F2U(d, s, f, l)            gs_f2uchk((d), (s), (f), (l))

#else

#define GS_RANGE(v, lo, hi, t, f, l) (v)
#define GS_RANGE_U(v, hi, t, f, l)   (v)
/* Deterministic truncation in release too. */
#define GS_F2I(d, s, lo, hi, t, f, l) gs_f2iwrap(d)
#define GS_F2U(d, s, f, l)            ((uint64_t)gs_f2iwrap(d))

#endif

/* ---------------------------------------------------------------------------
   Lanes (§11.3): a `simd for` whose body the compiler lowered itself
   (codegen_spmd.h) runs GS_VW(U) consecutive iterations at once, a lane
   each, as C over the vocabulary below. T is an element type (i8 ... u64,
   f32, f64) and U the loop's lane unit in bits, the width whose lanes fill
   one register: a loop of unit 32 has 256 / 32 lanes under AVX2, and an i64
   in it is a vector of two registers. GS_V(T, U) is the vector type and
   GS_VM(U) a mask, a vector of signed integers of the unit's width that are
   all ones or zero per lane. Every operation computes in each lane what the
   scalar operation computes (§6.2, §6.3), so the lowered loop leaves what
   the scalar loop leaves, which is the loop under every compiler without
   this vocabulary (GS_SPMD 0: TinyCC), in a debug build, and for the
   iterations a whole vector does not cover.

   This implementation is GCC's vector extensions, under clang and gcc: one
   generic definition per operation, and a vector wider than the target's
   registers is the C compiler's to split. gcc gets its own definitions of
   three, where its code for the generic one is far behind clang's: the
   compares, gs_vany and, on x86, gs_vsel (bench/spmd/GCC.md has the
   measurements). The vectors are locals of the
   function the loop is in and values inside these macros, never a parameter
   or a result (the note on GS_VEC above). The macros name their arguments
   more than once, so the compiler passes names and constants.

   The other implementation is x86 intrinsics (runtime_lanes.h, which the
   compiler puts after this file in a program with a lowered loop): MSVC's,
   which has no vector extensions, and gcc's on x86-64, whose code for these
   falls far behind clang's where values are wider than the lane unit or
   elements are structs (bench/spmd/GCC.md). -DGS_SPMD_INTRIN=0 or 1 picks
   the other under gcc and clang. */
#if !defined(GS_SPMD_INTRIN) && !defined(__TINYC__) && \
    ((defined(_MSC_VER) && !defined(__clang__) && defined(_M_X64)) || \
     (defined(__GNUC__) && !defined(__clang__) && defined(__x86_64__)))
#define GS_SPMD_INTRIN 1
#endif
#if GS_SPMD_INTRIN && !(defined(_M_X64) || defined(__x86_64__))
#undef GS_SPMD_INTRIN
#endif
#ifndef GS_SPMD
#define GS_SPMD 1
#endif
#if GS_DEBUG || defined(__TINYC__) || !(defined(__clang__) || defined(__GNUC__) || GS_SPMD_INTRIN)
#undef GS_SPMD
#define GS_SPMD 0
#endif

/* Clang, whose own vectorizer is as good as the lanes at a sum, a minimum or
   a count of whole numbers over code without a loop: it keeps those
   (Spmd::When). */
#if defined(__clang__)
#define GS_SPMD_CLANG 1
#else
#define GS_SPMD_CLANG 0
#endif

/* On the scalar loop that runs the iterations a lowered loop's vectors left
   over, fewer than a vector's: the C compiler's own vectorizer has nothing
   to gain there. */
#if GS_SPMD && defined(__clang__)
#define GS_SPMD_REST _Pragma("clang loop vectorize(disable)")
#else
#define GS_SPMD_REST
#endif

#if GS_SPMD && !GS_SPMD_INTRIN
/* gcc on x86, which takes a few operations from <immintrin.h>. */
#if !defined(__clang__) && (defined(__x86_64__) || defined(__i386__)) && defined(__SSE2__)
#define GS_VGCCX86 1
#include <immintrin.h>
#else
#define GS_VGCCX86 0
#endif
/* The register width lanes are counted in: the translation unit's, and in a
   simd fn's version that version's (EmitSimdVersions redefines GS_VBITS). */
#if GS_SIMD_BASE >= 2
#define GS_VBITS_BASE 512
#elif GS_SIMD_BASE >= 1
#define GS_VBITS_BASE 256
#else
#define GS_VBITS_BASE 128
#endif
#define GS_VBITS GS_VBITS_BASE
#define GS_VW_128_8 16
#define GS_VW_128_16 8
#define GS_VW_128_32 4
#define GS_VW_128_64 2
#define GS_VW_256_8 32
#define GS_VW_256_16 16
#define GS_VW_256_32 8
#define GS_VW_256_64 4
#define GS_VW_512_8 64
#define GS_VW_512_16 32
#define GS_VW_512_32 16
#define GS_VW_512_64 8
#define GS_VW(U) GS_CAT(GS_CAT(GS_VW_, GS_VBITS), _##U)

/* gs_v<T>x<W>, and gs_va<T>x<W> for a load or store at any address. Under
   clang also gs_ve<T>x<W>, the same vector as an OpenCL one, the kind whose
   `?:` it takes in C (gs_vsel). */
#if defined(__clang__)
#define GS_VDEFE(T, CT, W) typedef CT gs_ve##T##x##W __attribute__((ext_vector_type(W)));
#else
#define GS_VDEFE(T, CT, W)
#endif
#define GS_VDEFT(T, CT, W) \
    typedef CT gs_v##T##x##W __attribute__((vector_size(sizeof(CT) * W))); \
    typedef CT gs_va##T##x##W __attribute__((vector_size(sizeof(CT) * W), aligned(1), may_alias)); \
    GS_VDEFE(T, CT, W)
#define GS_VDEFW(W) \
    GS_VDEFT(i8, int8_t, W) GS_VDEFT(u8, uint8_t, W) GS_VDEFT(i16, int16_t, W) \
    GS_VDEFT(u16, uint16_t, W) GS_VDEFT(i32, int32_t, W) GS_VDEFT(u32, uint32_t, W) \
    GS_VDEFT(i64, int64_t, W) GS_VDEFT(u64, uint64_t, W) GS_VDEFT(f32, float, W) \
    GS_VDEFT(f64, double, W)
GS_VDEFW(2) GS_VDEFW(4) GS_VDEFW(8) GS_VDEFW(16) GS_VDEFW(32) GS_VDEFW(64)
#define GS_V(T, U) GS_CAT(gs_v##T##x, GS_VW(U))
#define GS_VA(T, U) GS_CAT(gs_va##T##x, GS_VW(U))
/* GS_V of a type some macro below names: its argument expands first. */
#define GS_VX(T, U) GS_V(T, U)
#define GS_VM(U) GS_VX(GS_VMT_##U, U)
#define GS_VMT_8 i8
#define GS_VMT_16 i16
#define GS_VMT_32 i32
#define GS_VMT_64 i64

/* Per element type: its C type, its kind (signed, unsigned, float), its
   width, the unsigned type signed arithmetic wraps in, and the signed
   integer type as wide, whose vectors hold its lanes' bits. */
#define GS_VC_i8 int8_t
#define GS_VC_u8 uint8_t
#define GS_VC_i16 int16_t
#define GS_VC_u16 uint16_t
#define GS_VC_i32 int32_t
#define GS_VC_u32 uint32_t
#define GS_VC_i64 int64_t
#define GS_VC_u64 uint64_t
#define GS_VC_f32 float
#define GS_VC_f64 double
/* gs_vs<T>: a T at any address, which a field of an element is (structs
   are packed). */
#define GS_VDEFS(T) typedef GS_VC_##T gs_vs##T __attribute__((aligned(1), may_alias));
GS_VDEFS(i8) GS_VDEFS(u8) GS_VDEFS(i16) GS_VDEFS(u16) GS_VDEFS(i32) GS_VDEFS(u32)
GS_VDEFS(i64) GS_VDEFS(u64) GS_VDEFS(f32) GS_VDEFS(f64)
#define GS_VK_i8 ks
#define GS_VK_u8 ku
#define GS_VK_i16 ks
#define GS_VK_u16 ku
#define GS_VK_i32 ks
#define GS_VK_u32 ku
#define GS_VK_i64 ks
#define GS_VK_u64 ku
#define GS_VK_f32 kf
#define GS_VK_f64 kf
#define GS_VB_i8 8
#define GS_VB_u8 8
#define GS_VB_i16 16
#define GS_VB_u16 16
#define GS_VB_i32 32
#define GS_VB_u32 32
#define GS_VB_i64 64
#define GS_VB_u64 64
#define GS_VB_f32 32
#define GS_VB_f64 64
#define GS_VUT_i8 u8
#define GS_VUT_u8 u8
#define GS_VUT_i16 u16
#define GS_VUT_u16 u16
#define GS_VUT_i32 u32
#define GS_VUT_u32 u32
#define GS_VUT_i64 u64
#define GS_VUT_u64 u64
#define GS_VIT_i8 i8
#define GS_VIT_u8 i8
#define GS_VIT_i16 i16
#define GS_VIT_u16 i16
#define GS_VIT_i32 i32
#define GS_VIT_u32 i32
#define GS_VIT_i64 i64
#define GS_VIT_u64 i64
#define GS_VIT_f32 i32
#define GS_VIT_f64 i64
/* A macro chosen by T's kind. */
#define GS_VD(p, T) GS_CAT(p, GS_VK_##T)
/* The vector of T's unsigned twin, and of the signed integers as wide. */
#define GS_VUN(T, U) GS_VX(GS_VUT_##T, U)
#define GS_VIN(T, U) GS_VX(GS_VIT_##T, U)

#define GS_VREP2(x) x, x
#define GS_VREP4(x) GS_VREP2(x), GS_VREP2(x)
#define GS_VREP8(x) GS_VREP4(x), GS_VREP4(x)
#define GS_VREP16(x) GS_VREP8(x), GS_VREP8(x)
#define GS_VREP32(x) GS_VREP16(x), GS_VREP16(x)
#define GS_VREP64(x) GS_VREP32(x), GS_VREP32(x)
#define GS_VIOTA2 0, 1
#define GS_VIOTA4 GS_VIOTA2, 2, 3
#define GS_VIOTA8 GS_VIOTA4, 4, 5, 6, 7
#define GS_VIOTA16 GS_VIOTA8, 8, 9, 10, 11, 12, 13, 14, 15
#define GS_VIOTA32 \
    GS_VIOTA16, 16, 17, 18, 19, 20, 21, 22, 23, 24, 25, 26, 27, 28, 29, 30, 31
#define GS_VIOTA64 \
    GS_VIOTA32, 32, 33, 34, 35, 36, 37, 38, 39, 40, 41, 42, 43, 44, 45, 46, 47, 48, 49, 50, 51, \
    52, 53, 54, 55, 56, 57, 58, 59, 60, 61, 62, 63

/* x in every lane; lane l holding l; zero. gs_vconst is gs_vsplat of a
   literal that is not zero at T; a float splat that may be zero, the layer
   in intrinsics spells another way for MSVC (runtime_lanes.h): C compiler
   bug [msvc-add-zero] of test/cc_bugs/README.md. */
#define gs_vsplat(T, U, x) ((GS_V(T, U)){ GS_CAT(GS_VREP, GS_VW(U))(x) })
#define gs_vconst(T, U, k) gs_vsplat(T, U, k)
#define gs_viota(T, U) ((GS_V(T, U)){ GS_CAT(GS_VIOTA, GS_VW(U)) })
#define gs_vzero(T, U) ((GS_V(T, U)){ 0 })
/* Lane l holding b + l * s at T, an integer type, wrapping as T does. */
#define gs_vlin(T, U, b, s) \
    ((GS_V(T, U))(gs_vsplat(GS_VUT_##T, U, (GS_CAT(GS_VC_, GS_VUT_##T))(b)) + \
                  gs_viota(GS_VUT_##T, U) * (GS_CAT(GS_VC_, GS_VUT_##T))(s)))
/* The same as the float F the i64 values b + l * s convert to: through i32
   where every lane fits one, which converts the same values with the one
   conversion every instruction set has. */
#define gs_vlin2f(F, U, b, s) \
    (__extension__({ \
        int64_t gs_b_ = (b), gs_s_ = (s); \
        GS_V(F, U) gs_r_; \
        if (gs_b_ >= -2147483647 - 1 && gs_b_ <= 2147483647 && \
            gs_b_ + (GS_VW(U) - 1) * gs_s_ >= -2147483647 - 1 && \
            gs_b_ + (GS_VW(U) - 1) * gs_s_ <= 2147483647) \
            gs_r_ = __builtin_convertvector(gs_vlin(i32, U, gs_b_, gs_s_), GS_V(F, U)); \
        else \
            gs_r_ = __builtin_convertvector(gs_vlin(i64, U, gs_b_, gs_s_), GS_V(F, U)); \
        gs_r_; }))

/* Masks. */
#define gs_vmfalse(U) ((GS_VM(U)){ 0 })
#define gs_vmtrue(U) (~gs_vmfalse(U))
#define gs_vmsplat(U, c) ((GS_VM(U)){ GS_CAT(GS_VREP, GS_VW(U))(-((c) != 0)) })
#define gs_vmand(U, a, b) ((a) & (b))
#define gs_vmor(U, a, b) ((a) | (b))
#define gs_vmxor(U, a, b) ((a) ^ (b))
#define gs_vmnot(U, a) (~(a))
#define gs_vmandn(U, a, b) ((a) & ~(b))
#define gs_vmsel(U, m, a, b) (((a) & (m)) | ((b) & ~(m)))
#if defined(__clang__)
#define gs_vany(U, m) (__builtin_reduce_or(m) != 0)
#elif GS_VGCCX86
/* gcc makes the loop below an or of shuffled halves, eight instructions
   before the branch at 256 bits where one test does. */
#define GS_VANY_512(m) \
    (__extension__({ __m512i gs_vany_ = (__m512i)(m); _mm512_test_epi64_mask(gs_vany_, gs_vany_) != 0; }))
#define GS_VANY_256(m) \
    (__extension__({ __m256i gs_vany_ = (__m256i)(m); !_mm256_testz_si256(gs_vany_, gs_vany_); }))
#if defined(__SSE4_1__)
#define GS_VANY_128(m) \
    (__extension__({ __m128i gs_vany_ = (__m128i)(m); !_mm_testz_si128(gs_vany_, gs_vany_); }))
#else
#define GS_VANY_128(m) (_mm_movemask_epi8((__m128i)(m)) != 0)
#endif
#define gs_vany(U, m) GS_CAT(GS_VANY_, GS_VBITS)(m)
#else
#define gs_vany(U, m) \
    (__extension__({ \
        GS_VM(U) gs_m_ = (m); \
        int gs_r_ = 0; \
        for (int gs_l_ = 0; gs_l_ < GS_VW(U); gs_l_++) gs_r_ |= gs_m_[gs_l_] != 0; \
        gs_r_; }))
#endif

/* Arithmetic at T. A signed integer's wraps (§6.2), so it is computed on
   the unsigned lanes; a shift count is taken modulo the width. */
#define GS_VBIN_kf(T, U, op, a, b) ((a) op (b))
#define GS_VBIN_ku(T, U, op, a, b) ((a) op (b))
#define GS_VBIN_ks(T, U, op, a, b) ((GS_V(T, U))((GS_VUN(T, U))(a) op (GS_VUN(T, U))(b)))
#define gs_vadd(T, U, a, b) GS_VD(GS_VBIN_, T)(T, U, +, a, b)
#define gs_vsub(T, U, a, b) GS_VD(GS_VBIN_, T)(T, U, -, a, b)
#define gs_vmul(T, U, a, b) GS_VD(GS_VBIN_, T)(T, U, *, a, b)
#define gs_vdiv(T, U, a, b) ((a) / (b))
#define GS_VNEG_kf(T, U, a) (-(a))
#define GS_VNEG_ku(T, U, a) (-(a))
#define GS_VNEG_ks(T, U, a) ((GS_V(T, U))(-(GS_VUN(T, U))(a)))
#define gs_vneg(T, U, a) GS_VD(GS_VNEG_, T)(T, U, a)
#define gs_vand(T, U, a, b) ((a) & (b))
#define gs_vor(T, U, a, b) ((a) | (b))
#define gs_vxor(T, U, a, b) ((a) ^ (b))
#define gs_vnot(T, U, a) (~(a))
#define gs_vshl(T, U, a, n) \
    ((GS_V(T, U))((GS_VUN(T, U))(a) << ((GS_VUN(T, U))(n) & (GS_VB_##T - 1))))
#define gs_vshr(T, U, a, n) ((a) >> ((n) & (GS_VB_##T - 1)))
/* Integer division (§6.2). gs_vdivk and gs_vmodk take a divisor d that is
   the same in every lane and neither 0 nor -1, which the compiler has seen
   to: one vector operation, the remainder Euclidean as the scalar one is.
   gs_vdivl and gs_vmodl divide lane by lane for the lanes of mask m, each as
   the scalar operation divides and checks. A float's remainder is fmod's. */
#define gs_vdivk(T, U, a, d) ((a) / gs_vsplat(T, U, d))
#define GS_VMODK_ku(T, U, a, d) ((a) % gs_vsplat(T, U, d))
#define GS_VMODK_ks(T, U, a, d) \
    (__extension__({ \
        GS_V(T, U) gs_r_ = (a) % gs_vsplat(T, U, d); \
        gs_vadd(T, U, gs_r_, \
                (GS_V(T, U))((gs_r_ < 0) & \
                             gs_vsplat(T, U, (GS_VC_##T)((d) < 0 ? 0u - (GS_CAT(GS_VC_, GS_VUT_##T))(d) \
                                                                 : (GS_CAT(GS_VC_, GS_VUT_##T))(d))))); }))
#define gs_vmodk(T, U, a, d) GS_VD(GS_VMODK_, T)(T, U, a, d)
#define GS_VMODL_ku(T, a, b, f, l) gs_mod_##T(a, b, f, l)
#define GS_VMODL_ks(T, a, b, f, l) gs_mod_##T(gs_t_, a, b, f, l)
#define gs_vdivl(T, U, a, b, m, f, l) \
    (__extension__({ \
        GS_V(T, U) gs_a_ = (a), gs_b_ = (b), gs_r_ = gs_vzero(T, U); \
        GS_VM(U) gs_m_ = (m); \
        for (int gs_l_ = 0; gs_l_ < GS_VW(U); gs_l_++) \
            if (gs_m_[gs_l_]) gs_r_[gs_l_] = gs_div_##T(gs_a_[gs_l_], gs_b_[gs_l_], (f), (l)); \
        gs_r_; }))
#define gs_vmodl(T, U, a, b, m, f, l) \
    (__extension__({ \
        GS_V(T, U) gs_a_ = (a), gs_b_ = (b), gs_r_ = gs_vzero(T, U); \
        GS_VM(U) gs_m_ = (m); \
        int64_t gs_t_ = 0; \
        (void)gs_t_; \
        for (int gs_l_ = 0; gs_l_ < GS_VW(U); gs_l_++) \
            if (gs_m_[gs_l_]) \
                gs_r_[gs_l_] = GS_VD(GS_VMODL_, T)(T, gs_a_[gs_l_], gs_b_[gs_l_], (f), (l)); \
        gs_r_; }))
#define GS_VFMOD_f32 fmodf
#define GS_VFMOD_f64 fmod
#define gs_vfmod(T, U, a, b) \
    (__extension__({ \
        GS_V(T, U) gs_a_ = (a), gs_b_ = (b), gs_r_; \
        for (int gs_l_ = 0; gs_l_ < GS_VW(U); gs_l_++) \
            gs_r_[gs_l_] = GS_VFMOD_##T(gs_a_[gs_l_], gs_b_[gs_l_]); \
        gs_r_; }))

/* Compares: a mask of the unit's width, whatever T's. gcc compares a vector
   wider than the target's registers (an i64 in a loop of unit 32) lane by
   lane in scalar code, a compare, a set and an insert each, so under gcc
   such a vector is compared a register at a time. */
#if defined(__clang__)
#define GS_VCMP(T, U, op, a, b) __builtin_convertvector((a) op (b), GS_VM(U))
#else
#define GS_VCMP(T, U, op, a, b) \
    (__extension__({ \
        GS_V(T, U) gs_vca_ = (a), gs_vcb_ = (b); \
        GS_VM(U) gs_vcm_; \
        if (sizeof gs_vca_ > GS_VBITS / 8) { \
            enum { gs_vcn_ = sizeof gs_vca_ > GS_VBITS / 8 ? sizeof gs_vca_ / (GS_VBITS / 8) : 1 }; \
            GS_VX(T, GS_VB_##T) gs_vcpa_[gs_vcn_], gs_vcpb_[gs_vcn_]; \
            GS_VIN(T, GS_VB_##T) gs_vcpr_[gs_vcn_]; \
            GS_VIN(T, U) gs_vcr_; \
            __builtin_memcpy(gs_vcpa_, &gs_vca_, sizeof gs_vca_); \
            __builtin_memcpy(gs_vcpb_, &gs_vcb_, sizeof gs_vcb_); \
            for (int gs_l_ = 0; gs_l_ < gs_vcn_; gs_l_++) \
                gs_vcpr_[gs_l_] = (GS_VIN(T, GS_VB_##T))(gs_vcpa_[gs_l_] op gs_vcpb_[gs_l_]); \
            __builtin_memcpy(&gs_vcr_, gs_vcpr_, sizeof gs_vcr_); \
            gs_vcm_ = __builtin_convertvector(gs_vcr_, GS_VM(U)); \
        } else { \
            gs_vcm_ = __builtin_convertvector(gs_vca_ op gs_vcb_, GS_VM(U)); \
        } \
        gs_vcm_; }))
#endif
#define gs_vlt(T, U, a, b) GS_VCMP(T, U, <, a, b)
#define gs_vle(T, U, a, b) GS_VCMP(T, U, <=, a, b)
#define gs_vgt(T, U, a, b) GS_VCMP(T, U, >, a, b)
#define gs_vge(T, U, a, b) GS_VCMP(T, U, >=, a, b)
#define gs_veq(T, U, a, b) GS_VCMP(T, U, ==, a, b)
#define gs_vne(T, U, a, b) GS_VCMP(T, U, !=, a, b)

/* a where the mask is set, b elsewhere, the mask brought to T's width: by
   bit operations, or under clang as an OpenCL vector's `?:`, which picks by
   each lane's sign bit. Which makes the better code depends on the
   registers. In 256 bits the `?:` is one blend whatever the mask came from,
   where clang makes a blend of the bit operations only if it can see every
   lane of the mask to be all ones or zero, which it cannot of a mask a loop
   carries (measured on a Mandelbrot row: 20.9 ms against 23.9). In 512 bits
   the bit operations are one ternary-logic instruction and the `?:` a mask
   register made of the vector first (12.5 ms against 16.5), and SSE2 has no
   blend at all (44.4 against 51.5). */
#define GS_VSELB(T, U, m, a, b) \
    ((GS_V(T, U))(((GS_VIN(T, U))(a) & __builtin_convertvector((m), GS_VIN(T, U))) | \
                  ((GS_VIN(T, U))(b) & ~__builtin_convertvector((m), GS_VIN(T, U)))))
#if defined(__clang__)
#define GS_VE(T, U) GS_CAT(gs_ve##T##x, GS_VW(U))
#define GS_VEX(T, U) GS_VE(T, U)
#define GS_VSELT(T, U, m, a, b) \
    ((GS_V(T, U))((GS_VEX(GS_VIT_##T, U))__builtin_convertvector((m), GS_VIN(T, U)) \
                      ? (GS_VE(T, U))(a) : (GS_VE(T, U))(b)))
#if (defined(__x86_64__) || defined(_M_X64) || defined(__i386__)) && !defined(__SSE4_1__)
#define GS_VSEL_128 GS_VSELB
#else
#define GS_VSEL_128 GS_VSELT
#endif
#define GS_VSEL_256 GS_VSELT
#define GS_VSEL_512 GS_VSELB
#define gs_vsel(T, U, m, a, b) GS_CAT(GS_VSEL_, GS_VBITS)(T, U, m, a, b)
#elif GS_VGCCX86
/* gcc makes the bit operations three in a row, and blends only by
   intrinsic: in 256 bits, and in 128 with SSE4.1, for a T as wide as the
   unit (a wider one spans registers, a narrower one part of one, and keeps
   the bit operations). gcc reads a blend as a select by the mask's sign,
   which it computes with a compare before the blend where several blends
   share one mask; the empty asm gives each blend a mask of its own, which
   it takes as it is (a Mandelbrot row under AVX2: 23.9 ms, clang 24.3,
   against 26.4 with the bit operations). */
#define GS_VSELW_8_8 S
#define GS_VSELW_16_16 S
#define GS_VSELW_32_32 S
#define GS_VSELW_64_64 S
#define GS_VSELW_8_16 B
#define GS_VSELW_8_32 B
#define GS_VSELW_8_64 B
#define GS_VSELW_16_8 B
#define GS_VSELW_16_32 B
#define GS_VSELW_16_64 B
#define GS_VSELW_32_8 B
#define GS_VSELW_32_16 B
#define GS_VSELW_32_64 B
#define GS_VSELW_64_8 B
#define GS_VSELW_64_16 B
#define GS_VSELW_64_32 B
#define GS_VSELWX(b, U) GS_VSELW_##b##_##U
#define GS_VSELWY(b, U) GS_VSELWX(b, U)
#define GS_VSEL_B GS_VSELB
#define GS_VSEL_S(T, U, m, a, b) GS_CAT(GS_VSELS_, GS_VBITS)(T, U, m, a, b)
#define GS_VBLEND(T, U, blend, R, m, a, b) \
    (__extension__({ \
        GS_VIN(T, U) gs_vsm_ = __builtin_convertvector((m), GS_VIN(T, U)); \
        __asm__ __volatile__("" : "+x"(gs_vsm_)); \
        (GS_V(T, U))blend((R)(b), (R)(a), (R)gs_vsm_); }))
#define GS_VSELS_256(T, U, m, a, b) GS_VBLEND(T, U, _mm256_blendv_epi8, __m256i, m, a, b)
#if defined(__SSE4_1__)
#define GS_VSELS_128(T, U, m, a, b) GS_VBLEND(T, U, _mm_blendv_epi8, __m128i, m, a, b)
#else
#define GS_VSELS_128 GS_VSELB
#endif
#define GS_VSELS_512 GS_VSELB
#define gs_vsel(T, U, m, a, b) GS_CAT(GS_VSEL_, GS_VSELWY(GS_VB_##T, U))(T, U, m, a, b)
#else
#define gs_vsel(T, U, m, a, b) GS_VSELB(T, U, m, a, b)
#endif

/* Conversions, as C converts a scalar: between integer widths, integer to
   float, between the floats. A bool is 0 or 1 in an integer of type T. */
#define gs_vconv(F, T, U, x) __builtin_convertvector((x), GS_V(T, U))
#define gs_vm2i(T, U, m) (__builtin_convertvector((m), GS_V(T, U)) & 1)
#define gs_vi2m(T, U, x) gs_vne(T, U, x, gs_vzero(T, U))
/* An i64 vector as floats of type T (f32 or f64), each lane converted as C
   converts it, which is what gs_vconv does: by way of i32 where every
   lane's value is one, the same conversion of the same values and the one
   every instruction set has, and directly elsewhere. With AVX-512DQ the
   direct conversion is an instruction, and is all of it. */
#if defined(__AVX512DQ__)
#define gs_vq2f(T, U, x) gs_vconv(i64, T, U, x)
#else
#define gs_vq2f(T, U, x) \
    (__extension__({ \
        GS_V(i64, U) gs_qx_ = (x); \
        GS_V(i32, U) gs_qn_ = __builtin_convertvector(gs_qx_, GS_V(i32, U)); \
        GS_VM(U) gs_qw_ = gs_vne(i64, U, gs_qx_, __builtin_convertvector(gs_qn_, GS_V(i64, U))); \
        GS_V(T, U) gs_qr_; \
        if (!gs_vany(U, gs_qw_)) gs_qr_ = __builtin_convertvector(gs_qn_, GS_V(T, U)); \
        else gs_qr_ = __builtin_convertvector(gs_qx_, GS_V(T, U)); \
        gs_qr_; }))
#endif
/* A float to the integer T as `as` converts it (gs_f2iwrap): the hardware's
   conversion where every lane is within i32, whose low bits are T's, and
   lane by lane where one is not. */
#define gs_vf2i(F, T, U, x) \
    (__extension__({ \
        GS_V(F, U) gs_x_ = (x); \
        GS_V(T, U) gs_r_; \
        if (!gs_vany(U, gs_vmnot(U, gs_vmand(U, \
                gs_vge(F, U, gs_x_, gs_vsplat(F, U, (GS_VC_##F)-2147483648.0)), \
                gs_vlt(F, U, gs_x_, gs_vsplat(F, U, (GS_VC_##F)2147483648.0)))))) \
            gs_r_ = __builtin_convertvector(__builtin_convertvector(gs_x_, GS_V(i32, U)), \
                                            GS_V(T, U)); \
        else \
            for (int gs_l_ = 0; gs_l_ < GS_VW(U); gs_l_++) \
                gs_r_[gs_l_] = (GS_VC_##T)gs_f2iwrap((double)gs_x_[gs_l_]); \
        gs_r_; }))

/* GS_VW(U) consecutive elements at p, of C type T's. */
#define gs_vload(T, U, p) (*(const GS_VA(T, U) *)(const void *)(p))
#define gs_vstore(T, U, p, v) ((void)(*(GS_VA(T, U) *)(void *)(p) = (v)))
/* The bounds check of the elements b .. b + GS_VW(U) - 1 of an array of n,
   every lane on: the scalar check's failure for the lowest lane outside. */
static GS_NOINLINE GS_NORETURN void gs_vidxfail(int64_t b, int64_t w, int64_t n,
                                                const char *file, int line) {
    for (int64_t l = 0; l < w; l++)
        if ((uint64_t)b + (uint64_t)l >= (uint64_t)n)
            gs_idxfail((int64_t)((uint64_t)b + (uint64_t)l), n, file, line);
    gs_idxfail(b, n, file, line);
}
#define gs_vidxlin(U, b, n, f, l) \
    ((uint64_t)(b) < (uint64_t)(n) && (uint64_t)((n) - (b)) >= (uint64_t)GS_VW(U) \
         ? (void)0 : gs_vidxfail((b), GS_VW(U), (n), (f), (l)))
/* The same check for the lanes of mask m only: where the whole run lies
   inside the array every lane's does, and elsewhere each lane of the mask is
   checked on its own, the lowest first. */
#define gs_vidxlin_m(U, b, n, m, f, l) \
    do { \
        int64_t gs_b_ = (b), gs_n_ = (n); \
        if (!((uint64_t)gs_b_ < (uint64_t)gs_n_ && \
              (uint64_t)(gs_n_ - gs_b_) >= (uint64_t)GS_VW(U))) { \
            GS_VM(U) gs_m_ = (m); \
            for (int gs_l_ = 0; gs_l_ < GS_VW(U); gs_l_++) \
                if (gs_m_[gs_l_] && (uint64_t)gs_b_ + (uint64_t)gs_l_ >= (uint64_t)gs_n_) \
                    gs_idxfail((int64_t)((uint64_t)gs_b_ + (uint64_t)gs_l_), gs_n_, (f), (l)); \
        } \
    } while (0)
/* The elements b .. b + GS_VW(U) - 1 of the n at p for the lanes of mask m
   only, which the compiler has checked or proven inside the array. Where
   the whole run lies inside it is read or written as one, the other lanes'
   elements rewritten as they were (they are the vector's own iterations',
   which nothing else writes); where it does not, lane by lane. */
#define gs_vload_m(T, U, p, b, n, m) \
    (__extension__({ \
        __typeof__(p) gs_p_ = (p); \
        int64_t gs_b_ = (b), gs_n_ = (n); \
        GS_V(T, U) gs_r_; \
        if ((uint64_t)gs_b_ < (uint64_t)gs_n_ && \
            (uint64_t)(gs_n_ - gs_b_) >= (uint64_t)GS_VW(U)) { \
            gs_r_ = gs_vload(T, U, gs_p_ + gs_b_); \
        } else { \
            GS_VM(U) gs_m_ = (m); \
            gs_r_ = gs_vzero(T, U); \
            for (int gs_l_ = 0; gs_l_ < GS_VW(U); gs_l_++) \
                if (gs_m_[gs_l_]) gs_r_[gs_l_] = gs_p_[gs_b_ + gs_l_]; \
        } \
        gs_r_; }))
#define gs_vstore_m(T, U, p, b, n, m, v) \
    do { \
        __typeof__(p) gs_p_ = (p); \
        int64_t gs_b_ = (b), gs_n_ = (n); \
        GS_VM(U) gs_m_ = (m); \
        GS_V(T, U) gs_v_ = (v); \
        if ((uint64_t)gs_b_ < (uint64_t)gs_n_ && \
            (uint64_t)(gs_n_ - gs_b_) >= (uint64_t)GS_VW(U)) { \
            GS_V(T, U) gs_o_ = gs_vload(T, U, gs_p_ + gs_b_); \
            gs_vstore(T, U, gs_p_ + gs_b_, gs_vsel(T, U, gs_m_, gs_v_, gs_o_)); \
        } else { \
            for (int gs_l_ = 0; gs_l_ < GS_VW(U); gs_l_++) \
                if (gs_m_[gs_l_]) gs_p_[gs_b_ + gs_l_] = gs_v_[gs_l_]; \
        } \
    } while (0)

/* A lane at a time, for what has no vector form (a C function called once
   per lane, a statement the compiler runs lane by lane): lane l of the
   vector v as a C value of T's type, and lane l of the mask m as 0 or 1;
   and the statements that set lane l of the variable v to x, and lane l of
   the variable m to c != 0. */
#define gs_vget(T, U, v, l) ((v)[l])
#define gs_vset(T, U, v, l, x) ((void)((v)[l] = (x)))
#define gs_vmget(U, m, l) ((m)[l] != 0)
#define gs_vmset(U, m, l, c) ((void)((m)[l] = -((c) != 0)))

/* What math's sqrt, abs, floor, ceil and trunc compute, in every lane (T is
   f32 or f64): each has an instruction that gives the C function's value,
   but for a NaN's sign and payload. GS_VMATH1 is the C function itself, a
   lane at a time, where the C compiler has no vector form of it. */
#define GS_VMATH1(T, U, f, a) \
    (__extension__({ \
        GS_V(T, U) gs_ma_ = (a), gs_mr_; \
        for (int gs_l_ = 0; gs_l_ < GS_VW(U); gs_l_++) gs_mr_[gs_l_] = f(gs_ma_[gs_l_]); \
        gs_mr_; }))
#define GS_VFN_sqrt_f32 gs_sqrtf
#define GS_VFN_sqrt_f64 gs_sqrt
#define GS_VFN_abs_f32 fabsf
#define GS_VFN_abs_f64 fabs
#define GS_VFN_floor_f32 floorf
#define GS_VFN_floor_f64 floor
#define GS_VFN_ceil_f32 ceilf
#define GS_VFN_ceil_f64 ceil
#define GS_VFN_trunc_f32 truncf
#define GS_VFN_trunc_f64 trunc
#if defined(__clang__) && defined(__has_builtin)
#if __has_builtin(__builtin_elementwise_sqrt)
#define gs_vsqrt(T, U, a) __builtin_elementwise_sqrt(a)
#endif
#if __has_builtin(__builtin_elementwise_abs)
#define gs_vabs(T, U, a) __builtin_elementwise_abs(a)
#endif
#if __has_builtin(__builtin_elementwise_floor)
#define gs_vfloor(T, U, a) __builtin_elementwise_floor(a)
#endif
#if __has_builtin(__builtin_elementwise_ceil)
#define gs_vceil(T, U, a) __builtin_elementwise_ceil(a)
#endif
#if __has_builtin(__builtin_elementwise_trunc)
#define gs_vtrunc(T, U, a) __builtin_elementwise_trunc(a)
#endif
#endif
#ifndef gs_vsqrt
#define gs_vsqrt(T, U, a) GS_VMATH1(T, U, GS_VFN_sqrt_##T, a)
#endif
#ifndef gs_vabs
#define gs_vabs(T, U, a) GS_VMATH1(T, U, GS_VFN_abs_##T, a)
#endif
#ifndef gs_vfloor
#define gs_vfloor(T, U, a) GS_VMATH1(T, U, GS_VFN_floor_##T, a)
#endif
#ifndef gs_vceil
#define gs_vceil(T, U, a) GS_VMATH1(T, U, GS_VFN_ceil_##T, a)
#endif
#ifndef gs_vtrunc
#define gs_vtrunc(T, U, a) GS_VMATH1(T, U, GS_VFN_trunc_##T, a)
#endif
/* The bits of each lane of x, a vector of F, as a vector of T, a type as
   wide: what binary's bits_of_f32, f32_of_bits and the f64 pair compute. */
#define gs_vcast(F, T, U, x) ((GS_V(T, U))(x))

/* Elements that are structs, a leaf field at a time; the layout in memory
   is the scalar code's. p points at element 0 of an array whose elements
   are s bytes each, and the field, a T in memory, lies o bytes into its
   element. gs_vloadf is the field of the GS_VW(U) elements from element b
   on, lane l that of element b + l, and gs_vstoref stores the lanes of v to
   them. The _m forms are for the lanes of mask m only, whose elements the
   compiler has checked or proven inside the array of n: the load reads
   another lane's element only where the whole run lies inside the array,
   and leaves that lane unspecified; the store writes no other lane's. */
#define GS_VFP(T, a, i, s) ((gs_vs##T *)((a) + (uintptr_t)(i) * (uintptr_t)(s)))
#define gs_vloadf(T, U, p, s, o, b) \
    (__extension__({ \
        uintptr_t gs_fa_ = (uintptr_t)(p) + (uintptr_t)(b) * (uintptr_t)(s) + (uintptr_t)(o); \
        GS_V(T, U) gs_fr_; \
        for (int gs_l_ = 0; gs_l_ < GS_VW(U); gs_l_++) \
            gs_fr_[gs_l_] = *GS_VFP(T, gs_fa_, gs_l_, s); \
        gs_fr_; }))
#define gs_vloadf_m(T, U, p, s, o, b, n, m) \
    (__extension__({ \
        int64_t gs_fb_ = (b), gs_fn_ = (n); \
        uintptr_t gs_fa_ = (uintptr_t)(p) + (uintptr_t)gs_fb_ * (uintptr_t)(s) + (uintptr_t)(o); \
        GS_VM(U) gs_fm_ = (m); \
        GS_V(T, U) gs_fr_ = gs_vzero(T, U); \
        if ((uint64_t)gs_fb_ < (uint64_t)gs_fn_ && \
            (uint64_t)(gs_fn_ - gs_fb_) >= (uint64_t)GS_VW(U)) { \
            for (int gs_l_ = 0; gs_l_ < GS_VW(U); gs_l_++) \
                gs_fr_[gs_l_] = *GS_VFP(T, gs_fa_, gs_l_, s); \
        } else { \
            for (int gs_l_ = 0; gs_l_ < GS_VW(U); gs_l_++) \
                if (gs_fm_[gs_l_]) gs_fr_[gs_l_] = *GS_VFP(T, gs_fa_, gs_l_, s); \
        } \
        gs_fr_; }))
#define gs_vstoref(T, U, p, s, o, b, v) \
    do { \
        uintptr_t gs_fa_ = (uintptr_t)(p) + (uintptr_t)(b) * (uintptr_t)(s) + (uintptr_t)(o); \
        GS_V(T, U) gs_fv_ = (v); \
        for (int gs_l_ = 0; gs_l_ < GS_VW(U); gs_l_++) \
            *GS_VFP(T, gs_fa_, gs_l_, s) = gs_fv_[gs_l_]; \
    } while (0)
#define gs_vstoref_m(T, U, p, s, o, b, m, v) \
    do { \
        uintptr_t gs_fa_ = (uintptr_t)(p) + (uintptr_t)(b) * (uintptr_t)(s) + (uintptr_t)(o); \
        GS_VM(U) gs_fm_ = (m); \
        GS_V(T, U) gs_fv_ = (v); \
        for (int gs_l_ = 0; gs_l_ < GS_VW(U); gs_l_++) \
            if (gs_fm_[gs_l_]) *GS_VFP(T, gs_fa_, gs_l_, s) = gs_fv_[gs_l_]; \
    } while (0)

/* The bounds check of a gather: for the lanes of mask m, the index i[l],
   of the integer type IT, lies inside an array of n elements, or the scalar
   check's failure (gs_idxfail) for the lowest lane whose index does not.
   GS_VIDXOK is the mask of the lanes whose index is inside: one unsigned
   compare at IT's width, with a negative index a large one, against n or,
   where n is more than IT holds, against the most it holds. */
#define GS_VSMAX_i8 0x7f
#define GS_VSMAX_i16 0x7fff
#define GS_VSMAX_i32 0x7fffffff
#define GS_VSMAX_i64 0x7fffffffffffffffULL
#define GS_VUMAX_u8 0xff
#define GS_VUMAX_u16 0xffff
#define GS_VUMAX_u32 0xffffffffULL
#define GS_VUMAX_u64 0xffffffffffffffffULL
#define GS_VIDXOK_ks(IT, U, i, n) \
    gs_vlt(GS_VUT_##IT, U, (GS_VUN(IT, U))(i), \
           gs_vsplat(GS_VUT_##IT, U, \
                     (GS_CAT(GS_VC_, GS_VUT_##IT))((uint64_t)(n) > (uint64_t)GS_VSMAX_##IT \
                                                       ? (uint64_t)GS_VSMAX_##IT + 1 \
                                                       : (uint64_t)(n))))
#define GS_VIDXOK_ku(IT, U, i, n) \
    gs_vmor(U, \
            gs_vlt(IT, U, (i), \
                   gs_vsplat(IT, U, (GS_VC_##IT)((uint64_t)(n) > (uint64_t)GS_VUMAX_##IT \
                                                     ? (uint64_t)GS_VUMAX_##IT : (uint64_t)(n)))), \
            gs_vmsplat(U, (uint64_t)(n) > (uint64_t)GS_VUMAX_##IT))
#define gs_vidx(IT, U, i, n, m, f, l) \
    do { \
        GS_V(IT, U) gs_xi_ = (i); \
        GS_VM(U) gs_xb_ = gs_vmandn(U, (m), GS_VD(GS_VIDXOK_, IT)(IT, U, gs_xi_, n)); \
        if (gs_vany(U, gs_xb_)) \
            for (int gs_xl_ = 0; gs_xl_ < GS_VW(U); gs_xl_++) \
                if (gs_xb_[gs_xl_]) gs_idxfail((int64_t)gs_xi_[gs_xl_], (n), (f), (l)); \
    } while (0)

/* A gather: lane l of the result is the element at index i[l] of the array
   of n elements at p, for the lanes of mask m, whose indices the compiler
   has checked (gs_vidx) or proven inside the array. The other lanes'
   indices may be anything: no element is read for them (an empty array has
   none to read), and their lanes of the result are unspecified. T is the
   elements' type in memory, and IT the integer type of the index vector i.
   gs_vgatherf is the same of a field of elements that are structs
   (gs_vloadf: elements of s bytes, the field o bytes in).

   The generic form gives a lane that is off index 0, an element wherever a
   lane is on, and loads lane by lane where one is. Under AVX2 and AVX-512 a
   gather of elements as wide as the unit is the instruction, by 32-bit
   indices where the unit is 32 bits and the array has no more elements than
   those can reach. These forms need immintrin.h, which the compiler
   includes in a program that gathers (GS_VGATHER_NATIVE). */
#define gs_vgatherf(T, U, p, n, s, o, IT, i, m) \
    (__extension__({ \
        uintptr_t gs_ga_ = (uintptr_t)(p) + (uintptr_t)(o); \
        GS_VM(U) gs_gm_ = (m); \
        GS_V(IT, U) gs_gi_ = (i) & __builtin_convertvector(gs_gm_, GS_V(IT, U)); \
        GS_V(T, U) gs_gr_ = gs_vzero(T, U); \
        if (gs_vany(U, gs_gm_)) \
            for (int gs_l_ = 0; gs_l_ < GS_VW(U); gs_l_++) \
                gs_gr_[gs_l_] = *GS_VFP(T, gs_ga_, (int64_t)gs_gi_[gs_l_], s); \
        gs_gr_; }))
#define GS_VGATHERG(T, U, p, n, IT, i, m) gs_vgatherf(T, U, p, n, sizeof(GS_VC_##T), 0, IT, i, m)
#if (defined(__x86_64__) || defined(_M_X64)) && defined(__AVX2__)
#define GS_VGATHER_NATIVE 1
#define GS_VGATHER32_256(T, U, p, n, IT, i, m) \
    ((int64_t)(n) <= 0x7fffffff \
         ? (GS_V(T, U))_mm256_mask_i32gather_epi32( \
               _mm256_setzero_si256(), (const int *)(const void *)(p), \
               (__m256i)__builtin_convertvector((i), GS_V(i32, U)), (__m256i)(m), 4) \
         : GS_VGATHERG(T, U, p, n, IT, i, m))
#define GS_VGATHER64_256(T, U, p, n, IT, i, m) \
    ((GS_V(T, U))_mm256_mask_i64gather_epi64( \
        _mm256_setzero_si256(), (const long long *)(const void *)(p), \
        (__m256i)__builtin_convertvector((i), GS_V(i64, U)), (__m256i)(m), 8))
#else
#define GS_VGATHER_NATIVE 0
#define GS_VGATHER32_256 GS_VGATHERG
#define GS_VGATHER64_256 GS_VGATHERG
#endif
#if GS_VGATHER_NATIVE && GS_VBITS_BASE == 512
#define GS_VGATHER32_512(T, U, p, n, IT, i, m) \
    ((int64_t)(n) <= 0x7fffffff \
         ? (GS_V(T, U))_mm512_mask_i32gather_epi32( \
               _mm512_setzero_si512(), _mm512_movepi32_mask((__m512i)(m)), \
               (__m512i)__builtin_convertvector((i), GS_V(i32, U)), (const void *)(p), 4) \
         : GS_VGATHERG(T, U, p, n, IT, i, m))
#define GS_VGATHER64_512(T, U, p, n, IT, i, m) \
    ((GS_V(T, U))_mm512_mask_i64gather_epi64( \
        _mm512_setzero_si512(), _mm512_movepi64_mask((__m512i)(m)), \
        (__m512i)__builtin_convertvector((i), GS_V(i64, U)), (const void *)(p), 8))
#else
#define GS_VGATHER32_512 GS_VGATHERG
#define GS_VGATHER64_512 GS_VGATHERG
#endif
#define GS_VGATHER32_128 GS_VGATHERG
#define GS_VGATHER64_128 GS_VGATHERG
#define GS_VGATHER_8_8 GS_VGATHERG
#define GS_VGATHER_8_16 GS_VGATHERG
#define GS_VGATHER_8_32 GS_VGATHERG
#define GS_VGATHER_8_64 GS_VGATHERG
#define GS_VGATHER_16_8 GS_VGATHERG
#define GS_VGATHER_16_16 GS_VGATHERG
#define GS_VGATHER_16_32 GS_VGATHERG
#define GS_VGATHER_16_64 GS_VGATHERG
#define GS_VGATHER_32_8 GS_VGATHERG
#define GS_VGATHER_32_16 GS_VGATHERG
#define GS_VGATHER_32_32 GS_CAT(GS_VGATHER32_, GS_VBITS)
#define GS_VGATHER_32_64 GS_VGATHERG
#define GS_VGATHER_64_8 GS_VGATHERG
#define GS_VGATHER_64_16 GS_VGATHERG
#define GS_VGATHER_64_32 GS_VGATHERG
#define GS_VGATHER_64_64 GS_CAT(GS_VGATHER64_, GS_VBITS)
#define GS_VGATHERX(U, B) GS_VGATHER_##U##_##B
#define GS_VGATHERY(U, B) GS_VGATHERX(U, B)
#define gs_vgather(T, U, p, n, IT, i, m) GS_VGATHERY(U, GS_VB_##T)(T, U, p, n, IT, i, m)
#endif

/* ---------------------------------------------------------------------------
   Data stacks (§1.2, Appendix C.1/C.4): large reserved regions, committed on
   use, bump-pointer allocation, watermark restore on scope exit. Emitted code
   holds them per thread program via gs_stks (index = the hidden gs_sp
   argument plus a per-function constant); globals own dedicated stacks. The
   regions themselves, and what tells a fault in one from a crash, are the
   runtime's (runtime_impl.h). */

typedef struct gs_stack {
    uint8_t *top;
} gs_stack;

/* The program defines what goose.h gives C compiled on its own (gs_stack
   here, gs_rhdr, gs_rref and gs_bld_append after the generated types), so
   an --include header including it gets nothing more. */
#define GOOSE_H 1

/* Linux: raise the soft RLIMIT_STACK to the 64 MB a Windows or macOS link
   reserves for the main thread, when the hard limit allows and the soft
   limit is not already higher. Called from an executable's main (a built
   program's generated main and goose's own main), before the overflow guard's
   stack bounds are recorded. A C host of a --shared library does not go
   through it and keeps the limit it started with. */
GS_API void gs_raise_main_stack(void);
/* Starts the runtime on main's thread: the program's arguments, each
   region's usable reservation and trailing guard gap, the address space
   budgeted for regions over the whole program, and the most regions the
   main program and any one worker hold (the compiler's static counts),
   which size their registries and give hardware_threads() its cap. */
GS_API void gs_rt_start(int argc, char **argv, uint64_t reserve, uint64_t gap,
                        uint64_t budget, int64_t mainregions, int64_t workerregions,
                        int abort_on_fail);
/* A fresh region, registered to the calling thread program. */
GS_API uint8_t *gs_reserve_region(gs_stack *stack);
/* The calling thread program's stack use, on stderr (GS_STACK_STATS):
   `stacks` is how many of its indexed data stacks exist. */
GS_API void gs_stack_stats(int64_t stacks);
/* Releases every region of the calling thread program, and what else the
   runtime keeps for its thread. */
GS_API void gs_release_regions(void);
/* Ends the main program, gs_rt_start's inverse, for a host that may start
   a program again in this process (goose_exit): releases its regions, and
   what handled faults before the runtime started does again. A thread
   program still running is a runtime error. */
GS_API void gs_rt_stop(void);

/* ---------------------------------------------------------------------------
   Dynamic externs (§7.10): the shared libraries the program's extern blocks
   name, and the functions it calls through them, bound by name as the
   program starts (docs/design/dynamic_externs.md). */

/* A library: the name its block gives and, where the sidecar spells it for
   a platform, that spelling; NULL where the platform derives its own
   (name.dll, libname.dylib, libname.so). */
typedef struct gs_dllib {
    const char *name, *onwindows, *onmacos, *onlinux;
} gs_dllib;
/* One function: its library's index in the table, the symbol the library
   is asked for, and the pointer the generated code calls through. */
typedef struct gs_dlbind {
    int32_t lib;
    const char *sym;
    void **slot;
} gs_dlbind;
/* Opens each library once and fills every slot, on the main thread before
   the globals are initialized. A library that does not load, or a symbol it
   does not have, is a runtime error naming both. */
GS_API void gs_dl_bind(const gs_dllib *libs, int64_t nlibs, const gs_dlbind *binds,
                       int64_t nbinds);

/* ---------------------------------------------------------------------------
   Threads and typed queues (§11.2), runtime_threads.h. */

GS_API int64_t gs_hardware_threads(void);
/* Runs run(entry, args) and then release() on a new thread, args a copy of
   argsize bytes, and returns the worker's id. In a contained worker an
   abort ends run early. */
GS_API int64_t gs_thread_start(void (*run)(void (*)(uint8_t *), uint8_t *),
                               void (*release)(void), void (*entry)(uint8_t *),
                               const void *args, int64_t argsize, int contained);
/* Whether the worker returned rather than aborted, once it has ended. Where
   `msg` is not NULL, the first such wait for a worker that aborted takes its
   message: `msg` and `len` are set to it, which the caller frees with
   gs_free_msg, or to NULL and no bytes. */
GS_API uint8_t gs_thread_wait(int64_t id, uint8_t **msg, int64_t *len,
                               const char *file, int line);
GS_API void gs_free_msg(uint8_t *msg);

/* par for (§11.3): runs body over the chunks of lo..hi, contiguous and of
   lengths differing by at most one, the calling thread taking chunk 0 and
   the pool's threads the rest, and returns once every chunk has. The pool
   is the process's, started at the first fork, sized to leave a logical CPU
   idle and one more per sixteen (GOOSE_THREADS=n gives n threads in all,
   the caller included; 1 runs every loop on the caller), parked between forks after a bounded
   spin (GOOSE_SPIN=n iterations). A fork from inside a chunk, from a
   contained worker, or while another thread's fork holds the pool runs
   the whole range on the caller. gs_par_chunks is the chunk count such a
   fork would use, for what a caller prepares per chunk. */
typedef void (*gs_par_fn)(int64_t lo, int64_t hi, int64_t chunk, void *env);
#if GS_PAR
GS_API void gs_par_for(gs_par_fn body, void *env, int64_t lo, int64_t hi);
GS_API int64_t gs_par_chunks(int64_t lo, int64_t hi);
#endif
#define GS_PAR_MAXCHUNKS 256
/* A float reduction's fixed shape (§11.3): the range cut into at most
   GS_RED_BLOCKS blocks of equal share, a block's iterations accumulated in
   GS_RED_LANES lanes by their position in it, the lanes folded in order into
   the block's value and the blocks' values in order into the variable, so the
   result depends on the range alone, never on the chunking. */
#define GS_RED_BLOCKS 256
#define GS_RED_LANES 16

/* One queue per flat element type the program uses (the compiler emits a
   gs_queue global per type, which main sets up before anything can use it).
   Values are contiguous byte images: gs_qget, gs_qwait and gs_qpoll return a
   malloc'd node the caller copies from and frees, gs_qwait and gs_qpoll NULL
   when nothing came. gs_qput returns 0, queueing nothing, when the queue is
   at its limit. */
typedef struct gs_qnode {
    struct gs_qnode *next;
    int64_t size;
    /* Value bytes follow the header. */
} gs_qnode;

typedef struct gs_qstate *gs_queue;
#define GS_QUEUE_INIT NULL

GS_API void gs_qinit(gs_queue *q);
GS_API uint8_t gs_qput(gs_queue *q, const void *data, int64_t size);
GS_API gs_qnode *gs_qget(gs_queue *q);
GS_API gs_qnode *gs_qwait(gs_queue *q, int64_t ms);
GS_API gs_qnode *gs_qpoll(gs_queue *q);
GS_API void gs_qlimit(gs_queue *q, int64_t n, const char *file, int line);
/* Frees a queue and the messages left in it, once no thread program can
   use it (goose_exit); gs_qinit makes it again. */
GS_API void gs_qfree(gs_queue *q);

#ifndef GS_RUNTIME_OBJECT

/* A split native build defines the program state in its owner C file; other
   units declare the same thread-local variables. */
#ifndef GS_PROGRAM_SHARED
#define GS_PROGRAM_SHARED static
#endif

/* The current thread program's stack block: every stack the compiler
   counted for it, reserved as the program starts (gs_stack_block).
   gs_sp-relative indices resolve through it. */
#if defined(GS_EMBEDDED_JIT) && GS_NEED_THREADS
/* TinyCC cannot place thread-local storage in an in-memory run, so these
   three live in a per-thread block the compiler hosts (jit_runtime.c). */
typedef struct { gs_stack *stks; int64_t nstks; void *gl; } gs_jit_tls_t;
#define GS_JIT_TLS_SIZE 65536
#define GS_JIT_TLS_UNIT 64
#ifdef GS_JIT_TLS_OFF
/* A macro rather than an inline function: TinyCC never inlines. On
   x86-64 Linux %fs:0 is the thread pointer, and the hosted block sits at a
   fixed offset from it, so this is two instructions at the use. */
#define GS_JIT_TLS() ({ char *gs_tp_; __asm__("mov %%fs:0, %0" : "=r"(gs_tp_)); \
                        (gs_jit_tls_t *)(gs_tp_ + GS_JIT_TLS_OFF); })
#else
gs_jit_tls_t *gs_jit_tls(void);
#define GS_JIT_TLS() gs_jit_tls()
#endif
#define gs_stks (GS_JIT_TLS()->stks)
#define gs_nstks (GS_JIT_TLS()->nstks)
#define gs_gl (GS_JIT_TLS()->gl)
#else
GS_PROGRAM_SHARED GS_TLS gs_stack *gs_stks;
GS_PROGRAM_SHARED GS_TLS int64_t gs_nstks;
/* The current program instance's globals (goose_spec.md 11.1), a struct the
   compiler lays out: main's is its one static instance, a worker's a fresh
   copy of the globals its program uses, taken from the spawning instance
   at spawn like the arguments (11.2). No global is shared between program
   instances; the only C statics a program shares are read-only ones. */
GS_PROGRAM_SHARED GS_TLS void *gs_gl;
#endif
/* The generated code's own thread-local state, which the compiler gathers
   into one struct, gs_unit_tls_t, and names through GS_UNIT_TLS. A threaded
   TinyCC run keeps it in the hosted block, past the three above; any other
   build declares it (static in one unit, GS_PROGRAM_SHARED split). */
#if defined(GS_EMBEDDED_JIT) && GS_NEED_THREADS
#define GS_UNIT_TLS_INSTANCE(linkage) \
    _Static_assert(sizeof(gs_unit_tls_t) <= GS_JIT_TLS_SIZE - GS_JIT_TLS_UNIT, \
                   "the program's thread-local state exceeds the JIT's per-thread area");
#define GS_UNIT_TLS ((gs_unit_tls_t *)((char *)GS_JIT_TLS() + GS_JIT_TLS_UNIT))
#else
#define GS_UNIT_TLS_INSTANCE(linkage) linkage GS_TLS gs_unit_tls_t gs_unit_tls;
#define GS_UNIT_TLS (&gs_unit_tls)
#endif

/* The aligned allocators the chunks come from. Windows: the CRT's
   _aligned_malloc, whose base _aligned_free takes back -- msvcrt exports
   both, and tcc's small header surface declares calloc and free but not
   these, so tcc gets them here and the rest of the platform <malloc.h>.
   Elsewhere: C11's aligned_alloc, which stdlib.h declares and free takes
   back. TCC compiles this header with -nostdinc (jit.h), so stdlib.h is
   not there to declare aligned_alloc either: without a declaration here
   it takes it for one returning int, and the pointer it hands back is
   cut to 32 bits. */
#if defined(_MSC_VER)
#include <malloc.h>
#elif defined(__TINYC__)
#if defined(_WIN32)
void* _aligned_malloc(size_t, size_t);
void _aligned_free(void*);
#else
void* aligned_alloc(size_t, size_t);
#endif
#elif defined(__ANDROID__) && (!defined(__ANDROID_API__) || __ANDROID_API__ < 28)
/* Bionic has aligned_alloc from API 28 on only, in its headers and its
   libc: posix_memalign, whose pointer free takes back too, stands in, as
   it does for the JIT (jit_runtime.c). */
static void *gs_bionic_aligned_alloc(size_t align, size_t size) {
    void *p = NULL;
    return posix_memalign(&p, align, size) ? NULL : p;
}
#define aligned_alloc gs_bionic_aligned_alloc
#endif

static void *gs_aligned_calloc(size_t n) {
  /* On Mac cache line is 128-byte size. On x86 64 bytes is the
   * line size, but Intel's spatial prefetcher fetches pairs of lines, so
   * 128‑byte alignment is the safe default for hot per‑thread data. */
  size_t line = 128;
  /* Whole lines: aligned_alloc's C11 contract wants a size multiple of
     the alignment, and whole lines keep the chunk's last line its own
     whatever the allocator packs beside it. */
  size_t size = (n + line - 1) / line * line;
  if (!size) size = line;
#if defined(_WIN32)
    uint8_t *raw = (uint8_t *)_aligned_malloc(size, line);
#else
    uint8_t *raw = (uint8_t *)aligned_alloc(line, size);
#endif
    if (!raw) { return NULL; }
    memset(raw, 0, size);
    return raw;
}

static void gs_aligned_free(void *p) {
#if defined(_WIN32)
    _aligned_free(p);
#else
    free(p);
#endif
}

#define GS(i) (&gs_stks[i])

static void gs_stack_init(gs_stack *s) {
    s->top = gs_reserve_region(s);
}

/* The calling thread program's block of n stacks, each with its region:
   main's from gs_rt_init, a worker's from its entry thunk. */
static void gs_stack_block(int64_t n) {
    gs_stks = (gs_stack *)gs_aligned_calloc((size_t)(n > 0 ? n : 1) * sizeof(gs_stack));
    if (!gs_stks) gs_panic("out of memory allocating stack block");
    for (int64_t i = 0; i < n; i++) gs_stack_init(&gs_stks[i]);
    gs_nstks = n;
}

/* The compiler passes the main program's stack count and the most regions
   it and any one worker hold: their stacks plus the dedicated ones of the
   globals and of a worker's arguments. */
static void gs_rt_init(int argc, char **argv, int64_t mainstacks, int64_t mainregions,
                       int64_t workerregions) {
    gs_rt_start(argc, argv, GS_STACK_RESERVE, GS_STACK_GAP, GS_STACK_BUDGET, mainregions,
                workerregions, GS_ABORT_ON_FAIL);
    gs_stack_block(mainstacks);
}

/* What a thread program reports as it ends under GS_STACK_STATS. */
static void gs_rt_stats(void) {
#if GS_STACK_STATS
    gs_stack_stats(gs_nstks);
#endif
}

#if GS_NEED_THREADS
/* A worker's thread program: its entry thunk opens the stack block, whose
   count the compiler knows, and allocates the globals instance. */
static void gs_thread_run(void (*entry)(uint8_t *), uint8_t *args) {
    entry(args);
    gs_rt_stats();
}

/* What the thread program holds once it has returned or aborted; the
   runtime releases the regions after this. */
static void gs_thread_release(void) {
    gs_aligned_free(gs_gl);
    gs_gl = NULL;
    gs_aligned_free(gs_stks);
    gs_stks = NULL;
    gs_nstks = 0;
}

static int64_t gs_thread_spawn(void (*entry)(uint8_t *), const void *args, int64_t argsize,
                               int contained) {
    return gs_thread_start(gs_thread_run, gs_thread_release, entry, args, argsize, contained);
}
#endif

#endif  /* GS_RUNTIME_OBJECT */

/* ---------------------------------------------------------------------------
   Slice pools (§5.4, `reusable[]`). A pool's freelist is a tree of its free
   (index, count) spans, kept on a data stack of its own in nodes of
   GS_SPAN_NODE bytes (runtime_impl.h). The emitted code grows the element
   region and fills elements; these only keep the spans, and each takes the
   freelist's base, its node count and its stack's top, which stays past the
   last node. Indices and counts are in elements. */

#define GS_SPAN_NODE 512

/* Where a run of cnt elements goes in a pool of len elements, taken off the
   freelist: for alloc_slice, and for a slice realloc_slice moves. */
GS_API int64_t gs_spans_alloc(uint8_t *base, int64_t *n, uint8_t **top, int64_t len,
                              int64_t cnt);
/* realloc_slice growing the non-empty slice [idx, idx + ol), which does not
   end the array, to cnt elements: where it starts now. The caller copies
   the elements where that moved. */
GS_API int64_t gs_spans_regrow(uint8_t *base, int64_t *n, uint8_t **top, int64_t len,
                               int64_t idx, int64_t ol, int64_t cnt);
/* free_slice, and what realloc_slice lets go of: [idx, idx + cnt) back on
   the freelist. */
GS_API void gs_spans_free(uint8_t *base, int64_t *n, uint8_t **top, int64_t idx, int64_t cnt);

/* ---------------------------------------------------------------------------
   varint (§3.6): ULEB128; struct/payload/offset values additionally zigzag. */

static int64_t gs_uleb_read(const uint8_t *p) {
    uint64_t v = 0;
    int shift = 0;
    for (;;) {
        uint8_t b = *p++;
        v |= (uint64_t)(b & 0x7f) << shift;
        if (!(b & 0x80)) return (int64_t)v;
        shift += 7;
    }
}

static int64_t gs_uleb_size(const uint8_t *p) {
    const uint8_t *q = p;
    while (*q & 0x80) q++;
    return (int64_t)(q - p) + 1;
}

/* An inline array's length prefix is one byte unless the array holds 128
   elements or more, so the two macros below are what the compiler emits for
   it: a load, a test, and the byte. The continuation is a call the caller's
   loop does not contain, and reaching it means there is a large array to
   walk, against which the call costs nothing. Both read the pointer twice,
   which the emitting sites already assume (they form the element address
   from the same text). A varint *value*, by contrast, is whatever the
   program stored, so scalar fields and relative offsets keep the loop above
   inline, where the compilers peel the first byte themselves. */

static GS_NOINLINE int64_t gs_uleb_read_slow(const uint8_t *p) {
    return gs_uleb_read(p);
}

static GS_NOINLINE int64_t gs_uleb_size_slow(const uint8_t *p) {
    return gs_uleb_size(p);
}

#define GS_ULEB_READ(p) ((*(p) & 0x80) ? gs_uleb_read_slow(p) : (int64_t)*(p))
#define GS_ULEB_SIZE(p) ((*(p) & 0x80) ? gs_uleb_size_slow(p) : (int64_t)1)

static int64_t gs_uleb_write(uint8_t *p, uint64_t v) {
    uint8_t *q = p;
    for (;;) {
        uint8_t b = v & 0x7f;
        v >>= 7;
        if (v) *q++ = b | 0x80; else { *q++ = b; break; }
    }
    return (int64_t)(q - p);
}

static int64_t gs_zig_read(const uint8_t *p) {
    uint64_t u = (uint64_t)gs_uleb_read(p);
    return (int64_t)((u >> 1) ^ (0u - (u & 1)));
}

static int64_t gs_zig_write(uint8_t *p, int64_t v) {
    return gs_uleb_write(p, ((uint64_t)v << 1) ^ (uint64_t)(v >> 63));
}

/* ---------------------------------------------------------------------------
   Verified loading (docs/design/serialization.md): what the generated
   gs_verify_<T> walkers are built from. The bytes are untrusted until the
   walk finishes, so every read here is bounded by the image end and reports
   a malformed encoding instead of running past it. */

/* The ULEB128 at p, or 0 if it runs past `end`, past ten bytes, or carries
   payload bits above the 64th, or is not shortest. The result is the byte count. */
static int64_t gs_uleb_check(const uint8_t *p, const uint8_t *end, uint64_t *out) {
    uint64_t v = 0;
    int shift = 0;
    const uint8_t *q = p;
    for (;;) {
        uint8_t b;
        if (q >= end) return 0;
        b = *q++;
        if (shift > 63 || (shift == 63 && (b & 0x7e))) return 0;
        v |= (uint64_t)(b & 0x7f) << shift;
        if (!(b & 0x80)) {
            if (shift && !b) return 0;  /* Redundant high zero group. */
            break;
        }
        shift += 7;
    }
    *out = v;
    return (int64_t)(q - p);
}

/* The same for a signed (zigzag) varint: a value field or a self-relative
   offset of varint width (3.6). */
static int64_t gs_zig_check(const uint8_t *p, const uint8_t *end, int64_t *out) {
    uint64_t u = 0;
    int64_t k = gs_uleb_check(p, end, &u);
    if (k) *out = (int64_t)((u >> 1) ^ (0u - (u & 1)));
    return k;
}

/* Element starts, one bit per image byte: the framing pass sets them and the
   link pass asks whether an offset is one. Only images of variable-size
   elements need it -- for fixed ones a start is a multiple of the size. The
   bitmap is one data stack's worth of scratch, so the largest image that can
   be verified is eight times a stack's reservation; from_bytes rejects a
   larger one rather than growing into the guard region. */
#define GS_BM_SET(bm, i) ((bm)[(uint64_t)(i) >> 3] |= (uint8_t)(1u << ((i) & 7)))
#define GS_BM_GET(bm, i) (((bm)[(uint64_t)(i) >> 3] >> ((i) & 7)) & 1)
#define GS_BM_MAX ((int64_t)(GS_STACK_RESERVE))

/* An image is little-endian by definition (serialization.md 7), which every
   target this compiles for is. The test is a constant to any optimizer; it is
   here so that a big-endian host fails loudly instead of writing bytes that
   only it can read back. */
static int gs_is_le(void) {
    const uint16_t one = 1;
    return *(const uint8_t *)&one == 1;
}

/* ---------------------------------------------------------------------------
   Text forms (§3.7): the gs_fmt_* functions write a value's text at dst and
   return the byte count (at most GS_FMT_MAX); print/str/format are built on
   them. A float takes the shortest form that still round-trips. */

#define GS_FMT_MAX 32

GS_API int64_t gs_fmt_i64(uint8_t *dst, int64_t v);
GS_API int64_t gs_fmt_u64(uint8_t *dst, uint64_t v);
GS_API int64_t gs_fmt_f64(uint8_t *dst, double v);
GS_API int64_t gs_fmt_f32(uint8_t *dst, float v);
GS_API int64_t gs_fmt_bool(uint8_t *dst, int64_t v);
/* A u8 array inside an aggregate: quoted, with the escapes Goose reads. */
GS_API int64_t gs_fmt_quoted(uint8_t *dst, const uint8_t *s, int64_t n);

/* print(...) (§3.7): the whole line, rendered first, in one write. */
GS_API void gs_out_bytes(const uint8_t *p, int64_t len);

/* Byte search behind std's find_any and find_pair (runtime_impl.h): the
   first i < n with p[i] in the set, or with p[i] in a and p[i + d] in b
   (i + d < n); -1 if there is none. A set is std's ByteSet. */
GS_API int64_t gs_scan_any(const uint8_t *p, int64_t n, const void *set);
GS_API int64_t gs_scan_pair(const uint8_t *p, int64_t n, const void *a, int64_t d,
                            const void *b);
