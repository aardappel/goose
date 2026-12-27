# Reductions in lanes

A `simd for` that sums, counts, or takes a minimum or maximum (spec §11.3)
can run in the compiler's own lanes or be left to the C compiler, whose
vectorizer does well on some of these loops. These measurements decide which
(`Spmd::When` in `src/codegen_spmd.h`):

| the loop | runs in lanes |
|---|---|
| with a float reduction of `f32` | at every width |
| with a float reduction where every number is an `f64`, or of table lookups | from AVX2 up |
| whole numbers, with a loop, a jump or a call in the body | from AVX2 up |
| whole numbers, straight-line | from AVX2 up under MSVC and gcc, never under clang |
| whole numbers, a table lookup and next to nothing else | never |
| where every statement of the body would run lane by lane | never |

The result is the same bits either way.

```
python bench/spmd/run_reductions.py              # MSVC and clang on Windows
python bench/spmd/run_reductions.py --wsl        # gcc and clang in WSL
python bench/spmd/run_reductions.py --everywhere # lanes also where the rule has none
```

Machine: Ryzen 9 9950X3D, Windows 11, clang-cl 22.1.3 and MSVC 19.51; WSL
Ubuntu 24.04 with gcc 13.3.0. December 26 2026. One CPU, best of 2 runs of 9
repetitions. A cell is nanoseconds per element over 16,384 elements, left to
the C compiler and then in lanes. Below 5%, a difference is noise.

## Whole numbers

MSVC and gcc. gcc at `-O2` vectorizes only loops whose trip count it knows to
be a multiple of a vector's, so it leaves nearly all of these scalar; MSVC
vectorizes the simplest sums, and no minimum, count or product.

