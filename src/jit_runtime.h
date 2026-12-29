#pragma once

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    const char *name;
    const void *address;
} GooseJitSymbol;

const GooseJitSymbol *goose_jit_symbols(void);
/* Where the hosted per-thread block that stands in for the JIT unit's
   thread-local variables sits, relative to the thread pointer; -1 where
   the unit cannot read it inline and calls gs_jit_tls() instead. */
long goose_jit_tls_offset(void);
/* Whether the program spawned any worker, which may still be running its
   code: then the compiler must not free that code, but end the process as
   a built executable's exit would (RunJit). */
int goose_jit_spawned(void);
/* `walk` is TinyCC's _tcc_backtrace under goose run -g, which an
   abort then prints the Goose frames with; NULL otherwise. */
int goose_jit_run(int (*entry)(int, char **), void (*cleanup)(void),
                  int argc, char **argv, const char *resource_dir, void *walk);

#ifdef __cplusplus
}
#endif
