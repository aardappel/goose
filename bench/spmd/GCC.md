# The lane layer under gcc (preliminary)

How gcc handles the `simd for` lane layer of `src/runtime/runtime.h`
(GCC vector extensions, written and tuned under clang), against clang on
the same machine and OS, for the four kernels the compiler lowers today.

```
python bench/spmd/run_wsl.py                    # kernels and fixtures, gcc and clang, best of 2 x 15
python bench/spmd/run_wsl.py --rounds 4 --no-fixtures
python bench/spmd/run_wsl.py --no-kernels --cc gcc
```

`run_wsl.py` runs on Windows: this tree's `goose.exe` writes standalone C
(`-O2 --standalone`) for each kernel and each `test/codegen/spmd_*.goose`,
and the script runs itself in WSL to build every file with each compiler at
each level, with `-DGS_SPMD=0` (the scalar loop) and `-DGS_SPMD=1` (the
lowered loop), with Goose's own flags for a Linux build (`cc -O2 <file> -lm
-pthread -ldl`; contraction is off through the runtime's pragma). Levels:
base (x86-64, SSE2), `-mavx2 -mfma`, and `-mavx512f -mavx512bw -mavx512dq
-mavx512vl -mfma`, the first two with a function's versions capped at the
level (`-DGS_SIMD=0` and `1`), which the numbers below predate: when they
were taken gcc built no versions, and it builds them now, as clang does.

Machine: Ryzen 9 9950X3D, Windows 11, WSL Ubuntu 24.04 with gcc 13.3.0 and
clang 20.1.8; December 18 2026, branch `spmd-gcc` from 5ae03212. Other
agents were compiling and benchmarking on the machine throughout, so every
number here is preliminary: the stencil, which streams two 16 MB arrays,
moved by 2x between rounds, and the compute-bound kernels by 5-10%.

## The table

ms, best of 4 rounds of 15 runs, with the gcc layer of this branch. Speedup
is the scalar loop's time (layer off) over the lowered loop's (layer on) for
the same compiler and level; the last column is gcc's lowered time over
clang's. Every build of a kernel prints the same checksum.

| kernel | level | compiler | layer off (scalar) | layer on (lowered) | speedup | gcc/clang lowered |
|---|---|---|---|---|---|---|
| mandelbrot | base | gcc | 93.4 | 49.0 | 1.91x | 0.97 |
| mandelbrot | base | clang | 92.3 | 50.7 | 1.82x |  |
| mandelbrot | avx2 | gcc | 92.8 | 22.4 | 4.15x | 1.03 |
| mandelbrot | avx2 | clang | 92.7 | 21.6 | 4.28x |  |
| mandelbrot | avx512 | gcc | 93.1 | 13.1 | 7.14x | 1.01 |
| mandelbrot | avx512 | clang | 93.8 | 13.0 | 7.24x |  |
| mandelbrot_i64 | base | gcc | 93.9 | 93.2 | 1.01x | 1.16 |
| mandelbrot_i64 | base | clang | 91.5 | 80.3 | 1.14x |  |
| mandelbrot_i64 | avx2 | gcc | 94.4 | 37.3 | 2.53x | 1.10 |
| mandelbrot_i64 | avx2 | clang | 93.1 | 33.9 | 2.75x |  |
| mandelbrot_i64 | avx512 | gcc | 94.0 | 20.8 | 4.51x | 0.99 |
| mandelbrot_i64 | avx512 | clang | 98.1 | 21.1 | 4.65x |  |
| branchy | base | gcc | 78.8 | 82.7 | 0.95x | 1.17 |
| branchy | base | clang | 42.1 | 70.8 | 0.59x |  |
| branchy | avx2 | gcc | 77.4 | 33.8 | 2.29x | 1.11 |
| branchy | avx2 | clang | 40.7 | 30.4 | 1.34x |  |
| branchy | avx512 | gcc | 76.7 | 25.1 | 3.06x | 0.97 |
| branchy | avx512 | clang | 42.3 | 25.7 | 1.64x |  |
| stencil | base | gcc | 111.8 | 67.9 | 1.65x | 0.96 |
| stencil | base | clang | 61.5 | 70.6 | 0.87x |  |
| stencil | avx2 | gcc | 145.2 | 35.0 | 4.15x | 0.96 |
| stencil | avx2 | clang | 35.5 | 36.4 | 0.98x |  |
| stencil | avx512 | gcc | 131.5 | 28.3 | 4.64x | 1.12 |
| stencil | avx512 | clang | 32.7 | 25.3 | 1.29x |  |

The scalar columns differ because clang vectorizes the scalar loop of the
stencil itself and makes a much faster scalar branchy, where gcc at `-O2`
does neither; under gcc the lowering is what vectorizes a straight-line loop
too (the stencil's 1.65-4.6x). The stencil's lowered loop is the same
instructions under both compilers (no compare, select or test in it), so
its gcc/clang column is the memory system's noise.

## What gcc did, and the fix

The first run, with the layer as clang has it (best of 2 x 15), had gcc's
lowered loop behind clang's by 25% on the AVX2 Mandelbrot, 23-102% on every
row of mandelbrot_i64, and 25% and 44% on branchy at base and AVX2. The
assembly showed three operations:

1. **Compares of a vector wider than a register.** An `i64` in a loop of
   unit 32 is a vector of two registers (four at AVX-512's 16 lanes); gcc 13
   compares such a vector lane by lane in scalar code (extract, `cmp`,
   `setl`, `neg`, insert, per lane: 16 of them per compare at AVX-512),
   while clang splits it into register compares. This held for every type
   and level in a survey of `a < b` on generic vectors; register-sized and
   narrower vectors are compared in vector code. Fixed under gcc by
   comparing a register at a time: the operands copied into arrays of
   register-sized vectors (`__builtin_memcpy`, which costs nothing, since
   gcc keeps such a vector in memory anyway, below), compared piece by
   piece, the result copied back and converted to the mask.
2. **`gs_vany`**, the loop over the lanes, which gcc makes an or of shuffled
   halves: eight instructions before the branch at 256 bits where clang
   makes one `vptest`. Fixed under gcc on x86 with `_mm256_testz_si256`,
   `_mm_testz_si128` (SSE4.1) or `_mm_movemask_epi8` (SSE2), and
   `_mm512_test_epi64_mask`.
3. **`gs_vsel`** by bit operations, which gcc makes xor, and, xor, three
   dependent instructions where clang's `?:` is one blend. gcc has no
   vector `?:` in C, so under gcc on x86 the select is `_mm256_blendv_epi8`
   (and `_mm_blendv_epi8` with SSE4.1) for a T as wide as the unit. gcc
   folds the blend into a select on `mask < 0` and, where several blends
   share one mask, computes that compare once before them (`vpcmpgtd`
   against zero, on the loop's critical path); an empty `asm volatile` that
   takes the mask in a register makes each blend's mask its own, and gcc
   then blends with the mask as it is. At 512 bits gcc already makes the
   bit operations one `vpternlogd`, and SSE2 has no blend, so both keep them.

gcc's lowered loop before and after, interleaved in one session (best of
4 x 15; the machine was busier than for the table above, so the after
column runs 5-15% slower than the table's):

| kernel | level | gcc before | gcc after |
|---|---|---|---|
| mandelbrot | base | 55.4 | 54.5 |
| mandelbrot | avx2 | 28.7 | 24.7 |
| mandelbrot | avx512 | 13.8 | 13.7 |
| mandelbrot_i64 | base | 119.1 | 101.4 |
| mandelbrot_i64 | avx2 | 72.5 | 40.4 |
| mandelbrot_i64 | avx512 | 45.4 | 22.1 |
| branchy | base | 94.5 | 95.2 |
| branchy | avx2 | 48.5 | 35.4 |
| branchy | avx512 | 28.0 | 27.5 |

The compare split alone took mandelbrot_i64 from 61 to 48 ms at AVX2 and
from 42 to 29 at AVX-512; with `gs_vany` and the blend it reaches clang's
time (35 against 33; 21 against 21). On the AVX2 Mandelbrot, in a quieter
sitting, the blend without the asm gave 24.3 ms and with it 21.5 (with
`_mm256_blendv_ps`; the layer's `_mm256_blendv_epi8` measured the same,
23.9 against 24.1, interleaved under load), clang 21.1-21.9.

## What remains

- **A vector wider than a register lives in memory under gcc.** Without
  AVX-512 gcc has no machine mode for a 64-byte vector (nor for 32 bytes
  without AVX, nor anything past 64), so such a local is a stack slot, and
  every operation on it loads and stores its halves. clang keeps the halves
  in registers. In mandelbrot_i64 the `i64` counter's update goes through
  a store and a reload every iteration, which is what is left of its gap
  at AVX2 (1.10) and, with the next point, at base (1.16). branchy's
  Newton loop has such a counter too: with it made `i32` in a copy of the
  kernel, gcc's lowered time dropped by 3-4 ms at base and AVX2 (measured
  before the blend's asm was added); the rest of branchy's gap I did not
  take apart. No spelling of one operation fixes this; it needs the wide
  types themselves to be pairs of registers, which is what an intrinsics
  layer does.
- **Ordered 64-bit compares at SSE2** (no `pcmpgtq` before SSE4.2): gcc
  compares even a register of two `i64` lane by lane. An emulation by
  32-bit operations (the overflow-corrected sign of the difference,
  `psrad`, `pshufd`) was tried and was slower on mandelbrot_i64 (102 ms
  against 93), the extra operations landing on the chain through the
  memory-resident counter; it is not in the layer.
- **Operations the four kernels do not use** that gcc 13 also makes scalar
  code of, from a survey of generic vector operations on each type and
  level (clang makes vector code of all of them): shifts by a vector of
  counts of `i8` and `i16` at every level below AVX-512, and of `i32` and
  `i64` at SSE2; `__builtin_convertvector` between `i8` and `i32` lanes at
  every level. Conversions between `i64` and the floats are scalar under
  both compilers below AVX-512DQ.

## Correctness

- The eight `test/codegen/spmd_*.goose` fixtures, built by gcc and clang at
  the three levels with the layer off and on (96 runs), print their expected
  output, and the four `spmd_abort_*` abort with their expected messages.
- `test/spmd_fuzz.py` in WSL with a Linux build of this tree (`--cc
  gcc,clang`, gcc's scalar build the reference): seeds 1000-1499 with
  `--features all,-gather,-struct,-sqrt,-call`, 432 loops lowered (units 8,
  16, 32 and 64), no mismatch; seeds 1-200 with every feature (40 loops
  lowered), one mismatch, not the layer's: clang 20's scalar build at
  AVX-512 (`-DGS_SPMD=0`) of seed 80 crashes with a segmentation fault,
  where gcc's and every lowered build agree with the reference.

## Judgment

gcc can live on the vector-extension layer for loops whose numbers are all
as wide as the unit: with the three gcc spellings above it reaches clang's
time on the f32 Mandelbrot at every level and on everything at AVX-512.
Where a loop mixes widths (an `i64` beside `f32` math, which is Goose's
default integer next to float data), it stays 10-17% behind below AVX-512,
for a reason no operation's spelling reaches: gcc keeps vectors wider than
a register in memory. The intrinsics layer being written for MSVC, with its
wide types as pairs of registers, would serve gcc there; adding its other
missing pieces (variable shifts of narrow lanes, `i8` conversions) to the
vector-extension layer one by one would be the same rewrite.