| kernel | body | msvc avx2 | msvc avx512 | gcc avx2 | gcc avx512 |
|---|---|---|---|---|---|
| sum_i32_i64 | `i32`: `t += x;` | 0.045 → 0.040 (1.1x) | 0.035 → 0.035 (1.0x) | 0.182 → 0.034 (5.4x) | 0.182 → 0.026 (7.0x) |
| sum_i32_i32 | `i32`: `t += x;` | 0.024 → 0.024 (1.0x) | 0.021 → 0.020 (1.1x) | 0.176 → 0.017 (10.4x) | 0.176 → 0.015 (11.7x) |
| sum_i64 | `i64`: `t += x;` | 0.047 → 0.047 (1.0x) | 0.041 → 0.039 (1.1x) | 0.235 → 0.030 (7.8x) | 0.176 → 0.030 (5.9x) |
| dot_i32 | `i32`: `t += x * ys[i];` | 0.047 → 0.046 (1.0x) | 0.041 → 0.041 (1.0x) | 0.230 → 0.031 (7.4x) | 0.230 → 0.030 (7.7x) |
| dot_i32_i64 | `i32`: `t += (x as i64) * ys[i];` | 0.077 → 0.156 (0.5x) | 0.064 → 0.065 (1.0x) | 0.296 → 0.153 (1.9x) | 0.296 → 0.053 (5.6x) |
| minmax_i32 | `i32`: `lo = min(lo, x); hi = max(hi, x);` | 0.542 → 0.028 (19.4x) | 0.542 → 0.025 (21.7x) | 0.349 → 0.032 (10.9x) | 0.348 → 0.025 (13.9x) |
| min_i64 | `i64`: `lo = min(lo, x);` | 0.540 → 0.056 (9.6x) | 0.540 → 0.045 (12.0x) | 0.525 → 0.045 (11.7x) | 0.525 → 0.044 (11.9x) |
| condsum_i32 | `i32`: `if x > k { t += x; }` | 0.068 → 0.033 (2.1x) | 0.035 → 0.029 (1.2x) | 0.350 → 0.024 (14.6x) | 0.350 → 0.018 (19.4x) |
| condsum_i64 | `i32`: `if x > k { t += x; }` | 0.277 → 0.091 (3.0x) | 0.300 → 0.053 (5.7x) | 0.350 → 0.089 (3.9x) | 0.350 → 0.032 (10.9x) |
| count_i32 | `i32`: `if x > k { n++; }` | 0.360 → 0.057 (6.3x) | 0.360 → 0.042 (8.6x) | 0.208 → 0.057 (3.6x) | 0.215 → 0.025 (8.6x) |
| count2_i32 | `i32`: `if x > k && ys[i] < k { n++; }` | 0.376 → 0.149 (2.5x) | 0.376 → 0.089 (4.2x) | 0.400 → 0.090 (4.4x) | 0.391 → 0.059 (6.6x) |
| sum_u8 | `u8`: `t += x;` | 0.092 → 0.040 (2.3x) | 0.096 → 0.024 (4.0x) | 0.176 → 0.040 (4.4x) | 0.176 → 0.024 (7.3x) |
| count_u8 | `u8`: `if x > 77 { n++; }` | 0.361 → 0.079 (4.6x) | 0.360 → 0.034 (10.6x) | 0.179 → 0.068 (2.6x) | 0.176 → 0.023 (7.7x) |
| sad_u8 | `u8`: `t += abs(x as i32 - ys[i] as i32);` | 0.361 → 0.124 (2.9x) | 0.340 → 0.060 (5.7x) | 0.348 → 0.117 (3.0x) | 0.347 → 0.046 (7.5x) |
| xorhash | `u32`: `h ^= x * 2654435761;` | 0.035 → 0.026 (1.3x) | 0.025 → 0.023 (1.1x) | 0.227 → 0.018 (12.6x) | 0.227 → 0.016 (14.2x) |
| or_u32 | `u32`: `h \|= x;` | 0.024 → 0.021 (1.1x) | 0.022 → 0.018 (1.2x) | 0.176 → 0.016 (11.0x) | 0.176 → 0.016 (11.0x) |
| prod_u32 | `u32`: `h *= x \| 1;` | 0.539 → 0.026 (20.7x) | 0.539 → 0.022 (24.5x) | 0.524 → 0.019 (27.6x) | 0.527 → 0.017 (31.0x) |
| ifelse | `i32`: `let y = ys[i]; if x > k { if y > k { t += x; } else { t += ...` | 0.467 → 0.065 (7.2x) | 0.341 → 0.056 (6.1x) | 0.350 → 0.057 (6.1x) | 0.261 → 0.050 (5.2x) |
| ifmem | `i32`: `if x > k { t += ys[i] * 3; if ys[i] > k { t += zs[i]; } }` | 0.317 → 0.189 (1.7x) | 0.320 → 0.106 (3.0x) | 0.309 → 0.163 (1.9x) | 0.310 → 0.078 (4.0x) |
| cmp_f32 | `f32`: `if x * x + ys[i] * ys[i] < 5000.0 { n++; }` | 0.363 → 0.076 (4.8x) | 0.362 → 0.064 (5.7x) | 0.378 → 0.093 (4.1x) | 0.377 → 0.053 (7.1x) |
| table | `i32`: `t += tab[x & 255];` | 0.115 → 0.117 (1.0x) | 0.115 → 0.117 (1.0x) | 0.179 → 0.178 (1.0x) | 0.177 → 0.177 (1.0x) |
| div_i32 | `i32`: `t += x / (ys[i] \| 1);` | 1.258 → 1.276 (1.0x) | 1.261 → 1.284 (1.0x) | 1.230 → 1.237 (1.0x) | 1.233 → 1.281 (1.0x) |
| collatz | `i32`: `var n = x + 1; var c: i32 = 0; while n != 1 && c < 60 { n = ...` | 19.3 → 15.1 (1.3x) | 23.3 → 12.5 (1.9x) | 29.1 → 16.0 (1.8x) | 30.1 → 14.8 (2.0x) |
| bits | `u32`: `var v = x; var c: i32 = 0; while v != 0 { v &= v - 1; c++; } t += c;` | 0.217 → 0.692 (0.3x) | 0.214 → 0.548 (0.4x) | 0.213 → 0.633 (0.3x) | 0.351 → 0.873 (0.4x) |
| inner8 | `i32`: `var a = x; for j in 8 { a = a * 31 + ys[i]; } t += a;` | 0.300 → 0.153 (2.0x) | 0.301 → 0.082 (3.7x) | 1.444 → 0.226 (6.4x) | 1.486 → 0.114 (13.0x) |
| mandel | `f32`: `let cr = x * 0.01; let ci = ys[i] * 0.01; var r = cr; var m ...` | 0.713 → 0.532 (1.3x) | 0.780 → 0.590 (1.3x) | 0.894 → 0.579 (1.5x) | 0.825 → 0.979 (0.8x) |
| sqrt_count | `f32`: `let s = sqrt(x); if s * 3.0 > ys[i] { n += 2; } else { n += 1; }` | 0.996 → 0.113 (8.8x) | 0.995 → 0.056 (17.8x) | 1.480 → 0.109 (13.6x) | 1.428 → 0.054 (26.4x) |

