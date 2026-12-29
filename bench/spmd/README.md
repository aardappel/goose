# `simd for` against ISPC

Eleven kernels, each written in Goose with a `simd for`, measured against
the same source with that loop a plain `for`, and (all but one) against the
same algorithm in ISPC. The suite answers one
question and keeps answering it: does the compiler's lane lowering of a
`simd for` body ([implementation.md §6.16](../../docs/implementation.md#616-par-for-and-simd-for))
give the speed of the compiler built for that programming model, on bodies
with the control flow and the data layouts real kernels have, and leave the
bits the scalar loop leaves?

[RESULTS.md](RESULTS.md) has the current numbers. [BASELINE.md](BASELINE.md)
is the same suite from before the lowering existed, when a `simd for` was
the scalar loop under a pragma; [REDUCTIONS.md](REDUCTIONS.md) measures loops
that sum, count or take a minimum (`run_reductions.py`), and decides which of
them run in lanes; [GCC.md](GCC.md) is how gcc handled the
lane layer's vector-extension implementation, which is why gcc on x86-64
now takes the intrinsics one; `hand/` is the Mandelbrot row lowered by hand
that the design started from.

## Running it

```
python bench/spmd/run_spmd.py                      # Windows: MSVC and clang at three levels, ISPC beside them
python bench/spmd/run_spmd.py --kernels noise,volume --cc clang
python bench/spmd/run_spmd.py --no-ispc --exe <another goose.exe>
python bench/spmd/run_spmd.py --cpu 8 --rounds 3   # pinned, for numbers to keep
python bench/spmd/run_wsl.py --no-fixtures         # the same kernels under gcc and clang in WSL
```

`run_spmd.py` needs ISPC only for its last column (`--ispc <ispc.exe>`,
or `--no-ispc`); ISPC is built with `-O2 --opt=disable-fma`, because Goose
never fuses a multiply and an add. Each program runs `--rounds` times (2),
the rounds interleaved, with `--reps` timed repetitions inside (15), and the
best is kept. Timings are only as good as the machine is idle: `--cpu N`
pins the runs to one CPU, which keeps a table steady on a machine that is
doing something else as well. Both scripts print the compiler's report
(`GOOSE_SPMD_REPORT=1`) for each kernel: whether its loop was lowered, at
which lane unit, which statements ran lane by lane and which values stayed
64 bits wide.

## What is compared

| column | what it is |
|---|---|
| Goose scalar | the kernel with every `simd for` made a `for`, built by the same C compiler with the same flags: what the program costs without the feature |
| Goose `simd for` | the kernel as written. Under MSVC, and under gcc on x86-64, the lowered loop runs over the lane layer's intrinsics; under clang over its vector extensions (the rows marked `intrin` are clang over the intrinsics, to tell the layer's cost from the C compiler's) |
| ISPC | `<name>.ispc`, the same algorithm in ISPC, at the target of the row's instruction set: `sse2-i32x4`, `avx2-i32x8`, `avx512skx-x16` |

The levels are the C compiler's: its default (SSE2), `/arch:AVX2` and
`/arch:AVX512`. A function with a `simd for` would otherwise pick the
widest version the CPU has at run time, so the rows below the widest cap
the versions at their own level (`/DGS_SIMD=0` and `1`), as
`goose build --simd sse2` and `--simd avx2` do. Every program builds its input deterministically, times
only the kernel, and prints `time_ms` and `checksum`, FNV-1a over the
output's bytes. A lowered build whose checksum is not the scalar build's is
flagged in the table, and ISPC's is printed beside them: on every kernel
they agree at every level.

## The kernels

| kernel | what it exercises | after |
|---|---|---|
| mandelbrot | f32 math, an `i32` count, `while k < maxiter && zr*zr + zi*zi <= 4.0` | `hand/` |
| mandelbrot_i64 | the same with the count and the output `i64`, Goose's own integer: narrowed to 32-bit lanes by the compiler | |
| mandelbrot_bound | the same with the bound read at run time: narrowed behind a test at the loop's entry | |
| branchy | an `if`/`else` chain, a nested `if`, Newton's iteration to convergence, a bounded Collatz walk | |
| stencil | a 3x3 blur, straight-line: the control, which the C compilers vectorize unaided | |
| aobench | ambient occlusion: `float3` values, `sqrt`, nested loops, a call of three results | ISPC examples/cpu/aobench |
| volume | a ray marched through a density grid: trilinear gathers, a shadow ray per step, `break` | ISPC examples/cpu/volume_rendering |
| options | Black-Scholes, and a binomial tree in a body-local array | ISPC examples/cpu/options |
| noise | Perlin turbulence: `floor`, chained lookups in a `const` table, selects on hash bits | ISPC examples/cpu/noise |
| particles | an array of structs updated in place, `simd for &p in ps` | |
| rayhit | the nearest of 32 spheres per ray, arrays of structs, `continue` | |

The Goose kernels are written as a Goose programmer writes them, not around
the compiler: 64-bit integers where the type is not spelled, `std`'s `min`,
`max`, `clamp` and `lerp`, structs as values. Where that costs, the
compiler's report says so and the kernel stays as it is (volume and noise
cast a float to `i64`, and the report names the lines).

A new kernel is `<name>.goose` in `kernels/` and its name in `KERNELS` of
both scripts; with `<name>.ispc` and its driver `<name>_main.c` (which
shares `spmd_driver.h`: the reps argument, the clock, the checksum, the
input generator) it gets the ISPC column too.
