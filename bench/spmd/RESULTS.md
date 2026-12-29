# `simd for` against ISPC: results

December 19 2026, branch `spmd` (the lane lowering through its 64-bit
stage, with the lane layer in vector extensions and in intrinsics). Ryzen 9
9950X3D, Windows 11; MSVC 19.51.36260, clang-cl 22.1.3, ISPC 1.32.0 with
`-O2 --opt=disable-fma`; in WSL, gcc 13.3.0 and clang 20.1.8. Each program
ran three times, the rounds interleaved, with 15 timed repetitions inside,
on one CPU (`--cpu 8 --rounds 3`); the best is kept.
[README.md](README.md) says what the columns are.

## Windows: MSVC, clang and ISPC

ms, and in parentheses the speedup over Goose scalar (every `simd for` made
a `for`) under the same C compiler and flags. ISPC's time is shown on the
rows of its instruction-set level. `intrin` rows are clang over the lane
layer's intrinsics, which is what MSVC's rows use. No checksum differs.

| kernel | build | Goose scalar | Goose `simd for` | ISPC |
|---|---|---|---|---|
| mandelbrot | MSVC /O2 | 85.8 | 48.6 (1.77x) | 54.0 (1.59x) |
| mandelbrot | MSVC /O2 /arch:AVX2 | 86.1 | 21.1 (4.07x) | 21.2 (4.06x) |
| mandelbrot | MSVC /O2 /arch:AVX512 | 87.8 | 17.4 (5.04x) | 13.3 (6.58x) |
| mandelbrot | clang /O2 | 87.6 | 48.6 (1.80x) | 54.0 (1.62x) |
| mandelbrot | clang /O2 /arch:AVX2 | 89.8 | 21.1 (4.25x) | 21.2 (4.23x) |
| mandelbrot | clang /O2 /arch:AVX512 | 89.7 | 12.7 (7.04x) | 13.3 (6.72x) |
| mandelbrot | clang /O2 intrin | 87.3 | 47.7 (1.83x) |  |
| mandelbrot | clang /O2 /arch:AVX2 intrin | 89.9 | 21.2 (4.24x) |  |
| mandelbrot | clang /O2 /arch:AVX512 intrin | 89.6 | 18.6 (4.83x) |  |
| mandelbrot_i64 | MSVC /O2 | 85.9 | 48.8 (1.76x) | 65.9 (1.30x) |
| mandelbrot_i64 | MSVC /O2 /arch:AVX2 | 86.2 | 21.1 (4.08x) | 29.0 (2.98x) |
| mandelbrot_i64 | MSVC /O2 /arch:AVX512 | 87.8 | 17.5 (5.02x) | 16.1 (5.45x) |
| mandelbrot_i64 | clang /O2 | 87.5 | 48.6 (1.80x) | 65.9 (1.33x) |
| mandelbrot_i64 | clang /O2 /arch:AVX2 | 89.8 | 21.2 (4.24x) | 29.0 (3.10x) |
| mandelbrot_i64 | clang /O2 /arch:AVX512 | 89.6 | 12.8 (7.03x) | 16.1 (5.56x) |
| mandelbrot_i64 | clang /O2 intrin | 87.4 | 48.0 (1.82x) |  |
| mandelbrot_i64 | clang /O2 /arch:AVX2 intrin | 89.8 | 21.1 (4.25x) |  |
| mandelbrot_i64 | clang /O2 /arch:AVX512 intrin | 89.7 | 18.6 (4.83x) |  |
| mandelbrot_bound | MSVC /O2 | 88.2 | 48.9 (1.81x) |  |
| mandelbrot_bound | MSVC /O2 /arch:AVX2 | 87.0 | 21.1 (4.12x) |  |
| mandelbrot_bound | MSVC /O2 /arch:AVX512 | 87.6 | 17.5 (5.02x) |  |
| mandelbrot_bound | clang /O2 | 89.1 | 45.1 (1.98x) |  |
| mandelbrot_bound | clang /O2 /arch:AVX2 | 88.3 | 21.4 (4.13x) |  |
| mandelbrot_bound | clang /O2 /arch:AVX512 | 88.3 | 12.7 (6.93x) |  |
| mandelbrot_bound | clang /O2 intrin | 89.0 | 44.3 (2.01x) |  |
| mandelbrot_bound | clang /O2 /arch:AVX2 intrin | 88.3 | 21.1 (4.18x) |  |
| mandelbrot_bound | clang /O2 /arch:AVX512 intrin | 88.2 | 18.6 (4.75x) |  |
| branchy | MSVC /O2 | 157.0 | 87.4 (1.80x) | 94.3 (1.66x) |
| branchy | MSVC /O2 /arch:AVX2 | 157.1 | 34.9 (4.50x) | 52.5 (2.99x) |
| branchy | MSVC /O2 /arch:AVX512 | 155.6 | 26.7 (5.83x) | 39.2 (3.97x) |
| branchy | clang /O2 | 39.0 | 66.3 (0.59x) | 94.3 (0.41x) |
| branchy | clang /O2 /arch:AVX2 | 38.9 | 27.9 (1.40x) | 52.5 (0.74x) |
| branchy | clang /O2 /arch:AVX512 | 38.4 | 23.7 (1.62x) | 39.2 (0.98x) |
| branchy | clang /O2 intrin | 39.0 | 93.1 (0.42x) |  |
| branchy | clang /O2 /arch:AVX2 intrin | 38.9 | 30.3 (1.28x) |  |
| branchy | clang /O2 /arch:AVX512 intrin | 38.4 | 32.0 (1.20x) |  |
| stencil | MSVC /O2 | 54.6 | 54.5 (1.00x) | 45.6 (1.20x) |
| stencil | MSVC /O2 /arch:AVX2 | 34.0 | 34.3 (0.99x) | 28.1 (1.21x) |
| stencil | MSVC /O2 /arch:AVX512 | 23.4 | 24.2 (0.97x) | 19.9 (1.18x) |
| stencil | clang /O2 | 54.5 | 54.8 (1.00x) | 45.6 (1.20x) |
| stencil | clang /O2 /arch:AVX2 | 34.2 | 34.2 (1.00x) | 28.1 (1.22x) |
| stencil | clang /O2 /arch:AVX512 | 22.5 | 23.7 (0.95x) | 19.9 (1.13x) |
| stencil | clang /O2 intrin | 54.3 | 54.8 (0.99x) |  |
| stencil | clang /O2 /arch:AVX2 intrin | 34.1 | 34.3 (1.00x) |  |
| stencil | clang /O2 /arch:AVX512 intrin | 22.5 | 23.7 (0.95x) |  |
| aobench | MSVC /O2 | 130.6 | 66.5 (1.96x) | 53.1 (2.46x) |
| aobench | MSVC /O2 /arch:AVX2 | 128.6 | 32.3 (3.98x) | 32.0 (4.02x) |
| aobench | MSVC /O2 /arch:AVX512 | 128.5 | 17.1 (7.54x) | 15.3 (8.38x) |
| aobench | clang /O2 | 121.7 | 51.7 (2.35x) | 53.1 (2.29x) |
| aobench | clang /O2 /arch:AVX2 | 121.6 | 26.8 (4.54x) | 32.0 (3.80x) |
| aobench | clang /O2 /arch:AVX512 | 119.2 | 16.6 (7.16x) | 15.3 (7.77x) |
| aobench | clang /O2 intrin | 121.5 | 53.6 (2.27x) |  |
| aobench | clang /O2 /arch:AVX2 intrin | 121.6 | 28.7 (4.24x) |  |
| aobench | clang /O2 /arch:AVX512 intrin | 119.1 | 15.4 (7.74x) |  |
| volume | MSVC /O2 | 152.2 | 249.9 (0.61x) | 44.9 (3.39x) |
| volume | MSVC /O2 /arch:AVX2 | 158.7 | 93.5 (1.70x) | 29.3 (5.42x) |
| volume | MSVC /O2 /arch:AVX512 | 159.4 | 47.4 (3.36x) | 21.3 (7.47x) |
| volume | clang /O2 | 91.6 | 72.7 (1.26x) | 44.9 (2.04x) |
| volume | clang /O2 /arch:AVX2 | 81.6 | 38.6 (2.11x) | 29.3 (2.79x) |
| volume | clang /O2 /arch:AVX512 | 81.1 | 26.5 (3.06x) | 21.3 (3.80x) |
| volume | clang /O2 intrin | 91.6 | 88.5 (1.03x) |  |
| volume | clang /O2 /arch:AVX2 intrin | 81.5 | 45.7 (1.78x) |  |
| volume | clang /O2 /arch:AVX512 intrin | 81.1 | 28.7 (2.83x) |  |
| options | MSVC /O2 | 81.9 | 28.1 (2.91x) | 28.0 (2.92x) |
| options | MSVC /O2 /arch:AVX2 | 90.5 | 14.1 (6.41x) | 14.4 (6.30x) |
| options | MSVC /O2 /arch:AVX512 | 112.7 | 7.4 (15.30x) | 7.1 (15.88x) |
| options | clang /O2 | 46.7 | 28.1 (1.66x) | 28.0 (1.66x) |
| options | clang /O2 /arch:AVX2 | 43.7 | 14.3 (3.04x) | 14.4 (3.04x) |
| options | clang /O2 /arch:AVX512 | 39.3 | 7.3 (5.39x) | 7.1 (5.53x) |
| options | clang /O2 intrin | 46.7 | 28.1 (1.66x) |  |
| options | clang /O2 /arch:AVX2 intrin | 43.8 | 14.4 (3.05x) |  |
| options | clang /O2 /arch:AVX512 intrin | 39.5 | 7.3 (5.45x) |  |
| noise | MSVC /O2 | 94.1 | 86.6 (1.09x) | 17.9 (5.26x) |
| noise | MSVC /O2 /arch:AVX2 | 99.1 | 17.3 (5.72x) | 9.5 (10.45x) |
| noise | MSVC /O2 /arch:AVX512 | 97.2 | 15.1 (6.42x) | 7.8 (12.39x) |
| noise | clang /O2 | 28.9 | 17.6 (1.64x) | 17.9 (1.62x) |
| noise | clang /O2 /arch:AVX2 | 25.0 | 10.9 (2.29x) | 9.5 (2.64x) |
| noise | clang /O2 /arch:AVX512 | 58.1 | 9.4 (6.21x) | 7.8 (7.41x) |
| noise | clang /O2 intrin | 28.9 | 19.2 (1.51x) |  |
| noise | clang /O2 /arch:AVX2 intrin | 25.1 | 11.1 (2.26x) |  |
| noise | clang /O2 /arch:AVX512 intrin | 58.0 | 12.5 (4.65x) |  |
| particles | MSVC /O2 | 30.3 | 45.7 (0.66x) | 31.0 (0.98x) |
| particles | MSVC /O2 /arch:AVX2 | 28.4 | 32.6 (0.87x) | 52.8 (0.54x) |
| particles | MSVC /O2 /arch:AVX512 | 30.2 | 35.5 (0.85x) | 67.5 (0.45x) |
| particles | clang /O2 | 39.0 | 40.1 (0.97x) | 31.0 (1.26x) |
| particles | clang /O2 /arch:AVX2 | 33.8 | 29.1 (1.16x) | 52.8 (0.64x) |
| particles | clang /O2 /arch:AVX512 | 68.1 | 31.9 (2.13x) | 67.5 (1.01x) |
| particles | clang /O2 intrin | 38.9 | 39.0 (1.00x) |  |
| particles | clang /O2 /arch:AVX2 intrin | 33.8 | 32.5 (1.04x) |  |
| particles | clang /O2 /arch:AVX512 intrin | 68.0 | 36.9 (1.84x) |  |
| rayhit | MSVC /O2 | 53.4 | 54.3 (0.98x) | 39.9 (1.34x) |
| rayhit | MSVC /O2 /arch:AVX2 | 51.9 | 19.4 (2.68x) | 30.0 (1.73x) |
| rayhit | MSVC /O2 /arch:AVX512 | 51.5 | 11.9 (4.32x) | 16.3 (3.15x) |
| rayhit | clang /O2 | 51.2 | 58.3 (0.88x) | 39.9 (1.28x) |
| rayhit | clang /O2 /arch:AVX2 | 49.2 | 20.0 (2.45x) | 30.0 (1.64x) |
| rayhit | clang /O2 /arch:AVX512 | 52.7 | 12.2 (4.30x) | 16.3 (3.22x) |
| rayhit | clang /O2 intrin | 51.1 | 52.6 (0.97x) |  |
| rayhit | clang /O2 /arch:AVX2 intrin | 49.1 | 19.8 (2.47x) |  |
| rayhit | clang /O2 /arch:AVX512 intrin | 52.6 | 10.3 (5.13x) |  |