Where lanes lose:

* `dot_i32_i64` under MSVC at AVX2 multiplies `i64`s that came from `i32`s.
  MSVC has an instruction for that and the lane layer multiplies in full.
* `bits` clears the lowest set bit until none is left. Every C compiler here
  recognizes the loop and counts the bits at once.
* `div_i32` has no vector instruction and runs lane by lane.

Under clang only bodies with a loop run in lanes; its own vectors are as fast
or faster on every other kernel (`--everywhere` shows it):

| kernel | body | clang avx2 | clang avx512 |
|---|---|---|---|
| collatz | `i32`: `var n = x + 1; var c: i32 = 0; while n != 1 && c < 60 { n = ...` | 30.7 → 16.6 (1.8x) | 30.6 → 12.1 (2.5x) |
| bits | `u32`: `var v = x; var c: i32 = 0; while v != 0 { v &= v - 1; c++; } t += c;` | 0.165 → 0.690 (0.2x) | 0.085 → 0.507 (0.2x) |
| inner8 | `i32`: `var a = x; for j in 8 { a = a * 31 + ys[i]; } t += a;` | 0.209 → 0.232 (0.9x) | 0.110 → 0.122 (0.9x) |
| mandel | `f32`: `let cr = x * 0.01; let ci = ys[i] * 0.01; var r = cr; var m ...` | 0.562 → 0.539 (1.0x) | 0.565 → 0.658 (0.9x) |

## Floats

The order of accumulation is fixed by the spec (16 lanes in at most 256
blocks), which no C compiler turns into good vectors by itself:

