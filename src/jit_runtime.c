/* The same runtime object AOT programs link, hosted by the compiler. The JIT
   keeps its generated types, stack pointers and inline helpers in its own
   unit; platform operations and their headers are compiled here. */
#include "jit_runtime.h"
#include <setjmp.h>
#include <stdlib.h>
#ifdef _WIN32
#include <malloc.h>
#endif

static jmp_buf gs_jit_jump;
static int gs_jit_status;
static const char *gs_jit_resource_dir;
static void gs_jit_trace(void);

#define GS_SEPARATE_RUNTIME 1
#define GS_RUNTIME_OBJECT 1
#define GS_NEED_THREADS 1
#define GS_HOSTED_JIT 1
#define GS_JIT_RESOURCE_DIR gs_jit_resource_dir
#include "runtime/runtime.h"
/* gs_end (runtime_impl.h) ends every thread of a hosted program through
   this, and its GS_NORETURN holds only if the compiler can see that the
   longjmp never lets the call come back: without the attribute clang
   warns that the noreturn gs_end should not return. */
static GS_NORETURN void gs_jit_exit(int code);
#include "runtime/runtime_impl.h"
#include "runtime/runtime_threads.h"
#include "runtime/runtime_ext.h"
#include "runtime/runtime_os.h"

static void gs_jit_exit(int code) {
    gs_jit_status = code;
    longjmp(gs_jit_jump, 1);
}

#if defined(__ANDROID__)
/* Bionic declares aligned_alloc from API 28 on, and systems older than
   that lack the symbol too. posix_memalign is there from API 17, free
   takes its pointer back, and the alignment gs_aligned_calloc asks for
   is a power of two, so generated code sees this wrapper under the same
   name. The declaration comes from the file: stdlib.h may not have it. */
int posix_memalign(void **, size_t, size_t);
static void *gs_jit_aligned_alloc(size_t align, size_t size) {
    void *p = NULL;
    return posix_memalign(&p, align, size) ? NULL : p;
}
#define GS_JIT_ALIGNED_ALLOCS { "aligned_alloc", (const void *)gs_jit_aligned_alloc },
#else
#define GS_JIT_ALIGNED_ALLOCS GS_JIT_SYMBOL(aligned_alloc)
#endif

/* goose run -g: TinyCC's frame walker (tccrun.c's _tcc_backtrace),
   which hands each frame from a given one outwards to the callback the
   compiler installed (src/jit.h); NULL otherwise. The frame is lib/bt-log.c's
   rt_frame. The frames of this file have no line information and are
   passed over, so the walk only needs them to keep frame pointers, which
   CMakeLists.txt asks for where the C compiler would leave them out; on
   Windows they are unwound before the walk starts (gs_jit_walk_here). */
typedef struct { void *ip, *fp, *sp; } gs_jit_frame;
static int (*gs_jit_walk)(gs_jit_frame *, const char *, va_list);

/* The walk starts in this frame. An empty message: gs_fail printed it.
   MSVC keeps no frame pointers on x64, so on Windows the walk starts in
   the innermost frame outside every loaded image, which is the program's:
   the frames above it are unwound by their unwind data (RtlVirtualUnwind),
   and the program's own keep frame pointers, as all TinyCC's code does.
   With no such frame there is nothing to print. */
#ifdef _WIN32
#ifdef _M_ARM64
#define GS_JIT_PC Pc
#define GS_JIT_FP Fp
#define GS_JIT_SP Sp
#else
#define GS_JIT_PC Rip
#define GS_JIT_FP Rbp
#define GS_JIT_SP Rsp
#endif
static void gs_jit_walk_here(const char *fmt, ...) {
    CONTEXT c;
    PVOID image;
    va_list ap;
    RtlCaptureContext(&c);
    while (RtlPcToFileHeader((PVOID)c.GS_JIT_PC, &image)) {
        DWORD64 base, frame;
        PVOID data;
        PRUNTIME_FUNCTION fn = RtlLookupFunctionEntry(c.GS_JIT_PC, &base, NULL);
        if (!fn) return;
        RtlVirtualUnwind(UNW_FLAG_NHANDLER, base, c.GS_JIT_PC, fn, &c, &data, &frame, NULL);
    }
    if (!c.GS_JIT_PC) return;
    gs_jit_frame f = { (void *)c.GS_JIT_PC, (void *)c.GS_JIT_FP, (void *)c.GS_JIT_SP };
    va_start(ap, fmt);
    gs_jit_walk(&f, fmt, ap);
    va_end(ap);
}
#else
static void gs_jit_walk_here(const char *fmt, ...) {
    gs_jit_frame f = { (void *)gs_jit_walk_here, __builtin_frame_address(0), NULL };
    va_list ap;
    va_start(ap, fmt);
    gs_jit_walk(&f, fmt, ap);
    va_end(ap);
}
#endif

/* After an abort's message (gs_fail), the Goose frames that led to it. */
static void gs_jit_trace(void) {
    if (gs_jit_walk) gs_jit_walk_here("");
}
/* TinyCC's in-memory runner cannot place thread-local storage, so a
   threaded JIT unit keeps its thread-local state here, where the host
   compiler does, and reaches it through gs_jit_tls() or, on x86-64 Linux,
   inline at a fixed offset from %fs. The runtime's three (gs_jit_tls_t)
   come first; the generated code's own (gs_unit_tls_t, which the code
   generator gathers) start at GS_JIT_TLS_UNIT. Both sizes must match
   src/runtime/runtime.h. */
