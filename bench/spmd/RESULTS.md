# `simd for` against ISPC: results

December 18 2026, branch `spmd` (the lane lowering through its 64-bit
stage, with the lane layer in vector extensions and in intrinsics). Ryzen 9
9950X3D, Windows 11; MSVC 19.51.36260, clang-cl 22.1.3, ISPC 1.32.0 with
`-O2 --opt=disable-fma`; in WSL, gcc 13.3.0 and clang 20.1.8. Best of 15
runs per program (WSL: best of 3 rounds of 15), one program at a time on an
otherwise idle machine. [README.md](README.md) says what the columns are.

## Windows: MSVC, clang and ISPC

ms, and in parentheses the speedup over Goose scalar (every `simd for` made
a `for`) under the same C compiler and flags. ISPC's time is shown on the
rows of its instruction-set level. `intrin` rows are clang over the lane
layer's intrinsics, which is what MSVC's rows use. No checksum differs.

| kernel | build | Goose scalar | Goose `simd for` | ISPC |
|---|---|---|---|---|
| mandelbrot | MSVC /O2 | 89.8 | 50.1 (1.79x) | 56.4 (1.59x) |
| mandelbrot | MSVC /O2 /arch:AVX2 | 89.9 | 21.7 (4.14x) | 21.9 (4.11x) |
| mandelbrot | MSVC /O2 /arch:AVX512 | 90.4 | 17.9 (5.06x) | 13.8 (6.55x) |
| mandelbrot | clang /O2 | 94.4 | 50.2 (1.88x) | 56.4 (1.67x) |
| mandelbrot | clang /O2 /arch:AVX2 | 93.2 | 21.9 (4.25x) | 21.9 (4.26x) |
| mandelbrot | clang /O2 /arch:AVX512 | 92.3 | 13.2 (7.02x) | 13.8 (6.69x) |
| mandelbrot | clang /O2 intrin | 93.5 | 49.8 (1.88x) |  |
| mandelbrot | clang /O2 /arch:AVX2 intrin | 93.2 | 22.1 (4.22x) |  |
| mandelbrot | clang /O2 /arch:AVX512 intrin | 93.6 | 18.9 (4.95x) |  |
| mandelbrot_i64 | MSVC /O2 | 90.5 | 50.3 (1.80x) | 69.0 (1.31x) |
| mandelbrot_i64 | MSVC /O2 /arch:AVX2 | 89.7 | 22.0 (4.07x) | 29.8 (3.01x) |
| mandelbrot_i64 | MSVC /O2 /arch:AVX512 | 91.4 | 17.9 (5.12x) | 16.7 (5.49x) |
| mandelbrot_i64 | clang /O2 | 96.7 | 50.8 (1.90x) | 69.0 (1.40x) |
| mandelbrot_i64 | clang /O2 /arch:AVX2 | 93.2 | 22.1 (4.22x) | 29.8 (3.13x) |
| mandelbrot_i64 | clang /O2 /arch:AVX512 | 92.5 | 13.2 (7.02x) | 16.7 (5.56x) |
| mandelbrot_i64 | clang /O2 intrin | 94.8 | 50.0 (1.90x) |  |
| mandelbrot_i64 | clang /O2 /arch:AVX2 intrin | 92.8 | 22.0 (4.22x) |  |
| mandelbrot_i64 | clang /O2 /arch:AVX512 intrin | 93.1 | 19.0 (4.89x) |  |
| mandelbrot_bound | MSVC /O2 | 91.0 | 50.1 (1.82x) |  |
| mandelbrot_bound | MSVC /O2 /arch:AVX2 | 89.9 | 21.8 (4.13x) |  |
| mandelbrot_bound | MSVC /O2 /arch:AVX512 | 90.7 | 17.9 (5.06x) |  |
| mandelbrot_bound | clang /O2 | 91.3 | 47.2 (1.94x) |  |
| mandelbrot_bound | clang /O2 /arch:AVX2 | 91.2 | 22.2 (4.12x) |  |
| mandelbrot_bound | clang /O2 /arch:AVX512 | 91.0 | 12.8 (7.09x) |  |
| mandelbrot_bound | clang /O2 intrin | 91.7 | 46.1 (1.99x) |  |
| mandelbrot_bound | clang /O2 /arch:AVX2 intrin | 91.1 | 21.9 (4.17x) |  |
| mandelbrot_bound | clang /O2 /arch:AVX512 intrin | 91.2 | 19.2 (4.75x) |  |
| branchy | MSVC /O2 | 173.0 | 89.6 (1.93x) | 107.1 (1.62x) |
| branchy | MSVC /O2 /arch:AVX2 | 174.0 | 36.0 (4.83x) | 56.9 (3.06x) |
| branchy | MSVC /O2 /arch:AVX512 | 172.6 | 28.3 (6.10x) | 41.1 (4.19x) |
| branchy | clang /O2 | 42.9 | 69.1 (0.62x) | 107.1 (0.40x) |
| branchy | clang /O2 /arch:AVX2 | 42.4 | 29.1 (1.46x) | 56.9 (0.75x) |
| branchy | clang /O2 /arch:AVX512 | 41.0 | 24.4 (1.68x) | 41.1 (1.00x) |
| branchy | clang /O2 intrin | 41.7 | 96.3 (0.43x) |  |
| branchy | clang /O2 /arch:AVX2 intrin | 42.3 | 32.1 (1.32x) |  |
| branchy | clang /O2 /arch:AVX512 intrin | 42.2 | 33.9 (1.24x) |  |
| stencil | MSVC /O2 | 60.7 | 61.7 (0.98x) | 55.4 (1.09x) |
| stencil | MSVC /O2 /arch:AVX2 | 36.3 | 36.6 (0.99x) | 31.0 (1.17x) |
| stencil | MSVC /O2 /arch:AVX512 | 28.2 | 27.9 (1.01x) | 25.3 (1.12x) |
| stencil | clang /O2 | 59.8 | 65.8 (0.91x) | 55.4 (1.08x) |
| stencil | clang /O2 /arch:AVX2 | 36.3 | 38.1 (0.95x) | 31.0 (1.17x) |
| stencil | clang /O2 /arch:AVX512 | 24.0 | 25.5 (0.94x) | 25.3 (0.95x) |
| stencil | clang /O2 intrin | 60.1 | 66.4 (0.90x) |  |
| stencil | clang /O2 /arch:AVX2 intrin | 36.2 | 37.8 (0.96x) |  |
| stencil | clang /O2 /arch:AVX512 intrin | 23.7 | 24.7 (0.96x) |  |
| aobench | MSVC /O2 | 145.8 | 72.6 (2.01x) | 57.9 (2.52x) |
| aobench | MSVC /O2 /arch:AVX2 | 148.6 | 34.9 (4.26x) | 34.1 (4.35x) |
| aobench | MSVC /O2 /arch:AVX512 | 142.5 | 18.0 (7.94x) | 16.5 (8.63x) |
| aobench | clang /O2 | 140.1 | 55.4 (2.53x) | 57.9 (2.42x) |
| aobench | clang /O2 /arch:AVX2 | 143.9 | 28.8 (4.99x) | 34.1 (4.22x) |
| aobench | clang /O2 /arch:AVX512 | 139.9 | 18.0 (7.79x) | 16.5 (8.47x) |
| aobench | clang /O2 intrin | 146.7 | 58.7 (2.50x) |  |
| aobench | clang /O2 /arch:AVX2 intrin | 146.8 | 31.4 (4.67x) |  |
| aobench | clang /O2 /arch:AVX512 intrin | 142.1 | 16.7 (8.51x) |  |
| volume | MSVC /O2 | 205.1 | 299.5 (0.68x) | 54.9 (3.74x) |
| volume | MSVC /O2 /arch:AVX2 | 210.6 | 113.7 (1.85x) | 31.8 (6.63x) |
| volume | MSVC /O2 /arch:AVX512 | 219.2 | 46.6 (4.70x) | 27.3 (8.02x) |
| volume | clang /O2 | 125.0 | 88.0 (1.42x) | 54.9 (2.28x) |
| volume | clang /O2 /arch:AVX2 | 116.3 | 46.1 (2.52x) | 31.8 (3.66x) |
| volume | clang /O2 /arch:AVX512 | 114.5 | 32.0 (3.58x) | 27.3 (4.19x) |
| volume | clang /O2 intrin | 101.3 | 98.2 (1.03x) |  |
| volume | clang /O2 /arch:AVX2 intrin | 85.0 | 49.4 (1.72x) |  |
| volume | clang /O2 /arch:AVX512 intrin | 89.0 | 36.1 (2.46x) |  |
| options | MSVC /O2 | 84.3 | 29.4 (2.87x) | 29.3 (2.88x) |
| options | MSVC /O2 /arch:AVX2 | 96.4 | 14.4 (6.68x) | 14.7 (6.56x) |
| options | MSVC /O2 /arch:AVX512 | 117.6 | 7.6 (15.47x) | 7.4 (15.90x) |
| options | clang /O2 | 48.8 | 29.7 (1.64x) | 29.3 (1.66x) |
| options | clang /O2 /arch:AVX2 | 46.2 | 15.2 (3.05x) | 14.7 (3.15x) |
| options | clang /O2 /arch:AVX512 | 42.2 | 7.4 (5.67x) | 7.4 (5.70x) |
| options | clang /O2 intrin | 50.7 | 29.6 (1.71x) |  |
| options | clang /O2 /arch:AVX2 intrin | 46.2 | 15.2 (3.04x) |  |
| options | clang /O2 /arch:AVX512 intrin | 41.8 | 7.6 (5.50x) |  |
| noise | MSVC /O2 | 109.0 | 92.6 (1.18x) | 20.0 (5.45x) |
| noise | MSVC /O2 /arch:AVX2 | 116.5 | 21.4 (5.44x) | 10.8 (10.82x) |
| noise | MSVC /O2 /arch:AVX512 | 114.4 | 16.4 (6.97x) | 8.4 (13.65x) |
| noise | clang /O2 | 32.3 | 19.5 (1.65x) | 20.0 (1.62x) |
| noise | clang /O2 /arch:AVX2 | 26.9 | 11.2 (2.39x) | 10.8 (2.50x) |
| noise | clang /O2 /arch:AVX512 | 62.3 | 10.1 (6.16x) | 8.4 (7.43x) |
| noise | clang /O2 intrin | 33.0 | 22.2 (1.49x) |  |
| noise | clang /O2 /arch:AVX2 intrin | 27.7 | 13.2 (2.10x) |  |
| noise | clang /O2 /arch:AVX512 intrin | 64.5 | 13.4 (4.83x) |  |
| particles | MSVC /O2 | 37.2 | 53.5 (0.70x) | 38.9 (0.96x) |
| particles | MSVC /O2 /arch:AVX2 | 40.8 | 37.0 (1.10x) | 66.1 (0.62x) |
| particles | MSVC /O2 /arch:AVX512 | 40.5 | 46.0 (0.88x) | 85.9 (0.47x) |
| particles | clang /O2 | 45.4 | 41.8 (1.09x) | 38.9 (1.17x) |
| particles | clang /O2 /arch:AVX2 | 49.4 | 35.1 (1.41x) | 66.1 (0.75x) |
| particles | clang /O2 /arch:AVX512 | 94.7 | 36.0 (2.63x) | 85.9 (1.10x) |
| particles | clang /O2 intrin | 46.4 | 42.9 (1.08x) |  |
| particles | clang /O2 /arch:AVX2 intrin | 36.3 | 36.1 (1.01x) |  |
| particles | clang /O2 /arch:AVX512 intrin | 94.8 | 43.8 (2.16x) |  |
| rayhit | MSVC /O2 | 65.0 | 59.9 (1.09x) | 46.3 (1.40x) |
| rayhit | MSVC /O2 /arch:AVX2 | 59.3 | 20.4 (2.90x) | 36.5 (1.62x) |
| rayhit | MSVC /O2 /arch:AVX512 | 56.3 | 13.1 (4.30x) | 18.9 (2.97x) |
| rayhit | clang /O2 | 61.1 | 63.3 (0.96x) | 46.3 (1.32x) |
| rayhit | clang /O2 /arch:AVX2 | 55.7 | 21.2 (2.62x) | 36.5 (1.52x) |
| rayhit | clang /O2 /arch:AVX512 | 58.3 | 15.3 (3.82x) | 18.9 (3.08x) |
| rayhit | clang /O2 intrin | 63.0 | 58.7 (1.07x) |  |
| rayhit | clang /O2 /arch:AVX2 intrin | 56.0 | 21.2 (2.64x) |  |
| rayhit | clang /O2 /arch:AVX512 intrin | 57.7 | 11.0 (5.23x) |  |