| kernel | body | clang avx2 | clang avx512 | msvc avx2 | msvc avx512 | gcc avx2 | gcc avx512 |
|---|---|---|---|---|---|---|---|
| fsum | `f32`: `t += x;` | 0.121 → 0.087 (1.4x) | 0.103 → 0.074 (1.4x) | 0.216 → 0.065 (3.3x) | 0.215 → 0.070 (3.1x) | 0.281 → 0.062 (4.5x) | 0.284 → 0.057 (5.0x) |
| fdot | `f32`: `t += x * ys[i];` | 0.142 → 0.100 (1.4x) | 0.115 → 0.087 (1.3x) | 0.245 → 0.089 (2.8x) | 0.244 → 0.098 (2.5x) | 0.369 → 0.074 (5.0x) | 0.371 → 0.063 (5.9x) |
| fsum64 | `f64`: `t += x;` | 0.156 → 0.105 (1.5x) | 0.158 → 0.097 (1.6x) | 0.285 → 0.091 (3.1x) | 0.289 → 0.077 (3.8x) | 0.286 → 0.091 (3.1x) | 0.286 → 0.062 (4.6x) |
| fdot32_64 | `f32`: `t += (x as f64) * ys[i];` | 0.197 → 0.132 (1.5x) | 0.195 → 0.125 (1.6x) | 0.307 → 0.254 (1.2x) | 0.382 → 0.114 (3.4x) | 0.387 → 0.133 (2.9x) | 0.373 → 0.091 (4.1x) |
| fminmax | `f32`: `lo = min(lo, x); hi = max(hi, x);` | 0.372 → 0.156 (2.4x) | 0.381 → 0.130 (2.9x) | 0.803 → 0.148 (5.4x) | 0.800 → 0.237 (3.4x) | 0.447 → 0.153 (2.9x) | 0.450 → 0.177 (2.5x) |
| fcond | `f32`: `if x > 500.0 { t += x; }` | 0.317 → 0.090 (3.5x) | 0.328 → 0.078 (4.2x) | 0.267 → 0.074 (3.6x) | 0.273 → 0.084 (3.2x) | 0.430 → 0.064 (6.7x) | 0.343 → 0.059 (5.8x) |
| fcount | `f32`: `if x > 500.0 { t += x; n++; }` | 0.329 → 0.115 (2.9x) | 0.323 → 0.081 (4.0x) | 0.281 → 0.175 (1.6x) | 0.286 → 0.118 (2.4x) | 0.351 → 0.100 (3.5x) | 0.348 → 0.070 (5.0x) |
| fdist | `f32`: `let d = x - ys[i]; t += d * d;` | 0.148 → 0.103 (1.4x) | 0.118 → 0.090 (1.3x) | 0.376 → 0.094 (4.0x) | 0.375 → 0.088 (4.3x) | 0.383 → 0.092 (4.2x) | 0.386 → 0.063 (6.1x) |
| fifelse | `f32`: `let y = ys[i]; if x > 500.0 { if y > 500.0 { t += x * y; } ...` | 0.169 → 0.114 (1.5x) | 0.139 → 0.103 (1.3x) | 0.397 → 0.122 (3.3x) | 0.402 → 0.115 (3.5x) | 0.461 → 0.105 (4.4x) | 0.476 → 0.100 (4.8x) |
| fsqrt | `f32`: `t += sqrt(x * x + ys[i]);` | 0.148 → 0.119 (1.2x) | 0.130 → 0.094 (1.4x) | 0.135 → 0.110 (1.2x) | 0.839 → 0.099 (8.5x) | 0.883 → 0.107 (8.3x) | 0.809 → 0.074 (10.9x) |
| fpoly | `f32`: `let a = x * 0.001; t += ((((a * 0.1 + 0.2) * a + 0.3) * a + ...` | 0.185 → 0.137 (1.4x) | 0.151 → 0.095 (1.6x) | 0.154 → 0.131 (1.2x) | 0.705 → 0.157 (4.5x) | 0.747 → 0.126 (5.9x) | 0.747 → 0.101 (7.4x) |
| fwhile | `f32`: `var a = x; while a > 1.0 { a = a * 0.5 - 0.1; } t += a;` | 3.137 → 0.886 (3.5x) | 3.310 → 0.769 (4.3x) | 3.093 → 0.918 (3.4x) | 3.049 → 0.867 (3.5x) | 3.043 → 0.874 (3.5x) | 3.011 → 0.525 (5.7x) |
| ftable | `i32`: `t += ftab[x & 255];` | 0.237 → 0.270 (0.9x) | 0.288 → 0.251 (1.1x) | 0.317 → 0.246 (1.3x) | 0.313 → 0.249 (1.3x) | 0.320 → 0.307 (1.0x) | 0.312 → 0.246 (1.3x) |
| fifmem | `f32`: `if x > 500.0 { t += ys[i] * 3.0; if ys[i] > 500.0 { t += zs[i]; } }` | 0.351 → 0.266 (1.3x) | 0.356 → 0.124 (2.9x) | 0.366 → 0.332 (1.1x) | 0.368 → 0.187 (2.0x) | 0.472 → 0.279 (1.7x) | 0.489 → 0.135 (3.6x) |

