# `simd for` against ISPC: the baseline (preliminary)

The kernels of `bench/spmd/kernels`, measured with today's compiler, which
lowers `simd for` to the scalar loop under each C compiler's "iterations are
independent" pragma (`GS_SIMD_LOOP`). This is the reference the lane
lowering of [implementation.md §6.16](../../docs/implementation.md#616-par-for-and-simd-for) is
measured against: the same suite, rerun with `--exe` pointing at the new
compiler.

```
python bench/spmd/run_spmd.py                  # everything, best of 15
python bench/spmd/run_spmd.py --exe <other goose.exe> --kernels mandelbrot,noise
python bench/spmd/run_spmd.py --vec-report     # which simd for loops the C compilers vectorize
```

Compiler: this branch at 03479704 (`spmd`), Release. MSVC 19.51.36260 and
clang-cl 22.1.3 (bundled with VS), ISPC 1.32.0 with `-O2
--opt=disable-fma`, its object linked with a clang-built driver. Ryzen 9
9950X3D, Windows 11. Best of 15 runs, December 18 2026, with other agents
compiling on the machine: the numbers are preliminary, and a row can move
by 20-30% between runs (the stencil's clang SSE2 scalar row was 58 ms in one
run and 71 ms in the next).

## The kernels

| kernel | what | sizes | after |
|---|---|---|---|
| mandelbrot | f32 math, `i32` count, inner `while k < maxiter && zr*zr + zi*zi <= 4.0` | 1021x768, 256 iterations | bench/spmd/hand |
| mandelbrot_i64 | the same, count and output `i64` (Goose's default) | same | |
| branchy | if/else chain, nested if, Newton to convergence, bounded Collatz walk | 1.8M elements; values in runs of 256, integer inputs random | |
| stencil | 3x3 weighted blur of f32, row by row; straight-line, the control | 2000x2000, 40 passes | |
| aobench | ambient occlusion: 3 spheres and a plane, 2x2 subsamples, 8x8 AO rays, xorshift32 per pixel | 256x256 | ISPC examples/cpu/aobench |
| volume | ray marching a 64^3 density grid, trilinear gathers, shadow ray per step, `break` when opaque | 224x224 | ISPC examples/cpu/volume_rendering |
| options | Black-Scholes, and a 64-step binomial put (body-local array, uniform inner loops, max) | 2M options, the first 65536 binomial | ISPC examples/cpu/options |
| noise | Perlin turbulence, 8 octaves: floor, permutation lookups, hash-bit selects, lerps | 512x512 | ISPC examples/cpu/noise |
| particles | array of structs updated in place (`simd for &p in ps`), gravity, bounce off box walls | 100k particles, 300 steps | |
| rayhit | nearest of 32 spheres per ray, arrays of structs, `continue` at a miss of the bound and of a sphere | 2M rays | |

Each program builds its input deterministically (xorshift64 on both
sides), times only the kernel with `os::clock_ns`, and prints `time_ms` and
`checksum`, FNV-1a over the output bytes. Kernels that update in place
(stencil, particles) restart from the input before each timed run, outside
the timing. `<name>.ispc` is the ISPC kernel and `<name>_main.c` its
driver, which shares `spmd_driver.h` (reps, clock, FNV, the generator).

## The table

ms, best of 15; in parentheses the speedup over Goose scalar (every
`simd for` made a `for`) under the same C compiler and flags. ISPC is shown
on the clang row of its instruction-set level: sse2-i32x4 beside clang
`/O2`, avx2-i32x8 beside `/arch:AVX2`, avx512skx-x16 beside
`/arch:AVX512`. No checksum differs anywhere.

| kernel | build | Goose scalar | Goose `simd for` | ISPC |
|---|---|---|---|---|
| mandelbrot | MSVC /O2 | 90.1 | 90.1 (1.00x) |  |
| mandelbrot | MSVC /O2 /arch:AVX2 | 90.5 | 89.1 (1.02x) |  |
| mandelbrot | clang /O2 | 94.0 | 94.1 (1.00x) | 56.3 (1.67x) |
| mandelbrot | clang /O2 /arch:AVX2 | 92.6 | 93.2 (0.99x) | 22.2 (4.17x) |
| mandelbrot | clang /O2 /arch:AVX512 | 92.6 | 92.5 (1.00x) | 13.7 (6.75x) |
| mandelbrot_i64 | MSVC /O2 | 90.2 | 89.7 (1.01x) |  |
| mandelbrot_i64 | MSVC /O2 /arch:AVX2 | 90.5 | 88.6 (1.02x) |  |
| mandelbrot_i64 | clang /O2 | 95.7 | 96.1 (1.00x) | 69.5 (1.38x) |
| mandelbrot_i64 | clang /O2 /arch:AVX2 | 94.7 | 97.9 (0.97x) | 30.1 (3.15x) |
| mandelbrot_i64 | clang /O2 /arch:AVX512 | 93.1 | 93.8 (0.99x) | 16.7 (5.58x) |
| branchy | MSVC /O2 | 175.5 | 177.4 (0.99x) |  |
| branchy | MSVC /O2 /arch:AVX2 | 174.0 | 176.0 (0.99x) |  |
| branchy | clang /O2 | 43.8 | 42.8 (1.02x) | 96.0 (0.46x) |
| branchy | clang /O2 /arch:AVX2 | 42.6 | 42.0 (1.01x) | 54.1 (0.79x) |
| branchy | clang /O2 /arch:AVX512 | 41.8 | 41.8 (1.00x) | 40.6 (1.03x) |
| stencil | MSVC /O2 | 61.8 | 63.5 (0.97x) |  |
| stencil | MSVC /O2 /arch:AVX2 | 35.7 | 35.8 (1.00x) |  |
| stencil | clang /O2 | 71.0 | 57.2 (1.24x) | 84.2 (0.84x) |
| stencil | clang /O2 /arch:AVX2 | 48.3 | 32.7 (1.48x) | 49.1 (0.99x) |
| stencil | clang /O2 /arch:AVX512 | 25.2 | 25.2 (1.00x) | 28.2 (0.89x) |
| aobench | MSVC /O2 | 151.6 | 147.9 (1.02x) |  |
| aobench | MSVC /O2 /arch:AVX2 | 148.5 | 155.1 (0.96x) |  |
| aobench | clang /O2 | 161.1 | 149.9 (1.07x) | 56.4 (2.86x) |
| aobench | clang /O2 /arch:AVX2 | 153.4 | 153.8 (1.00x) | 33.4 (4.60x) |
| aobench | clang /O2 /arch:AVX512 | 137.0 | 130.5 (1.05x) | 15.9 (8.63x) |
| volume | MSVC /O2 | 176.7 | 124.3 (1.42x) |  |
| volume | MSVC /O2 /arch:AVX2 | 199.6 | 148.8 (1.34x) |  |
| volume | clang /O2 | 119.8 | 78.7 (1.52x) | 45.6 (2.63x) |
| volume | clang /O2 /arch:AVX2 | 84.4 | 76.2 (1.11x) | 30.9 (2.73x) |
| volume | clang /O2 /arch:AVX512 | 85.5 | 75.5 (1.13x) | 22.8 (3.76x) |
| options | MSVC /O2 | 84.7 | 84.7 (1.00x) |  |
| options | MSVC /O2 /arch:AVX2 | 92.4 | 94.5 (0.98x) |  |
| options | clang /O2 | 47.1 | 46.1 (1.02x) | 27.8 (1.70x) |
| options | clang /O2 /arch:AVX2 | 43.8 | 43.6 (1.01x) | 14.3 (3.06x) |
| options | clang /O2 /arch:AVX512 | 39.2 | 39.5 (0.99x) | 7.1 (5.54x) |
| noise | MSVC /O2 | 131.5 | 104.0 (1.26x) |  |
| noise | MSVC /O2 /arch:AVX2 | 137.4 | 109.4 (1.26x) |  |
| noise | clang /O2 | 104.4 | 101.9 (1.02x) | 18.2 (5.72x) |
| noise | clang /O2 /arch:AVX2 | 103.9 | 105.0 (0.99x) | 9.5 (10.93x) |
| noise | clang /O2 /arch:AVX512 | 46.4 | 46.7 (0.99x) | 7.9 (5.90x) |
| particles | MSVC /O2 | 30.5 | 30.4 (1.00x) |  |
| particles | MSVC /O2 /arch:AVX2 | 27.8 | 27.6 (1.01x) |  |
| particles | clang /O2 | 38.9 | 40.5 (0.96x) | 31.5 (1.24x) |
| particles | clang /O2 /arch:AVX2 | 33.4 | 36.9 (0.91x) | 53.2 (0.63x) |
| particles | clang /O2 /arch:AVX512 | 67.9 | 67.9 (1.00x) | 67.6 (1.00x) |
| rayhit | MSVC /O2 | 53.6 | 53.8 (1.00x) |  |
| rayhit | MSVC /O2 /arch:AVX2 | 53.3 | 52.9 (1.01x) |  |
| rayhit | clang /O2 | 52.1 | 51.8 (1.01x) | 40.8 (1.28x) |
| rayhit | clang /O2 /arch:AVX2 | 49.7 | 49.8 (1.00x) | 32.3 (1.54x) |
| rayhit | clang /O2 /arch:AVX512 | 53.5 | 53.3 (1.00x) | 18.3 (2.93x) |

What it says:

* **The pragma does nothing for a body with control flow**, in all nine
  kernels that have some, under either compiler at any level (0.91-1.07x,
  within the noise), except volume and noise under MSVC and volume under
  clang SSE2, which were 1.25-1.5x faster in both of two runs. MSVC
  vectorizes no loop of either program, with or without the pragma
  (`/Qvec-report:2`), so it is some other effect of `ivdep` on the code; not
  investigated.
* **What ISPC gets** at AVX2 / AVX-512: aobench 4.6x / 8.6x, noise 10.9x /
  5.9x, mandelbrot 4.2x / 6.8x, options 3.1x / 5.5x, volume 2.7x / 3.8x,
  rayhit 1.5x / 2.9x. The goal set for the lane lowering was 70% of
  these speeds.
* **Where ISPC gets nothing**, and the lowering should not be expected to:
  the stencil (the C compilers vectorize it already, scalar copy included,
  and it is near memory-bound at AVX-512); particles, an array of structs,
  where ISPC's gathers and scatters make it 0.63x at AVX2 and 1.00x at
  AVX-512; and branchy, where ISPC is 0.46x, 0.79x, 1.03x of clang's scalar
  code (below).
* **i64 against i32** (the mandelbrot pair): ISPC pays 1.23x at SSE2, 1.36x
  at AVX2, 1.22x at AVX-512 for the 64-bit count; the scalar loop pays
  nothing.
* clang's scalar code for noise is 2.2x faster at `/arch:AVX512` than at
  AVX2 (46 against 104 ms), and its particles 2x slower (68 against 33 ms);
  neither is from the `simd for` loop, which clang does not vectorize in
  noise; not investigated.

### Why ISPC loses on branchy

The Collatz walk, a quarter of the elements, is nearly all of ISPC's time
(with the walk taken out, ISPC's AVX-512 time fell from 42 to 1.6 ms, in
an experiment at 2M elements). Its inner `if c % 2 == 0 { c = c
/ 2 } else { c = 3 * c + 1 }` becomes two "any lane?" branches per step
(`kortestw` on the even and the odd lanes), which mispredict once lanes
disagree at random, while clang's scalar loop is branch-free (`cmov`) and
latency-bound at about 4 cycles a step. Writing `c >> 1` and `c & 1` changes
nothing (ISPC warns that `%` and `/` of varying ints are slow, but LLVM
turns them into shifts anyway). For the lowering this argues that "skip a
branch whose mask is empty" (4.11) should not be the rule for a short
branch: computing both sides and blending is cheaper there, so the "any
lane?" test wants a cost model, not every `if`.

## What the C compilers vectorize today

`run_spmd.py --vec-report`, per `simd for` loop as today's C carries it
(clang's `-Rpass=loop-vectorize` remarks, MSVC's `/Qvec-report:2`):

| kernel | loop | MSVC /O2 | MSVC /arch:AVX2 | clang /O2 | clang /arch:AVX2 | clang /arch:AVX512 |
|---|---|---|---|---|---|---|
| mandelbrot, mandelbrot_i64 | pixels | scalar (1100) | scalar (1100) | scalar | scalar | scalar |
| branchy | elements | scalar (1100) | scalar (1100) | scalar | scalar | scalar |
| stencil | pixels (two inlined copies) | vectorized | vectorized | width 4 | width 8 | width 16 |
| aobench | pixels | scalar (506) | scalar (506) | scalar | scalar | scalar |
| volume | pixels | scalar (506) | scalar (506) | scalar | scalar | scalar |
| options | Black-Scholes | scalar (1106) | scalar (1106) | width 4 | width 8 | width 16 |
| options | binomial | scalar (1106) | scalar (1106) | scalar | scalar | scalar |
| noise | pixels | scalar (506) | scalar (506) | scalar | scalar | scalar |
| particles | particles | scalar (1200) | scalar (1200) | width 4 | width 8 | width 16 |
| rayhit | rays | scalar (1106) | scalar (1106) | scalar | scalar | scalar |

MSVC's reasons: 1100 control flow in the loop, 1106 an outer loop (it has
an inner one), 506 a loop structural or canonical form failure, 1200 a
loop-carried dependence it cannot rule out (`ivdep` notwithstanding). clang
prints no remark at all for an outer loop: its loop vectorizer only looks
at innermost loops, which is why every kernel with an inner loop stays
scalar whatever the pragma asserts.

Without the pragma (the scalar copy), clang vectorizes the stencil and
Black-Scholes loops the same way (the parameters' `distinct` reaches it), and
the binomial's innermost `k` loop as well; the particles loop it vectorizes
only under the pragma, and that version is no faster (0.91-1.00x), the
`assume_safety` cost-model override that docs/implementation.md §5.13
describes. So of ten kernels the pragma vectorizes one loop that would not be
vectorized otherwise, and it does not pay.

## Checksums: Goose and ISPC agree bit for bit

Every kernel's checksum is the same from Goose scalar under all five C
builds, from Goose `simd for` under all five, and from ISPC at all three
targets. Making them equal took:

* `--opt=disable-fma` for ISPC; Goose contracts nothing, and the drivers
  turn contraction off for their own input generation.
* The same function on both sides where a library would differ: sin and
  cos (aobench) as Taylor polynomials over [-pi, pi]; exp (volume,
  options) as a Taylor polynomial of x/256 squared eight times; log
  (options) as the series of 2 atanh((x-1)/(x+1)) on [0.5, 2]; the
  example's `pow(u, 2j - 64)` as a running product; normalization as a
  division by sqrt where ISPC's aobench uses `rsqrt`. ISPC's library builds
  exp and log from exponent bit manipulation; that form cannot be written
  in a Goose `simd for` body today (refusal 5 below).
* ISPC written with std's formulas where the example has another: lerp as
  `a + (b - a) * t` (the examples' is `(1 - t) * a + t * b`), and std's
  `max(a, b)` / `min(a, b)` (b only where `a < b` / `b < a`) for the slab
  tests and the binomial payoff.
* Float constants exact in f32, or written as the shortest decimal of their
  f32 value: Goose folds a float literal expression at full precision and
  rounds once (spec 6.3), C rounds each literal and operation, so a
  constant such as `0.6 / w` or `STEP * SIGMA` could fold differently. f32
  tunables are typed lets (`let STEP: f32 = 0.03125;`), which are values of
  their type.
* Integer semantics needed no care in these kernels: every `%` and `/` is
  of a non-negative value, every float-to-int conversion in range (Goose
  defines the out-of-range ones, ISPC does not), and the unsigned
  generators wrap alike.

## Checker refusals of the natural version

Each refused version is kept as `kernels/<name>.rejected.goose`, but for
rayhit's, which the checker has accepted since refusal 3 went.

**1. Writing the output at a computed index** (mandelbrot; and the stencil
written the same way). ISPC's form, `out[j * w + i] = k` inside a `simd for i
in w` with `j` the row:

```
error: this path writes into out, which the enclosing function owns: the body of a simd for writes a captured array only through its `for &x` element, at the iteration's index, or through a chunk at it (§11.3)
            out[j * w + i] = k;
```

Changed to `let row = out[j * w..(j + 1) * w];` before the loop and
`row[i] = k`. The rule is the ownership rule as specified (only `a[i]`
is owned); `j * w + i` with `j` uniform is the same disjointness, one slice
away, so the checker could accept it as an affine index of the loop
variable with a uniform offset. Every row kernel here needed the slice.

**2. Two slice parameters of one element type, one read and one written at
`i`** (branchy, options, volume). `fn branchy(xs: f32[:], seeds: i32[:],
out: f32[:])` with `simd for x, i in xs { ...; out[i] = y; }`:

```
error: xs and out are both owned at the iteration's index in this simd for, but may view the same storage: equal indices into two views need not be one element (§11.3); declare one of the two parameters distinct (§7.1), index one array for both, or view two arrays
        out[i] = y;
```

options (`sa[i]` read, `result[i]` written) gets the same message naming
`sa and result`; volume, whose density grid is read at computed indices,
gets the other form:

```
error: grid may alias parameter img, which the iterations of this simd for write (§11.3): declare one of the two parameters distinct (§7.1), read it only at the iteration's index, or take what you need from it before the loop
            row[x] = raymarch(grid, Ray { EYE, dir });
```

Changed to `out: distinct f32[:]` (and `result`, `img`). The hazard is real
(`out` could be `xs[1..]`), the message names the fix, and it is one word;
but it is the word every kernel with an input and an output parameter
needs, where ISPC assumes and C needs `restrict`.

**3. Parameters of different element types** (rayhit). `fn trace(rays:
Ray[:], spheres: Sphere[:], hits: Hit[:])` with `simd for &h, i in hits {
let r = rays[i]; ... }`:

```
error: hits and rays are both owned at the iteration's index in this simd for, but may view the same storage: equal indices into two views need not be one element (§11.3); declare one of the two parameters distinct (§7.1), index one array for both, or view two arrays
        let r = rays[i];
```

A `Ray[:]` and a `Hit[:]` cannot view one storage (Goose has no
reinterpreting view), so this looks like a false positive of a rule that
does not look at element types. A reduced check refuses `xs: i32[:]` read
beside `out: f32[:]` written as well. Changed to `hits: distinct Hit[:]`.

Since December 21 2026 the checker tells two parameters apart by their
element types where neither can hold a value of the other, a `bytes_of`
view excepted (spec §11.3), and `rayhit.goose` is the natural version.

**4. `let` globals read in the body** (aobench). The scene as `let SPHERES:
Sphere[3] = [...]` and `let PLANE = Plane { ... }`, with the image an `f32[:]`
parameter:

```
error: PLANE may alias parameter img, which the iterations of this simd for write (§11.3): read it only at the iteration's index, or take what you need from it before the loop
                    ray_plane_intersect(isect, ray, PLANE);
```

and the same for `SPHERES` once `PLANE` is out of the way. std's own
`float3_0` (vec.goose, a `let` global) is refused the same way:
`float3_0 may alias parameter img, ...`. Changed to `const SPHERES` and
`const PLANE`. Neither global is a type an `f32[:]` can view (a struct, an
array of structs); noise's `let PERM: i32[512]` beside an `f32[:]` output
is accepted, so the rule seems to compare the scalar leaves (f32 fields
against f32 elements) rather than what a slice can view. Spelling a
constant `const` is reasonable, but std and the tutorial spell their
constants `let`, so a programmer meets this on the first `simd for` that
uses one.

The refusal stands: `let` fixes what a name stands for and not its
contents, so `render(PLANE.n, w, h)` hands the loop a writable view of the
global it reads. Since December 21 2026 the rule looks at types (a global
is told apart from a parameter whose element type it cannot hold), and
the message names `const`.

**5. ISPC-style transcendental functions** (options, volume, aobench). The
float-bits conversions that exp and log are built from (exponent in, exponent
out) are `binary::bits_of_f32` and `binary::f32_of_bits`, which are not
`pure`:

```
error: extern fn bits_of_f32 is not declared pure: the iterations of a simd for call only functions without effects (§11.3, §7.10)
        let b = binary::bits_of_f32(x);
```

So the "fast transcendental functions written in Goose" of 4.11 cannot be
written the usual way in a `simd for` today; a pure bit cast (a builtin, or
`pure` on those two externs) is needed first. The kernels use Taylor and
atanh series instead, which need no bits.

## Other friction

* No way to write the largest `i64`: `var best = i64.max;` is a parse error
  (`expression expected, found 'i64'`); the programs write the literal
  `9223372036854775807`.
* No hexadecimal formatting in std; every program carries a ten-line `hex`.
* `bits_of_f32` lives in `binary` and needs the `binary::` prefix even after
  `import binary;` (`unknown function: bits_of_f32`).
* No descending loop: the binomial tree's `for (j = 63; j >= 0; j--)` is
  `for jj in STEPS { let j = STEPS - 1 - jj; ... }`.
* `((next(s) >> 40) as f32) * (1.0 / 16777216.0)` warns that the cast is
  redundant (the integer converts implicitly); fine, but the cast is how a
  C programmer documents the conversion.
* The kernels are inlined into `main` with their arguments (image size,
  `dx`) folded to constants: the C compiler sees `w == 1021` where ISPC
  sees a run-time width. It made no visible difference here, but it means
  the Goose rows measure a slightly easier loop than ISPC's.
* Every kernel computes indices in `i64` where its ISPC twin uses `int`
  (volume's and noise's gathers, aobench's seed): natural Goose, and the
  `i64` cost the mandelbrot pair measures applies to their gathers too.
* None of the kernels hit a compiler bug (crash, wrong output, C that does
  not compile), so there is no `bench/spmd/issues`.

## Unfinished

* The numbers are from a busy machine, two runs; rerun alone before quoting
  any single row.
* The `simd for` column measures only the pragma; the lowering's report
  lines (`GOOSE_SPMD_REPORT=1`) are empty because today's compiler prints
  none, and `run_spmd.py` will show them when it has some.
* Not investigated: why the pragma speeds up volume and noise under MSVC,
  and why clang's scalar noise doubles in speed and its particles halve at
  AVX-512.