## WSL: gcc and clang

ms. Here "layer off" is the same C built with `-DGS_SPMD=0`, the scalar
loop under the independence pragma, and "layer on" the lowered loop: gcc
over the intrinsics (its default on x86-64), clang over its vector
extensions. Every build of a kernel prints the same checksum.

| kernel | level | compiler | layer off (scalar) | layer on (lowered) | speedup | gcc/clang lowered |
|---|---|---|---|---|---|---|
| mandelbrot | base | gcc | 87.2 | 48.0 | 1.82x | 1.01 |
| mandelbrot | base | clang | 85.6 | 47.6 | 1.80x |  |
| mandelbrot | avx2 | gcc | 85.6 | 23.1 | 3.71x | 1.19 |
| mandelbrot | avx2 | clang | 88.0 | 19.3 | 4.55x |  |
| mandelbrot | avx512 | gcc | 86.3 | 11.9 | 7.25x | 0.96 |
| mandelbrot | avx512 | clang | 82.6 | 12.4 | 6.64x |  |
| mandelbrot_i64 | base | gcc | 87.4 | 46.1 | 1.89x | 0.97 |
| mandelbrot_i64 | base | clang | 85.2 | 47.7 | 1.78x |  |
| mandelbrot_i64 | avx2 | gcc | 85.7 | 23.6 | 3.63x | 1.14 |
| mandelbrot_i64 | avx2 | clang | 88.0 | 20.6 | 4.26x |  |
| mandelbrot_i64 | avx512 | gcc | 86.6 | 11.9 | 7.26x | 0.96 |
| mandelbrot_i64 | avx512 | clang | 88.3 | 12.5 | 7.07x |  |
| mandelbrot_bound | base | gcc | 86.4 | 46.2 | 1.87x | 1.05 |
| mandelbrot_bound | base | clang | 87.6 | 44.2 | 1.98x |  |
| mandelbrot_bound | avx2 | gcc | 86.0 | 23.5 | 3.66x | 1.13 |
| mandelbrot_bound | avx2 | clang | 86.9 | 20.7 | 4.19x |  |
| mandelbrot_bound | avx512 | gcc | 85.0 | 11.8 | 7.18x | 0.95 |
| mandelbrot_bound | avx512 | clang | 86.5 | 12.5 | 6.92x |  |
| branchy | base | gcc | 69.5 | 82.8 | 0.84x | 1.27 |
| branchy | base | clang | 38.4 | 65.5 | 0.59x |  |
| branchy | avx2 | gcc | 69.2 | 28.6 | 2.42x | 1.03 |
| branchy | avx2 | clang | 38.6 | 27.7 | 1.39x |  |
| branchy | avx512 | gcc | 69.7 | 19.8 | 3.53x | 0.85 |
| branchy | avx512 | clang | 37.8 | 23.4 | 1.62x |  |
| stencil | base | gcc | 93.7 | 57.9 | 1.62x | 1.09 |
| stencil | base | clang | 53.1 | 52.9 | 1.00x |  |
| stencil | avx2 | gcc | 94.0 | 39.4 | 2.39x | 1.08 |
| stencil | avx2 | clang | 35.8 | 36.4 | 0.99x |  |
| stencil | avx512 | gcc | 94.3 | 37.8 | 2.50x | 0.97 |
| stencil | avx512 | clang | 37.1 | 38.9 | 0.95x |  |
| aobench | base | gcc | 133.2 | 59.8 | 2.23x | 1.13 |
| aobench | base | clang | 120.2 | 53.1 | 2.26x |  |
| aobench | avx2 | gcc | 130.1 | 31.8 | 4.09x | 1.20 |
| aobench | avx2 | clang | 120.3 | 26.6 | 4.52x |  |
| aobench | avx512 | gcc | 132.9 | 17.3 | 7.69x | 1.06 |
| aobench | avx512 | clang | 115.3 | 16.3 | 7.07x |  |
| volume | base | gcc | 79.7 | 123.6 | 0.64x | 1.70 |
| volume | base | clang | 76.1 | 72.9 | 1.04x |  |
| volume | avx2 | gcc | 83.6 | 53.0 | 1.58x | 1.43 |
| volume | avx2 | clang | 74.1 | 37.1 | 1.99x |  |
| volume | avx512 | gcc | 83.1 | 28.2 | 2.94x | 1.05 |
| volume | avx512 | clang | 75.2 | 26.8 | 2.81x |  |
| options | base | gcc | 113.6 | 27.5 | 4.13x | 1.01 |
| options | base | clang | 45.3 | 27.3 | 1.66x |  |
| options | avx2 | gcc | 113.0 | 13.7 | 8.23x | 0.98 |
| options | avx2 | clang | 42.4 | 14.0 | 3.03x |  |
| options | avx512 | gcc | 112.5 | 7.2 | 15.70x | 1.00 |
| options | avx512 | clang | 37.3 | 7.2 | 5.22x |  |
| noise | base | gcc | 111.5 | 23.8 | 4.69x | 1.09 |
| noise | base | clang | 29.9 | 21.8 | 1.37x |  |
| noise | avx2 | gcc | 104.8 | 12.3 | 8.50x | 1.11 |
| noise | avx2 | clang | 25.3 | 11.1 | 2.28x |  |
| noise | avx512 | gcc | 104.1 | 9.6 | 10.85x | 1.19 |
| noise | avx512 | clang | 44.4 | 8.1 | 5.50x |  |
| particles | base | gcc | 38.4 | 44.5 | 0.86x | 1.13 |
| particles | base | clang | 41.7 | 39.3 | 1.06x |  |
| particles | avx2 | gcc | 38.6 | 32.3 | 1.20x | 1.06 |
| particles | avx2 | clang | 37.0 | 30.6 | 1.21x |  |
| particles | avx512 | gcc | 38.8 | 32.8 | 1.18x | 0.96 |
| particles | avx512 | clang | 66.8 | 34.2 | 1.95x |  |
| rayhit | base | gcc | 52.7 | 54.2 | 0.97x | 0.98 |
| rayhit | base | clang | 50.2 | 55.1 | 0.91x |  |
| rayhit | avx2 | gcc | 49.5 | 21.9 | 2.26x | 1.08 |
| rayhit | avx2 | clang | 48.1 | 20.4 | 2.36x |  |
| rayhit | avx512 | gcc | 49.6 | 14.1 | 3.52x | 1.19 |
| rayhit | avx512 | clang | 47.9 | 11.9 | 4.04x |  |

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