At SSE2, with four lanes of `f32`, where MSVC does better by itself on the
bodies that mix in an `i64` count, an `f64` sum or reads under a condition:

| kernel | body | clang sse2 | msvc sse2 | gcc sse2 |
|---|---|---|---|---|
| fsum | `f32`: `t += x;` | 0.147 → 0.102 (1.4x) | 0.121 → 0.074 (1.6x) | 0.282 → 0.088 (3.2x) |
| fdot | `f32`: `t += x * ys[i];` | 0.170 → 0.128 (1.3x) | 0.144 → 0.104 (1.4x) | 0.364 → 0.115 (3.2x) |
| fsum64 | `f64`: `t += x;` | 0.216 → 0.215 (1.0x) | 0.185 → 0.185 (1.0x) | 0.334 → 0.335 (1.0x) |
| fdot32_64 | `f32`: `t += (x as f64) * ys[i];` | 0.253 → 0.184 (1.4x) | 0.233 → 0.267 (0.9x) | 0.429 → 0.174 (2.5x) |
| fminmax | `f32`: `lo = min(lo, x); hi = max(hi, x);` | 0.498 → 0.176 (2.8x) | 0.565 → 0.237 (2.4x) | 0.447 → 0.226 (2.0x) |
| fcond | `f32`: `if x > 500.0 { t += x; }` | 0.308 → 0.122 (2.5x) | 0.275 → 0.112 (2.5x) | 0.342 → 0.109 (3.1x) |
| fcount | `f32`: `if x > 500.0 { t += x; n++; }` | 0.356 → 0.207 (1.7x) | 0.273 → 0.359 (0.8x) | 0.344 → 0.262 (1.3x) |
| fdist | `f32`: `let d = x - ys[i]; t += d * d;` | 0.175 → 0.129 (1.4x) | 0.145 → 0.111 (1.3x) | 0.368 → 0.116 (3.2x) |
| fifelse | `f32`: `let y = ys[i]; if x > 500.0 { if y > 500.0 { t += x * y; } ...` | 0.256 → 0.198 (1.3x) | 0.441 → 0.213 (2.1x) | 0.471 → 0.218 (2.2x) |
| fsqrt | `f32`: `t += sqrt(x * x + ys[i]);` | 0.221 → 0.212 (1.0x) | 0.214 → 0.212 (1.0x) | 0.887 → 0.207 (4.3x) |
| fpoly | `f32`: `let a = x * 0.001; t += ((((a * 0.1 + 0.2) * a + 0.3) * a + ...` | 0.294 → 0.227 (1.3x) | 0.223 → 0.227 (1.0x) | 0.744 → 0.216 (3.4x) |
| fwhile | `f32`: `var a = x; while a > 1.0 { a = a * 0.5 - 0.1; } t += a;` | 6.174 → 2.372 (2.6x) | 3.080 → 2.168 (1.4x) | 3.018 → 2.099 (1.4x) |
| ftable | `i32`: `t += ftab[x & 255];` | 0.262 → 0.239 (1.1x) | 0.309 → 0.309 (1.0x) | 0.314 → 0.368 (0.9x) |
| fifmem | `f32`: `if x > 500.0 { t += ys[i] * 3.0; if ys[i] > 500.0 { t += zs[i]; } }` | 0.692 → 0.410 (1.7x) | 0.365 → 0.497 (0.7x) | 0.519 → 0.478 (1.1x) |

A range of 4,096 iterations or fewer has a lane an iteration, so its cost is
mostly in folding the lanes in order. At 1,000 elements `fsum` takes 0.23 to
0.46 ns per element in lanes and 0.7 to 1.9 without.