## WSL: gcc and clang

ms. Here "layer off" is the same C built with `-DGS_SPMD=0`, the scalar
loop under the independence pragma, and "layer on" the lowered loop: gcc
over the intrinsics (its default on x86-64), clang over its vector
extensions. Every build of a kernel prints the same checksum.

| kernel | level | compiler | layer off (scalar) | layer on (lowered) | speedup | gcc/clang lowered |
|---|---|---|---|---|---|---|
| mandelbrot | base | gcc | 93.3 | 51.1 | 1.82x | 1.02 |
| mandelbrot | base | clang | 90.6 | 50.3 | 1.80x |  |
| mandelbrot | avx2 | gcc | 91.2 | 24.7 | 3.70x | 1.12 |
| mandelbrot | avx2 | clang | 93.3 | 22.1 | 4.22x |  |
| mandelbrot | avx512 | gcc | 92.8 | 12.7 | 7.31x | 0.95 |
| mandelbrot | avx512 | clang | 93.7 | 13.3 | 7.05x |  |
| mandelbrot_i64 | base | gcc | 93.1 | 49.2 | 1.89x | 0.96 |
| mandelbrot_i64 | base | clang | 90.6 | 51.1 | 1.77x |  |
| mandelbrot_i64 | avx2 | gcc | 91.8 | 25.1 | 3.66x | 1.14 |
| mandelbrot_i64 | avx2 | clang | 93.3 | 22.1 | 4.23x |  |
| mandelbrot_i64 | avx512 | gcc | 92.2 | 12.7 | 7.25x | 0.95 |
| mandelbrot_i64 | avx512 | clang | 93.6 | 13.3 | 7.02x |  |
| mandelbrot_bound | base | gcc | 91.6 | 49.1 | 1.87x | 1.04 |
| mandelbrot_bound | base | clang | 93.0 | 47.3 | 1.97x |  |
| mandelbrot_bound | avx2 | gcc | 91.1 | 25.0 | 3.64x | 1.14 |
| mandelbrot_bound | avx2 | clang | 92.1 | 22.0 | 4.18x |  |
| mandelbrot_bound | avx512 | gcc | 90.5 | 12.7 | 7.12x | 0.95 |
| mandelbrot_bound | avx512 | clang | 92.1 | 13.4 | 6.89x |  |
| branchy | base | gcc | 75.9 | 88.8 | 0.85x | 1.28 |
| branchy | base | clang | 41.0 | 69.4 | 0.59x |  |
| branchy | avx2 | gcc | 76.9 | 30.8 | 2.50x | 1.04 |
| branchy | avx2 | clang | 41.0 | 29.7 | 1.38x |  |
| branchy | avx512 | gcc | 77.2 | 21.1 | 3.67x | 0.84 |
| branchy | avx512 | clang | 40.4 | 25.0 | 1.62x |  |
| stencil | base | gcc | 97.0 | 55.6 | 1.74x | 1.12 |
| stencil | base | clang | 51.4 | 49.5 | 1.04x |  |
| stencil | avx2 | gcc | 97.1 | 35.1 | 2.77x | 1.14 |
| stencil | avx2 | clang | 30.5 | 30.8 | 0.99x |  |
| stencil | avx512 | gcc | 98.1 | 27.1 | 3.62x | 1.06 |
| stencil | avx512 | clang | 24.6 | 25.6 | 0.96x |  |
| aobench | base | gcc | 144.7 | 64.2 | 2.25x | 1.13 |
| aobench | base | clang | 131.1 | 57.0 | 2.30x |  |
| aobench | avx2 | gcc | 142.0 | 34.2 | 4.15x | 1.19 |
| aobench | avx2 | clang | 130.2 | 28.7 | 4.54x |  |
| aobench | avx512 | gcc | 144.1 | 18.6 | 7.75x | 1.06 |
| aobench | avx512 | clang | 126.2 | 17.6 | 7.19x |  |
| volume | base | gcc | 87.2 | 135.5 | 0.64x | 1.72 |
| volume | base | clang | 82.2 | 78.6 | 1.05x |  |
| volume | avx2 | gcc | 93.2 | 57.8 | 1.61x | 1.44 |
| volume | avx2 | clang | 81.0 | 40.2 | 2.01x |  |
| volume | avx512 | gcc | 91.1 | 30.9 | 2.94x | 1.06 |
| volume | avx512 | clang | 81.4 | 29.2 | 2.79x |  |
| options | base | gcc | 124.2 | 29.7 | 4.18x | 1.02 |
| options | base | clang | 48.7 | 29.3 | 1.66x |  |
| options | avx2 | gcc | 120.9 | 14.8 | 8.17x | 0.98 |
| options | avx2 | clang | 45.5 | 15.1 | 3.01x |  |
| options | avx512 | gcc | 121.1 | 7.7 | 15.69x | 1.02 |
| options | avx512 | clang | 39.7 | 7.6 | 5.22x |  |
| noise | base | gcc | 120.1 | 25.4 | 4.72x | 1.08 |
| noise | base | clang | 32.6 | 23.6 | 1.38x |  |
| noise | avx2 | gcc | 112.7 | 13.2 | 8.52x | 1.13 |
| noise | avx2 | clang | 27.4 | 11.7 | 2.34x |  |
| noise | avx512 | gcc | 113.0 | 10.2 | 11.08x | 1.17 |
| noise | avx512 | clang | 48.1 | 8.7 | 5.52x |  |
| particles | base | gcc | 41.9 | 48.2 | 0.87x | 1.13 |
| particles | base | clang | 45.1 | 42.7 | 1.06x |  |
| particles | avx2 | gcc | 42.4 | 35.1 | 1.21x | 1.05 |
| particles | avx2 | clang | 41.1 | 33.5 | 1.23x |  |
| particles | avx512 | gcc | 42.1 | 35.9 | 1.17x | 0.95 |
| particles | avx512 | clang | 73.1 | 37.9 | 1.93x |  |
| rayhit | base | gcc | 57.6 | 57.3 | 1.01x | 0.96 |
| rayhit | base | clang | 54.8 | 59.6 | 0.92x |  |
| rayhit | avx2 | gcc | 52.4 | 23.4 | 2.24x | 1.07 |
| rayhit | avx2 | clang | 52.6 | 21.9 | 2.41x |  |
| rayhit | avx512 | gcc | 53.6 | 15.2 | 3.52x | 1.16 |
| rayhit | avx512 | clang | 52.5 | 13.1 | 3.99x |  |