* **Against ISPC under clang.** At AVX2 the lowered loop runs at ISPC's
  speed or better on seven of the ten kernels that have an ISPC version,
  and well ahead of it on four: branchy (1.88 times ISPC's speed),
  particles (1.81), rayhit (1.50) and the Mandelbrot with a 64-bit count
  (1.37). The three behind are volume (76%) and noise (87%), which cast
  floats to `i64` coordinates, as the report says, and stencil (82%), a
  straight-line loop that clang vectorizes from the scalar source already.
  At AVX-512 the same four are ahead (2.12, 1.65, 1.34 and 1.26), and
  ambient occlusion joins the three behind (92%; volume 80%, noise 83%,
  stencil 84%).
* **64-bit integers.** The Mandelbrot with an `i64` count, and the one
  whose bound is read at run time, run at the speed of the `i32` one at
  every level under every compiler: the count is proven or tested to fit
  and kept in 32-bit lanes.
* **Instruction sets.** The speedup over the scalar loop at AVX2 runs from
  1.2 to 4.5 under clang and reaches 7.2 at AVX-512, stencil aside. At
  SSE2, four lanes with neither a blend nor a gather instruction, it is
  between 0.6 and 2.4, and below 1 on branchy, rayhit and particles: a
  lowered loop wants its AVX2 and AVX-512 versions (a `simd fn` gets them),
  and a build without flags is the weakest case.
* **MSVC.** Over the intrinsics MSVC is level with clang on the three
  Mandelbrots below AVX-512, stencil, options and rayhit, and within 1.3
  times on branchy and ambient occlusion. At AVX-512 its Mandelbrots are
  1.37 times slower than clang's, and so are clang's own over the same
  intrinsics (1.46), but not gcc's (0.96), so the layer's code at that
  level is not the whole cause. It is 2.4 times slower than clang on volume and 1.6 times on
  noise at AVX2 (3.4 and 4.9 at SSE2), and slower than its own scalar loop
  on volume at SSE2 and on particles at every level; clang over the same
  intrinsics is not, so that is MSVC's code for them. Ten of volume's 47 ms
  at AVX-512 are the price of the layer's remedy for MSVC's fold of a
  vector add of zero (test/cc_bugs/README.md). Its scalar loops
  are slower than clang's on branchy, options and noise, so its speedups
  there are the largest in the table (15 times on options at AVX-512).
* **gcc.** Over the intrinsics gcc is within 20% of clang on every kernel
  but volume below AVX-512 (1.4 to 1.7 times) and branchy at SSE2 (1.3).
  gcc does not vectorize the scalar stencil, options or noise itself, so
  there the lowering is worth 1.6 to 16 times.
