# Developer Community 11199457

Filed December 26 2026 as
[Developer Community 11199457](https://developercommunity.visualstudio.com/t/MSVC-1928-to-1951-O1-O2:-C1001-on-tw/11199457),
with the text below. The site's search that day showed other C1001 reports
for nested loops, all of them regressions of 19.52, which compiles this one.

Found December 26 2026 in generated C, for loops with several reductions of
which not all are used. Reproducer: `msvc_dead_loop_guard.c` beside this file.

---

**Title:** MSVC 19.28 to 19.51 /O1 /O2: C1001 on two consecutive loops with the same bound when the first one's result is unused

Two loops in a row count from the same start to the same bound, and nothing
uses what the first one computes. The optimizer stops with C1001.

```c
float least(long long n, const float *a, const float *b)
{
    float s = 0, m = 2.5f;
    for (long long i = 0; i < n; i++) s = s + a[i];
    for (long long i = 0; i < n; i++) m = b[i] < m ? b[i] : m;
    return m;
}
```

```
> cl /c /O2 msvc_dead_loop_guard.c
msvc_dead_loop_guard.c(5) : fatal error C1001: Internal compiler error.
(compiler file 'D:\a\_work\1\s\src\vctools\Compiler\Utc\src\p2\main.cpp', line 262)
```

Expected: it compiles, as it does at /Od and with clang-cl and gcc.

**What it takes.** Both loops are innermost, leave only through their
condition, and neither store nor call anything. The element type does not
matter: integer sums fail as well. Generated and macro-heavy code has such
pairs, where a loop computes several results and a caller uses some.

**Scope.** x64, /O1 and /O2, with and without /arch:AVX2.

**Versions** (Compiler Explorer, x64 /O2): 19.28 of VS 16.8 and older compile
it; 19.28 of VS 16.9 through 19.44, 19.50 and 19.51 (VS 18.6, 19.51.36246)
stop. Locally cl 19.44 (toolset 14.44.35207) and 19.51.36260 (toolset
14.51.36231) stop; 19.52.36725 (toolset 14.52.36725, a preview) compiles it.
VS 2022 17.14 is still serviced and has it, so please consider the fix for
that toolset, and a regression test if 14.52 is right only by chance.

**Workaround.** `_WriteBarrier();` between the two loops, which emits no
instruction. No `/d2` switch I tried short of turning the optimizer off
avoids it.