## What the compiler reported

- mandelbrot.goose:20: lowered, unit 32
- mandelbrot_i64.goose:20: lowered, unit 32
- mandelbrot_bound.goose:22: lowered, unit 32
- mandelbrot_bound.goose:22: 32-bit lanes for `k`: bounded by `maxiter`, unknown here: tested at entry
- mandelbrot_bound.goose:22: entry test: `maxiter` within 2^30; past that, the same loop with those values in 64-bit lanes
- branchy.goose:21: lowered, unit 32
- stencil.goose:25: lowered, unit 32
- aobench.goose:140: lowered, unit 32
- aobench.goose:140: lane by lane (line 112): a declaration of several values, or of a reference, that differ between iterations (line 112)
- volume.goose:162: lowered, unit 32
- volume.goose:162: 64-bit lanes (line 93): a float cast to i64 has no bound: `as i32` keeps it in one register
- volume.goose:162: 64-bit lanes (line 94): a float cast to i64 has no bound: `as i32` keeps it in one register
- volume.goose:162: 64-bit lanes (line 95): a float cast to i64 has no bound: `as i32` keeps it in one register
- options.goose:60: lowered, unit 32
- options.goose:98: lowered, unit 32
- noise.goose:120: lowered, unit 32
- noise.goose:120: 64-bit lanes (line 72): a float cast to i64 has no bound: `as i32` keeps it in one register
- particles.goose:26: lowered, unit 32
- rayhit.goose:27: lowered, unit 32