#define GS_JIT_TLS_SIZE 65536
#ifdef _MSC_VER
#define GS_JIT_TLS_ALIGN __declspec(align(64))
#else
#define GS_JIT_TLS_ALIGN __attribute__((aligned(64)))
#endif
static GS_TLS GS_JIT_TLS_ALIGN char gs_jit_tls_block[GS_JIT_TLS_SIZE];
static void *gs_jit_tls(void) { return gs_jit_tls_block; }

long goose_jit_tls_offset(void) {
#if defined(__x86_64__) && defined(__linux__)
    /* goose is the main executable, so its TLS is in the static block at
       the same offset from the thread pointer in every thread. %fs:0 holds
       the thread pointer itself (the TCB's self pointer). */
    char *tp;
    __asm__("mov %%fs:0, %0" : "=r"(tp));
    return (long)(gs_jit_tls_block - tp);
#else
    return -1;
#endif
}

#define GS_JIT_SYMBOL(f) { #f, (const void *)f },
static const GooseJitSymbol gs_jit_symbols[] = {
    GS_JIT_SYMBOL(gs_jit_tls)
#include "jit_symbols.inc"
    GS_JIT_SYMBOL(memcpy)
    GS_JIT_SYMBOL(memmove)
    GS_JIT_SYMBOL(memset)
    GS_JIT_SYMBOL(memcmp)
    GS_JIT_SYMBOL(memchr)
    GS_JIT_SYMBOL(strlen)
    GS_JIT_SYMBOL(malloc)
    GS_JIT_SYMBOL(calloc)
    GS_JIT_SYMBOL(realloc)
    GS_JIT_SYMBOL(free)
    /* The aligned allocator _aligned_malloc hands chunks out with. */
#ifdef _WIN32
    GS_JIT_SYMBOL(_aligned_malloc)
    GS_JIT_SYMBOL(_aligned_free)
#else
    GS_JIT_ALIGNED_ALLOCS
#endif
    GS_JIT_SYMBOL(abs)
#define GS_JIT_MATH(fn) GS_JIT_SYMBOL(fn) GS_JIT_SYMBOL(fn##f)
    GS_JIT_MATH(sqrt)
    GS_JIT_MATH(sin)
    GS_JIT_MATH(cos)
    GS_JIT_MATH(tan)
    GS_JIT_MATH(asin)
    GS_JIT_MATH(acos)
    GS_JIT_MATH(atan)
    GS_JIT_MATH(atan2)
    GS_JIT_MATH(exp)
    GS_JIT_MATH(log)
    GS_JIT_MATH(log2)
    GS_JIT_MATH(log10)
    GS_JIT_MATH(pow)
    GS_JIT_MATH(floor)
    GS_JIT_MATH(ceil)
    GS_JIT_MATH(round)
    GS_JIT_MATH(trunc)
    GS_JIT_MATH(fabs)
    GS_JIT_MATH(fmod)
    GS_JIT_MATH(cbrt)
    GS_JIT_MATH(hypot)
    GS_JIT_MATH(exp2)
    GS_JIT_MATH(expm1)
    GS_JIT_MATH(log1p)
    GS_JIT_MATH(sinh)
    GS_JIT_MATH(cosh)
    GS_JIT_MATH(tanh)
    GS_JIT_MATH(copysign)
    GS_JIT_MATH(ldexp)
    GS_JIT_MATH(frexp)
    GS_JIT_MATH(acosh)
    GS_JIT_MATH(asinh)
    GS_JIT_MATH(atanh)
    GS_JIT_MATH(erf)
    GS_JIT_MATH(erfc)
    GS_JIT_MATH(tgamma)
    GS_JIT_MATH(lgamma)
    GS_JIT_MATH(logb)
    GS_JIT_MATH(rint)
    GS_JIT_MATH(nearbyint)
    GS_JIT_MATH(fmin)
    GS_JIT_MATH(fmax)
    GS_JIT_MATH(fdim)
    GS_JIT_MATH(nextafter)
    GS_JIT_MATH(remainder)
    GS_JIT_MATH(fma)
    GS_JIT_MATH(scalbn)
    GS_JIT_MATH(scalbln)
    GS_JIT_MATH(ilogb)
    GS_JIT_MATH(lrint)
    GS_JIT_MATH(llrint)
    GS_JIT_MATH(lround)
    GS_JIT_MATH(llround)
    GS_JIT_MATH(modf)
    GS_JIT_MATH(remquo)
    GS_JIT_MATH(nan)
#undef GS_JIT_MATH
    { "exit", (const void *)gs_jit_exit },
    { NULL, NULL }
};
#undef GS_JIT_SYMBOL

const GooseJitSymbol *goose_jit_symbols(void) { return gs_jit_symbols; }

int goose_jit_spawned(void) {
    gs_mutex_lock(&gs_threads_mutex);
    int spawned = gs_numthreads > 0;
    gs_mutex_unlock(&gs_threads_mutex);
    return spawned;
}

int goose_jit_run(int (*entry)(int, char **), void (*cleanup)(void),
                  int argc, char **argv, const char *resource_dir, void *walk) {
    gs_jit_resource_dir = resource_dir;
    gs_jit_walk = (int (*)(gs_jit_frame *, const char *, va_list))walk;
    gs_thread_cap = INT64_MAX;
    gs_jit_status = 0;
    if (!setjmp(gs_jit_jump)) gs_jit_status = entry(argc, argv);
    fflush(NULL);
    /* Main's regions and fault handling, then the program's stack block.
       Workers the program left running are the process's to end, as a
       built program's are (spec 11.2). */
    gs_rt_release();
    cleanup();
    gs_jit_resource_dir = NULL;
    gs_jit_walk = NULL;
    return gs_jit_status;
}