## Reading it

* **Against ISPC under clang.** At AVX2 the lowered loop runs at 96% or
  more of ISPC's speed on eight of the ten kernels that have an ISPC
  version, and well ahead of it on four: branchy (1.96 times ISPC's speed),
  particles (1.88), rayhit (1.72) and the Mandelbrot with a 64-bit count
  (1.35). The two behind are volume (69%), whose voxel coordinates are
  `i64` casts of floats, which the report names, and stencil (81%), a
  straight-line loop that clang vectorizes from the scalar source already.
* **64-bit integers.** The Mandelbrot with an `i64` count, and the one
  whose bound is read at run time, run at the speed of the `i32` one at
  every level under every compiler: the count is proven or tested to fit
  and kept in 32-bit lanes.
* **Instruction sets.** The speedup over the scalar loop at AVX2 runs from
  1.4 to 5.0 under clang and reaches 7.8 at AVX-512, stencil aside. At
  SSE2, four lanes with neither a blend nor a gather instruction, it is
  between 0.6 and 2.5, below 1 on branchy and rayhit: a lowered loop wants
  its AVX2 and AVX-512 versions (a `simd fn` gets them), and a build
  without flags is the weakest case.
* **MSVC.** Over the intrinsics MSVC is level with clang on options and
  rayhit, and on the three Mandelbrots below AVX-512 (there it is 1.36
  times slower), and within 1.3 times on branchy and aobench. It is 2.5
  times slower than clang on volume and 1.9 times on noise at AVX2, and
  slower than its own scalar loop at SSE2 on volume and particles; clang
  over the same intrinsics is not, so that is MSVC's code for them. Its scalar loops are slower than clang's on
  branchy, options and noise, so its speedups there are the largest in the
  table (15 times on options at AVX-512).
* **gcc.** Over the intrinsics gcc is within 20% of clang on every kernel
  but volume below AVX-512 (1.4 to 1.7 times) and branchy at SSE2 (1.3).
  gcc does not vectorize the scalar stencil, options or noise itself, so
  there the lowering is worth 1.7 to 16 times.
