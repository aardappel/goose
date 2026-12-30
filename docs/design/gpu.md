# Goose code on the GPU

<details>
<summary>Table of contents</summary>

- [1. What Goose has today](#1-what-goose-has-today)
  - [1.1 What a program writes twice](#11-what-a-program-writes-twice)
- [2. What the GPU costs](#2-what-the-gpu-costs)
  - [2.1 Fixed costs](#21-fixed-costs)
  - [2.2 Two kernels beside the CPU's loops](#22-two-kernels-beside-the-cpus-loops)
  - [2.3 What the numbers say](#23-what-the-numbers-say)
- [3. Goose compiled for the GPU: what every form needs](#3-goose-compiled-for-the-gpu-what-every-form-needs)
  - [3.1 What the code may hold](#31-what-the-code-may-hold)
  - [3.2 Numbers](#32-numbers)
  - [3.3 Layout](#33-layout)
  - [3.4 Aborts](#34-aborts)
  - [3.5 Floats](#35-floats)
  - [3.6 The emitter](#36-the-emitter)
- [4. Computation](#4-computation)
  - [4.1 `gpu for` over the program's own arrays](#41-gpu-for-over-the-programs-own-arrays)
  - [4.2 `gpu for` over arrays that live on the GPU](#42-gpu-for-over-arrays-that-live-on-the-gpu)
  - [4.3 Kernel functions that the program dispatches](#43-kernel-functions-that-the-program-dispatches)
  - [4.4 GLSL kernels declared from Goose types](#44-glsl-kernels-declared-from-goose-types)
  - [4.5 The four side by side](#45-the-four-side-by-side)
  - [4.6 What other languages did](#46-what-other-languages-did)
- [5. Shading](#5-shading)
  - [5.1 A stage as a function](#51-a-stage-as-a-function)
  - [5.2 What Goose lacks as a shading language](#52-what-goose-lacks-as-a-shading-language)
  - [5.3 Other forms](#53-other-forms)
  - [5.4 What other languages did](#54-what-other-languages-did)
- [6. Both uses](#6-both-uses)
- [7. Recommendation](#7-recommendation)
- [8. Open questions](#8-open-questions)
- [9. Considered and not chosen](#9-considered-and-not-chosen)
- [References](#references)

</details>

Goose programs reach the GPU today through the `gfx` package, with shaders
written in GLSL inside the program. This note is about compiling Goose itself
for the GPU, for two uses. One is computation: a loop or a function of the
program runs as a compute shader. The other is shading: Goose takes the place
of GLSL in the vertex and fragment stages. The note measures what a trip to
the GPU costs beside `par simd for`, sets out what any Goose code compiled for
the GPU needs, and compares the forms each use could take. Nothing here is
built. The timings are of hand-written GLSL run through `gfx` as it is, and
the sizes given for compiler work are estimates.

In short:

* Starting a kernel is cheap, and moving its data is not. On the machine
  measured, `par simd for` wins whenever the data has to come back, unless an
  iteration does thousands of operations per byte it moves.
* Both uses need the same thing, a Goose function printed as a shader, and
  one small change serves both: `embed_shader` takes a function where it
  takes GLSL today. The `gfx` package stays as it is.
* A `gpu for` is the costlier form. It puts a GPU runtime behind generated
  code, and it cannot keep the rule that a marked loop computes what the
  plain loop does. If it is wanted, it should run over arrays that live on
  the GPU.

## 1. What Goose has today

* **Shaders.** `embed_shader` compiles GLSL 450 when the program is compiled.
  Its result is a blob of static data that holds the shader as SPIR-V, MSL
  and HLSL ([stdlib.md](../stdlib.md#shaders),
  [implementation.md §3.14](../implementation.md#314-arithmetic-constants-and-the-rest)).
  The compiler behind it is cute_spirv (`third_party/cute_spirv`), one header
  that checks the GLSL once and prints it in each format. Its GLSL has
  `float`, `int`, `uint` and `bool`, their vectors and square matrices,
  structs and arrays. It has no doubles and no integers of 8, 16 or 64 bits
  ([cf-glsl]). A storage buffer block holds one array of unknown length. Each
  resource's set and binding must be where SDL_GPU expects it, which the
  compiler checks.
* **The device.** `gfx` runs render and compute passes on SDL3's GPU API over
  Direct3D 12, Vulkan and Metal: buffers, textures, pipelines, `dispatch`,
  and read backs that wait for the GPU or are collected later
  ([stdlib.md](../stdlib.md#compute)). It is a package, which the compiler
  fetches when a program first imports it, and its functions run on the main
  thread only ([packages.md](../packages.md)).
* **Loops with independent iterations.** In the body of a `simd for` or a
  `par for`, everything captured is read-only, an iteration writes only what
  it owns (the element or the chunk at its index), locals have fixed sizes,
  and nothing prints, waits or calls C that is not `pure`
  ([spec §11.3](../goose_spec.md#113-parallel-loops-simd-for-par-for-par-simd-for)).
  The compiler checks all of it. A `simd for` body is inlined whole and
  compiled to lanes by the compiler itself, which computes a 64-bit integer
  in 32 bits where it has proven that the value fits
  ([implementation.md §6.16](../implementation.md#616-par-for-and-simd-for)).
  These are close to the rules of a compute shader.
* **Proofs.** In a `checkfree fn` no bounds check may remain, and in an
  `abortfree fn` nothing that can abort
  ([spec §7.14](../goose_spec.md#714-checkfree-fn-no-bounds-check-left),
  [§7.19](../goose_spec.md#719-abortfree-fn-nothing-left-that-can-abort)).

### 1.1 What a program writes twice

A program that draws declares its data once in Goose and once in GLSL. From
`samples/30_mini_minecraft.goose`:

```goose
struct Vertex { pos: float3, normal: float3, uv: float2, shade: f32, material: f32 }

// Every field begins on a 16-byte boundary, exactly as GLSL std140 wants.
struct Scene {
    view_proj: gfx::mat4,
    eye:       float4,
    target:    float4,
    lights:    float4[MAX_LAMPS],
    haze:      float4,
    sun:       float4,
}
```

```glsl
layout(location = 0) in vec3 a_pos;             // Vertex, field by field
layout(location = 1) in vec3 a_normal;
layout(location = 2) in vec2 a_uv;
layout(location = 3) in float a_shade;
layout(location = 4) in float a_material;

layout(set = 3, binding = 0) uniform Scene {    // Scene, in std140
    mat4 view_proj;
    vec4 eye;
    vec4 target;
    vec4 lights[16];                            // MAX_LAMPS
    vec4 haze;
    vec4 sun;
};
```

What the vertex stage hands to the fragment stage is declared twice more, as
five `out`s in one shader and five `in`s in the other, paired by location
number. Nothing checks one side of any pair against the other. A uniform
struct whose size is not the block's is a misuse that `gfx` reports when the
program runs. A field at another offset, a vertex field of another type and a
location that does not match all draw something wrong. A compute shader
repeats the element types of its buffers the same way.

Goose structs are packed ([spec §3.2](../goose_spec.md#32-structs)), and
GLSL's blocks are not: in std140 and std430 a `vec3` is aligned to 16 bytes
([vulkan-layout]). `Scene` matches its block because every field was chosen
to fill 16 bytes. A struct with a `float3` in it needs a `pad` written by
hand.

## 2. What the GPU costs

`bench/gpu_cost/gpu_cost.goose` runs one loop five ways: as a plain `for`, as
a `simd for`, as a `par simd for`, and as a compute shader written by hand in
GLSL, with and without moving its data. It has two kernels:

* The *map* applies `v = r * v * (1 - v)` to each `f32` of an array, a given
  number of times. Its work is the element count times the steps, and it
  moves 4 bytes in and 4 bytes out per element.
* *Bodies* computes the accelerations of n bodies on each other, n squared
  interactions of about 18 float operations, for 16 bytes in and 16 out per
  body.

The machine is a desktop with a Ryzen 9 9950X3D of 2025 (16 cores with
AVX-512, 29 pool threads) and a GeForce RTX 3080 of 2020, under Windows 11.
The program was built with clang-cl 22. Each figure for a loop or a transfer is
the best of its rounds within a run, ten or more for the table of 2.2. The
runs were made in December 2026 while other work ran on the machine.

### 2.1 Fixed costs

The ranges are over five runs on Direct3D 12 and four on Vulkan.

| Step | Direct3D 12 | Vulkan |
|---|---|---|
| `gfx::open_headless`, once per process | 550 to 740 ms, and 1.4 s in the day's first run | 440 to 690 ms |
| the first compute pipeline | 4 to 6 ms, and 68 ms in that first run | 1 to 23 ms |
| a second pipeline | 4 to 7 ms, and 27 ms once | 0.04 to 8 ms |
| the first dispatch of a pipeline | 0.8 to 1.5 ms | 2 to 10 ms |
| a dispatch of one group, waited for | 0.08 to 0.10 ms | 0.06 to 0.07 ms |
| upload, dispatch and read back of 1,024 floats | 0.25 to 0.34 ms | 0.16 to 0.25 ms |
| the same, with its two buffers made and released | 1.0 ms | 0.24 ms |
| two buffers of 64 MB made | 6 ms | 4 ms |
| 64 MB uploaded; 64 MB read back | 9 to 11 ms; 8 to 10 ms | 6 to 8 ms; 8 to 11 ms |
| 256 MB uploaded; 256 MB read back | 53 to 72 ms; 35 to 54 ms | 24 to 52 ms; 34 to 58 ms |

A pipeline costs its milliseconds again in every run of the program. On
Direct3D 12 the package compiles the blob's HLSL with the system's compiler
when the pipeline is made, and SDL_GPU keeps no pipeline cache on any
backend. Microsoft lists that compiler and Shader Model 5.1 as deprecated for
Direct3D 12 ([fxc-deprecated]).

### 2.2 Two kernels beside the CPU's loops

Times in milliseconds, from one run on Direct3D 12. "Resident" is the
dispatch alone, with the data already on the GPU and the result left there.
"Round trip" uploads the input, dispatches, and reads the result back into
the program's array.

| Loop | `for` | `simd for` | `par simd for` | GPU, resident | GPU, round trip |
|---|---:|---:|---:|---:|---:|
| map, 2^20 elements, 16 steps | 6.2 | 0.38 | 0.03 | 0.13 | 1.1 |
| map, 2^24 elements, 1 step | 5.6 | 3.5 | 1.5 | 0.28 | 17 |
| map, 2^24 elements, 16 steps | 98 | 6.4 | 1.8 | 0.29 | 17 |
| map, 2^20 elements, 256 steps | 266 | 16.5 | 0.70 | 0.37 | 2.5 |
| map, 2^24 elements, 256 steps | 4,264 | 264 | 11.3 | 1.3 | 20 |
| bodies, 4,096 | 26 | | 0.27 | 0.36 | 0.56 |
| bodies, 16,384 | 421 | | 2.3 | 1.3 | 1.6 |
| bodies, 65,536 | | | 34 | 9.9 | 10.5 |

A blank was not run. Across four runs the large rows varied by up to a
third, and the round trips of about a millisecond by up to two times. A fifth
run, made while another program loaded the machine and its GPU, was slower in
every column, by a quarter to several times. Vulkan's times are the same
within a tenth on the large rows and up to a quarter shorter on the small
ones.

### 2.3 What the numbers say

* **Starting a kernel is cheap, and opening the device is not.** A dispatch
  that is waited for costs a tenth of a millisecond, and a pipeline a few
  milliseconds once per run. The device costs half a second. A program whose
  only use of the GPU is one loop pays that before its first iteration.
* **Moving the data costs more than computing on it.** 64 MB up and 64 MB
  back take 17 ms. In that time the thread pool has done the whole map over
  them at 256 steps and half of it again. In the time one byte takes to
  cross, the pool does 150 to 300 float operations. With the GPU's own time
  counted, a round trip wins from a few hundred operations per byte moved:
  the map at 256 steps does 96 and loses by 1.8 times, and bodies at 16,384
  does 9,000 and wins by 1.4 times.
* **A round trip has a floor of a quarter of a millisecond.** The pool
  finishes a million elements at 16 steps in 0.03 ms. Bodies at 4,096 does
  2,300 operations per byte and still loses, to the floor.
* **Data that stays on the GPU changes the picture.** Without the transfers
  the GPU is 5 to 9 times as fast as the pool on the large maps and 3.4
  times on bodies at 65,536. On the smallest rows, a million elements at 16
  steps and 4,096 bodies, the pool wins either way.
* **The comparison is with sixteen cores of AVX-512.** Against one of them,
  the `simd for` column, the round trip wins by 13 times on the largest map.
  A laptop with four cores is nearer that column than the pool's. A machine
  whose GPU shares the CPU's memory could skip the copies, but SDL_GPU has no
  such path: only a transfer buffer can be mapped, and it copies on every
  backend.
* **The results are not the plain loop's.** `par simd for` gave the plain
  loop's bits in every run. So did the GPU for the map. For bodies, 97% of
  the GPU's results differ from the plain loop's in their last bits, by up to
  two parts in a million. [Section 3.5](#35-floats) has the reasons.

The guide's example makes the same point at the size a program would first
try. Its Mandelbrot of 1021x768 takes 91 ms as a plain loop and 0.9 ms as a
`par for` over `simd for` rows
([parallel_loops.md](../parallel_loops.md#which-of-them-a-loop-gets)).
Reading its 3 MB of results back from a GPU costs about that much alone.

## 3. Goose compiled for the GPU: what every form needs

Every form below, for either use, comes down to one thing: a Goose function,
with everything it calls inlined into it, printed as a shader. This section
is about what that needs, whatever the surface looks like.

### 3.1 What the code may hold

| A shader has no | What Goose has for it |
|---|---|
| heap, and no stack that grows | the rule of a marked loop's body: no local or temporary of variable size, so nothing needs a data stack |
| recursion | recursive functions are declared `recursive` ([spec §7.8](../goose_spec.md#78-recursion)), and a `simd for` body already refuses to call one |
| call through a pointer | function values are static ([spec §7.6](../goose_spec.md#76-static-function-values)), and a `simd for` body is inlined whole |
| pointer in memory | an element that holds a reference, a slice or a relative reference cannot be a buffer's. A reference to a local or to the body's own element is another name for it, as the lane emitter resolves it (`src/codegen_spmd.h`) |
| effect outside its buffers | the rule of a marked loop: no `print`, queue, thread or `exit` |
| C library | `math`'s `sin`, `exp` and the rest are `extern pure fn`s into the C library, and each needs the name it has in a shader |
| way to abort | [section 3.4](#34-aborts) |

So the subset is the body of a `simd for`, less what the next sections take
away. Its messages would be those of marked loops, with a few new ones for
numbers. What other systems forbid in a kernel is close to the same list:

| System | Not allowed in a kernel |
|---|---|
| CUDA C++ ([cuda-restrictions]) | exceptions, run-time type information, recursion in kernel entry functions |
| OpenCL C, SYCL ([opencl-restrictions], [sycl-2020]) | recursion, function pointers, allocation, virtual functions |
| WGSL ([wgsl]) | recursion, storing a pointer; only 32-bit integers |
| rust-gpu ([rust-gpu]) | allocation; a panic is an early exit since version 0.9 |
| CUDA.jl ([cudajl]) | allocation, input and output, run-time dispatch |
| Mojo ([mojo-gpu]) | raising |
| Chapel ([chapel-gpu]) | allocation, calls of externs; bounds checks are turned off |

The one new mechanism is the shader's name for an extern. It can be a table
in the compiler, or a second name on the declaration, beside the C one. The
second lets a package add its own, as `gfx` would for sampling a texture.

### 3.2 Numbers

* **64-bit integers.** A length, an index and an untyped literal are `i64`.
  cute_spirv has no 64-bit integer, nor has HLSL below Shader Model 6 or WGSL
  ([hlsl-scalar], [wgsl]). In Vulkan they are a device feature, which
  SDL_GPU turns on only when asked, and which 94% of the reports from Windows
  and 53% of those from Android have ([gpuinfo]). The lanes of `simd for`
  already compute an `i64` in 32 bits where the bounds-check pass bounds it,
  and test a bound that is only known at run time when the loop is entered.
  The same facts serve here. The difference is that a value that stays 64
  bits wide is an error, where in lanes it is a slower loop. `--simd-report`
  names such values today.
* **Doubles.** cute_spirv, Metal and WGSL have none, and in Vulkan they are a
  feature that 84% of the reports from Windows and 4% of those from Android
  have ([msl-spec], [gpuinfo]). An `f64` in such code is an error.
* **Small integers.** A `u8` or an `i16` computes at its own width in Goose
  ([spec §6.2](../goose_spec.md#62-integer-semantics)). A shader computes in
  32 bits, so the emitter wraps each result to the width its type has.
* **Operations GLSL leaves open.** Goose defines `%` as Euclidean, masks a
  shift count to the width, and turns a float into an integer by truncating
  and wrapping, with NaN as 0
  ([spec §6.3](../goose_spec.md#63-conversions)). GLSL leaves each of these
  undefined somewhere. The emitter writes them out, at a few operations
  each.

### 3.3 Layout

A buffer's bytes have to mean the same to the program and to the shader.
There are three ways to get that.

1. **Admit only types whose packed layout is also std430's.** These are the
   scalars of 32 bits, `float2`, `float4`, and structs padded by hand, as
   programs pad for std140 today. The compiler checks, and its message names
   the field. This is the least work, and it refuses a `float3` field.
2. **Convert at the upload and at the read back.** The package repacks each
   element. This costs a pass over the data and a second copy of it, and
   makes an update of part of a buffer a conversion as well.
3. **Treat a buffer as words.** The shader declares an array of `uint` and
   reads a field at Goose's own offset, with a bit cast for a float. Any
   struct whose numbers lie at multiples of four bytes then works as it is,
   uploaded with `bytes_of` and read back in place.

`bench/gpu_cost/word_buffers.goose` tries the third. A step over one million
particles of 28 bytes, `struct Particle { p: float3, v: float3, m: f32 }`,
which no std430 struct matches, leaves the same bytes on the GPU as a
`par simd for` leaves in the program, on both backends. Words have a price
where loads dominate. Bodies written with four word loads per body in place
of one `vec4` load ran 3 to 8% slower at 16,384 bodies. At 65,536 the runs
varied with other work on the GPU; in the quietest, words were 24% slower on
Direct3D 12 and 35% on Vulkan. An emitter can use the wider load where an
element's size and fields allow it.

A field narrower than four bytes is read by a shift and a mask. It cannot be
written by itself: two iterations that store different bytes of one word
race. So an array of `u8` that the iterations write cannot be a buffer. Of
the five marked loop nests in `samples/` and `bench/goose`, four write one,
since they work on images of bytes. (The kernels of `bench/spmd` came from
ISPC and compute in `f32`.) On a GPU an image is a texture, and the dialect
has `r8` and `rgba8` storage images.

For a uniform block the compiler writes both sides, the declaration and the
code that fills it, so its layout is nobody else's business. HXSL packs a
shader's parameters into arrays of `vec4` and rewrites each read of a field
as an index and a swizzle ([hxsl-flatten]).

Two other proposals touch this. Column arrays ([soa.md](soa.md)) would make
each field a buffer of scalars, which has no layout to disagree about. And
structs that declare an alignment (open item 10 of the spec's
[Appendix B](../goose_spec.md#appendix-b-todo--open-items)) would let a
program write a type in the GPU's layout, for the types written with that in
mind.

### 3.4 Aborts

A bounds check the compiler could not remove, a division by zero and an
`assert` have no form on a GPU, and there is no safe default to fall back
on. An access out of bounds is undefined in Vulkan unless a feature is turned
on, which SDL_GPU leaves off ([vulkan-robust]). In Direct3D a load out of
bounds gives 0 and a store is dropped ([dxil]). WGSL lets an implementation
choose among a trap, zero, and another place in the buffer ([wgsl]), and CUDA
fails the whole context ([compute-sanitizer]). There are three policies.

* **Refuse.** The code must be `abortfree` in the sense of spec §7.19: every
  check proven away, or the function does not compile, with the message
  `abortfree fn` gives. A lookup at a computed index then needs a clamp, a
  mask, or an index of the array's own type. Index types fit well here, since
  a `u32 in cells` stored in a buffer is in range by its type
  ([spec §3.11](../goose_spec.md#311-index-and-bound-types)). The result is a
  proof, which none of the systems above offers for arbitrary indexing.
* **Record and stop.** A failing check writes a flag and its place into a
  small status buffer and ends its invocation, and the program aborts when it
  next reads the status. Futhark does this, at a geometric mean of 1.04 times
  the unchecked time ([futhark-bounds]). The abort comes later than the plain
  loop's, after other iterations have written.
* **Clamp or skip silently.** This changes what a program computes without
  telling anyone, and Goose does not do that anywhere else.

A dispatch runs whole groups, so its last group reaches past the array. For
the invocation's own index, a failed bounds check is therefore not an error:
the invocation does nothing.

The checks of a debug build, on overflow and on casts, are left out of a
shader. The same function called on the CPU has them.

### 3.5 Floats

A marked loop computes what the plain loop computes, bit for bit, a NaN's
sign and payload excepted. A shader cannot promise that.

| | `+`, `-`, `*` | `/` | `sqrt` | May fuse and reorder |
|---|---|---|---|---|
| Vulkan ([vulkan-fp]) | correctly rounded | within 2.5 units in the last place | as `1 / inversesqrt`, which has 2 | yes, unless an operation is marked `NoContraction` |
| Direct3D ([d3d-fp], [dxil]) | within half a unit | may be a multiplication by a reciprocal that has 1 | within 1 | yes, unless marked `precise` |

Metal compiles with fast math unless it is told otherwise, and SDL_GPU does
not tell it. Operations may then be fused and reordered, and what a NaN or an
infinity does is undefined ([msl-spec]). Denormal numbers may be flushed to
zero in Vulkan and must be in Direct3D. cute_spirv has no `precise`, so today
nothing can be marked. If it had, `/` and `sqrt` would still round
differently from the CPU, and `sin` and `exp` are looser still.

The measurements agree. The map offers nothing to fuse and has no division,
and its results were the plain loop's on both backends. Bodies has sums of
products, a division and a square root, and 97% of its results differ. On
Direct3D 12 the same kernel gives different bits when it is written with word
loads than with `vec4` loads, in 80% of its results, so there the result also
depends on how the shader is spelled.

Two things follow.

* A qualifier that sends a loop to the GPU cannot be a permission in the
  sense `par` and `simd` are
  ([child_threads.md](child_threads.md#11-constraints-on-later-work)). It
  changes results, between the GPU and the CPU and between two GPUs.
* Integer code is exact everywhere. A test of the emitter can demand equal
  bits for integers and has to allow a tolerance for floats.

### 3.6 The emitter

**What it prints.** GLSL text for cute_spirv is the choice that reuses what
exists: one printer in the compiler, and the path from GLSL to SPIR-V, HLSL
and MSL stays as it is. cute_spirv also prints WGSL, which a WebGPU target
would need ([wasm.md](wasm.md)). The price is its dialect: 32-bit numbers
only, and no `precise`. Its author takes requests, and the copy in
`third_party` is kept unmodified so that changes go upstream first. Printing
SPIR-V directly would leave Direct3D 12 and Metal without a shader, or need
SPIRV-Cross beside it.

**What it reuses.** The lane emitter already treats a body the way a shader
needs it. A struct value is its leaves, a reference is another name for a
place, and a field of an element is loaded at the element's stride. Its
classification of values as the same in every iteration, linear in the index,
or varying tells which captured values are uniforms. Masks are not needed: an
invocation has its own control flow, so the body is printed as the scalar
loop is.

**Its size.** The lane emitter has 4,300 lines for a harder job. A printer
for the subset, with its checks and messages, is perhaps 2,000 to 4,000
lines. That is far less than a general translator, since the body is already
checked and restricted and the path from GLSL on exists: naga and ispc are 3
and 4 MB of source ([ispc-dev]). Estimates of this kind have been low by a
factor of two to four before ([llm_frontier.md](llm_frontier.md#12-order)).

**Its test.** The same function compiled to C and to a shader, run on
generated inputs and compared, as `test/spmd_fuzz.py` compares lanes with the
scalar loop. Linux CI has a Vulkan device without a GPU for this, Mesa's
lavapipe ([testing.md](../testing.md)).

## 4. Computation

The four forms differ mostly in one thing: who decides when data crosses
between the program and the GPU.

### 4.1 `gpu for` over the program's own arrays

A third qualifier beside `simd` and `par`. This is a sketch:

```goose
fn accelerations(ps: const float4[:], acc: distinct float4[:]) {
    gpu for &a, i in acc {
        var sum = float3 { 0.0, 0.0, 0.0 };
        for q in ps { sum = sum + pull(ps[i], q); }
        a = float4 { sum.x, sum.y, sum.z, 0.0 };
    }
}
```

The compiler would check the body by the rules of `par for` and of
[section 3](#3-goose-compiled-for-the-gpu-what-every-form-needs), and then
sort what the body captures:

* numbers and small structs go into a uniform block;
* an array that is only read becomes a read-only buffer, uploaded whole;
* an array the iterations own becomes a read-write buffer. It is read back
  after the loop, and uploaded before it unless every iteration provably
  assigns its whole element.

At the loop, generated code would open the device if it is not open, make
the pipeline if it is not made, find or make the buffers, upload, dispatch,
wait, and read back.

For it:

* One word on a loop that exists. Nothing else in the program changes, and
  the rules are ones the programmer knows from `par for`.
* A loop with much work per byte gains, as bodies does from 16,384 up, and
  gains more on a machine with fewer cores.
* The loop has a CPU form. A debug build, or a machine without a device, can
  run it as the plain loop.

Against it:

* **Every loop pays its round trip.** Two loops in a row over one array move
  it up and back twice. The loop must also be waited for, since the program
  may read the array next, so read backs cannot be collected later.
* **It uploads what is captured, not what is read.** A loop that looks up 100
  entries of a large table uploads the table, each time. Static data aside,
  nothing tells the runtime that an array has not changed since the last
  loop.
* **Whether the word helps depends on sizes that are known at run time**
  ([section 2.3](#23-what-the-numbers-say)). The qualifier either always
  offloads, and slows small loops by a quarter of a millisecond, or the
  runtime guesses.
* **The results change** ([section 3.5](#35-floats)), and with a CPU form
  beside it the same program gives different bits on different machines.
* **Few loops qualify as they are written.** Loops that write bytes do not
  ([section 3.3](#33-layout)), nor do loops over `f64` or `i64` elements
  ([section 3.2](#32-numbers)). `samples/21_raytrace.goose`, the kind of
  loop one would mark first, shades by a `recursive fn`.
* **The runtime moves into the language.** The generated code has to call a
  GPU runtime: the `gfx` package, which a program then depends on without
  importing it, or a second one inside the language's own runtime. SDL_GPU's
  command buffers belong to the thread that acquired them ([sdl-cmd]), and
  `gfx` is for the main thread only, so a `thread_fn` worker could not run
  such a loop.
* **A long loop has to be cut up.** Windows resets a GPU that does not
  answer for two seconds, and the program's device is lost ([tdr]). One
  dispatch must stay well below that, so the runtime would slice a long loop
  without knowing how long an iteration takes.
* **Limits become the loop's.** SDL_GPU binds at most 8 buffers that a
  compute shader reads and 8 that it writes, a buffer is below 4 GB, and
  Vulkan promises only 128 MB for one binding.
* **It is a map and nothing more.** Atomics, memory shared by a group,
  textures and dispatches sized by an earlier one have no form in a loop
  whose meaning is the plain loop's.

### 4.2 `gpu for` over arrays that live on the GPU

The loop stays, and the hidden transfer goes. The arrays such a loop touches
are not the program's own but the GPU's. A sketch, with the type as a library
handle:

```goose
let ps = gfx::array<Particle>(n);              // lives on the GPU
gfx::write(ps, initial);                       // the one upload, by a call
while gfx::frame() {
    gpu for &p in ps { advance(p, sim); }      // a dispatch: only `sim` is sent
    draw(ps);                                  // the same buffer in a render pass
}
```

Indexing such an array outside a `gpu for` is an error, and reading it is a
call. Inside the loop the ownership rule is the usual one. Because nothing on
the CPU can see the array without a call, the loop need not be waited for. It
is queued with the other work for the GPU, as `gfx` queues passes today.

A variant lends a program's array for the length of a block, with the upload
at its start and the read back at its end:

```goose
gpu ps, grid {                                 // uploaded here
    for step in 100 {
        gpu for &p in ps { ... }               // reads grid
        gpu for &c in grid { ... }
    }
}                                              // read back here
```

Inside the block the arrays are the GPU's, and touching them from the CPU is
a compile error. That is the data region of OpenACC with the stale copy made
impossible, in the way a marked loop already makes its captures read-only.

For it:

* No transfer happens that the program did not write.
* Loops chain, stay on the GPU, and share their buffers with rendering.
* The loop syntax, the ownership rule and its messages are kept.

Against it:

* The language needs a kind of array that is not in the program's memory:
  a new array type, or a library type the compiler knows by name.
* The compiler still generates calls into `gfx`, with the thread and watchdog
  questions of [4.1](#41-gpu-for-over-the-programs-own-arrays).
* It is still only a map.
* There is no CPU form, unless such an array may also live in the program's
  memory where there is no device.

### 4.3 Kernel functions that the program dispatches

A kernel is a function, and `embed_shader` takes it where it takes GLSL
today. A sketch:

```goose
struct Sim { dt: f32, ground: f32 }

// One call per particle; `i` is the invocation's index.
fn advance(i: u32, ps: Particle[:], sim: Sim) {
    ps[i].v.y -= 9.8 * sim.dt;
    ps[i].p = ps[i].p + ps[i].v * sim.dt;
}

let advance_cs = embed_shader("comp", advance);
```

Everything after that is `gfx` as it is: `compute_pipeline(advance_cs)`,
`begin_compute`, `uniforms`, `dispatch`, a read back if the program wants
one. The signature is the interface, in the order SDL_GPU binds:

* the first parameter is the invocation's index, a `u32`, or a vector of two
  or three for a grid;
* each `const T[:]` is a read-only buffer, and each `T[:]` one of the
  read-write buffers that `begin_compute` takes, in order;
* each other parameter of a fixed size is a uniform block, in order.

The compiler checks the function as it checks the body of a `par for` over
its first parameter. So `ps[i]` is the invocation's own, and a write to
`ps[i + 1]` is refused. GLSL has no such check: two invocations that write
one element are a race that nothing reports.

Whether such a function carries a mark is a separate choice.

* **No mark.** `embed_shader` names the function, and what keeps it from
  being a shader is reported there. This is the least syntax. An edit deep in
  a helper then fails at a call far away.
* **`gpu fn` as a claim**, in the manner of `abortfree fn`: checked where it
  is declared, inferred for every function and printed by `--claims`
  ([llm_frontier.md](llm_frontier.md#12-rules-for-a-new-claim)). A library
  can then pin that its functions stay usable in shaders.
* **An entry point of its own kind**, as `thread_fn` is. The declaration then
  fixes the stage, and the function is nothing else.

For it:

* It is the smallest step. The compiler gains the emitter and nothing else,
  no runtime is involved, and the blob is the one `gfx` takes today.
* The program decides when data moves, what stays, what is waited for, and
  in what order with drawing.
* What a loop cannot say can be added as functions that only a shader may
  call: an atomic add, sampling a texture.
* The kernel is an ordinary function, so a test can call it in a loop on the
  CPU, under a debugger and with a debug build's checks.
* It is the form shading needs anyway ([section 5](#5-shading)).

Against it:

* A kernel takes more writing than a marked loop: a function apart from the
  algorithm, a pipeline, the binding calls, the count of groups.
* Binding is by position and unchecked. A buffer of another element type
  bound to `ps` is not an error, as it is not today, unless `gfx` gains
  buffers and pipelines that carry types.

### 4.4 GLSL kernels declared from Goose types

No Goose is compiled for the GPU. `embed_shader` learns to write the
declarations a shader needs from Goose types, and to check them. A sketch:

```goose
let scale = embed_shader("comp", declare<Params>("uniform", 0), """
    ...
    """);
```

This removes [section 1.1](#11-what-a-program-writes-twice)'s second copies:
the block, the vertex inputs and the element types come from the structs, and
a struct that std140 or std430 cannot hold is a compile error that names the
field. It is a few hundred lines, since cute_spirv already reports each
uniform block's members and their offsets. The kernel itself stays GLSL, no
function is shared between the two sides, and nothing checks its writes.

### 4.5 The four side by side

| | `gpu for`, program's arrays | `gpu for`, GPU arrays | kernel functions | GLSL from types |
|---|---|---|---|---|
| Data moves | at every loop, both ways | when the program says | when the program says | when the program says |
| Two loops over one array | two round trips | none | none | none |
| Can go unwaited | no | yes | yes | yes |
| Writes checked for races | yes | yes | yes | no |
| Atomics, shared memory, textures | no | no | as added functions | yes |
| Runs on the CPU too | yes | no | yes, as a function | no |
| Buffers shared with drawing | no | yes | yes | yes |
| Change to the language | a qualifier | a qualifier and a kind of array | `embed_shader` takes a function | none |
| Compiler work | emitter, loop lowering | emitter, loop lowering, the type | emitter | declarations |
| GPU runtime in generated code | yes | yes | no | no |

### 4.6 What other languages did

| System | The programmer writes | Data crosses |
|---|---|---|
| OpenMP `target` ([openmp-map]) | a directive on a loop | at each region, by default: an array no clause names is mapped to the device and back |
| OpenACC ([openacc-data]) | a directive on a loop | at each region, by default; `data` regions hoist it |
| Numba CUDA ([numba-memory]) | a kernel function | an array of the host is copied in, and always copied back; device arrays avoid it |
| SYCL ([adaptivecpp]) | a lambda over buffers or pointers | buffers by an analysis at run time; pointers by explicit copies |
| Kokkos ([kokkos-view]) | a lambda over views | never without a call: a view lives in a memory space |
| CUDA.jl ([cudajl-intro]) | array operations, or a kernel function | arrays made on the GPU stay there until converted back |
| Futhark ([futhark-capi]) | the whole program | at its entry points, by calls that copy in and out |
| Chapel ([chapel-gpu]) | a `forall` inside `on here.gpus[0]` | by place: an array declared in the block is the GPU's |
| ISPC for Xe ([ispc-xe]) | SPMD source, with entry points the host launches | explicit device arrays, or memory both sides see |
| Descend ([descend]) | functions typed by where they run | explicit copies; a reference's type says which memory it is in |

* **Every system that moves data per loop grew a way to hoist it by hand,**
  and warns about its own default. OpenACC's guide says that the copying can
  cost more than the computation, and its example copies two arrays back and
  forth in every iteration until a data region is added ([openacc-data]).
  Numba prints a warning, on by default, each time a kernel is launched on
  host arrays ([numba-env]).
* **The systems built for speed make an array's place a property of the
  array.** AdaptiveCpp's performance guide says of SYCL's buffers, which
  move themselves: "Never use buffers" ([adaptivecpp]). Descend puts the
  place in the type and makes the wrong side a compile error.
* **ISPC, whose model `simd for` follows, did not make its GPU target a
  loop.** The host launches kernels over device arrays. Its own Mandelbrot
  takes 10.9 ms on an integrated GPU and 9.3 ms on that machine's CPU, and
  its documentation says that math functions need not give the same bits on
  the two ([ispc-xe]).
* **Sizes.** Numba advises its GPU target above about 1 MB of data and for
  heavy work per element, and its thread target below that
  ([numba-vectorize]). Gregg and Hazelwood found that a kernel takes 2 to 50
  times its GPU time once its transfers are counted ([gregg]).

## 5. Shading

A vertex or fragment stage is a function from its inputs to its outputs. It
needs what [section 3](#3-goose-compiled-for-the-gpu-what-every-form-needs)
describes, and an interface of its own.

### 5.1 A stage as a function

`bench/gpu_cost/shade_on_cpu.goose` holds the world shaders of
`samples/30_mini_minecraft.goose` as Goose functions. They check and run
today, as ordinary functions with a stand-in for the texture. In outline:

```goose
// What the vertex stage hands the fragment stage.
struct Surface { clip: float4, world: float3, normal: float3, uv: float2, shade: f32, material: f32 }

fn world_vertex(v: Vertex, scene: Scene) -> Surface {
    Surface { clip: mul(scene.view_proj, float4 { v.pos.x, v.pos.y, v.pos.z, 1.0 }), world: v.pos,
              normal: v.normal, uv: v.uv, shade: v.shade, material: v.material }
}

fn world_fragment(s: Surface, scene: Scene, atlas: Texture2D) -> float4 {
    var base = xyz(sample(atlas, s.uv));
    let direct = max(dot(s.normal, xyz(scene.sun)), 0.0) * scene.sun.w;
    ...
}

let world = gfx::pipeline(embed_shader("vert", world_vertex),      // a sketch
                          embed_shader("frag", world_fragment), desc);
```

The signature would be the interface:

* **Vertex.** The first parameter is the vertex, and its fields are the
  inputs at locations 0, 1 and so on. That is how `gfx` reads a vertex
  buffer already: one packed element, laid out as the Goose struct. The
  result is a struct whose first field is the clip position, and whose other
  fields go on to the fragment stage.
* **Fragment.** The first parameter is that struct. The result is a `float4`,
  or a struct of them for several targets.
* **Both.** Every other parameter of a fixed size is a uniform block, in
  order. A texture parameter is a sampler, in order. A `const T[:]` is a
  read-only buffer.

Since one struct type is the vertex stage's result and the fragment stage's
parameter, the two cannot disagree, and the five-and-five declarations of
section 1.1 are gone, with `Scene`'s block and its hand-made layout.

A stage adds these to what a kernel needs:

* sampling a texture, and in the fragment stage sampling at a level the GPU
  derives from neighbouring fragments;
* derivatives, and `discard`, in the fragment stage only;
* interpolation without perspective or without any, for a field;
* the inputs a stage has from the pipeline: a vertex's index, a fragment's
  position.

Each is a function or a marker type that `gfx` declares and the emitter
knows, valid in one stage. Vertex and fragment functions write nothing, so
they need none of the ownership rule. They are `pure`
([llm_frontier.md](llm_frontier.md#4-pure-fn)).

For it:

* One definition of each struct, and no layout to keep in step by hand.
* Functions shared with the program: noise used for both a collision and a
  displacement, a tone curve, a distance field.
* Generics, `const for` and `match` where shaders use the preprocessor, and
  modules where GLSL has `#include`.
* One language for the editor, the formatter and the checker's messages.
* A shader can be tested without a GPU. The fragment function above, run over
  1920x1080 fragments under `par for` and `simd for`, takes 0.94 ms at best
  on the CPU of [section 2](#2-what-the-gpu-costs).

Against it:

* A subset with rules of its own is a dialect to learn, even in the same
  syntax.
* Shader code that exists is GLSL or HLSL: examples, and what a language
  model writes most easily. Today such code is pasted into a program. It
  would have to be translated.
* Goose is less convenient for this code than GLSL is
  ([5.2](#52-what-goose-lacks-as-a-shading-language)).
* A graphics debugger shows the generated shader, not the Goose.
* The emitter has to stay right on three backends, for a part of the
  language that only programs with shaders use.

### 5.2 What Goose lacks as a shading language

Writing that fragment function showed these. Its body has 39 lines where
GLSL's has 31, and none of GLSL's 7 lines of declarations.

* **Functions of vectors.** `floor`, `fract`, `abs`, `sin`, `min` and `max`
  of a `float3` had to be written, one line each. They belong in `vec`.
* **Swizzles.** `xyz(v)` exists. `v.zxy` and `c.rgb` do not, and a splat such
  as `vec3(0.5)` is a constructor with the value three times.
* **Literals.** `lerp(0.15, 0.72, sun.w)` and `smoothstep(34.0, 83.0, far)`
  are ambiguous between the `f32` and `f64` forms, although `sun.w` and `far`
  are `f32`. Four constants had to be named with their type. A literal
  beside an `f32` argument could prefer the `f32` form. This is not about the
  GPU, but shader code is where it bites.
* **Products.** `*` on two structs is by element, which is right for
  vectors. A matrix times a vector is `mul(m, v)`.
* **Comparisons of vectors,** as in `all(lessThan(a, b))`, are spelled out
  by component.
* **Constants.** `float3_1` is a `let` global, which a marked loop refuses to
  read beside an array it writes, since a `let` global's contents can be
  written. For running a shader on the CPU, `vec`'s constants would have to
  be `const`.

None of these needs a change to the language except the literals, and
swizzles if they are wanted as syntax.

### 5.3 Other forms

* **A shader declaration with syntax of its own:** inputs, uniforms and
  stage functions in one block, as HXSL has them in a class. It makes the
  interface explicit and lets several shaders be combined. It is a second
  kind of declaration to learn, where a function's signature is one the
  language has.
* **GLSL from types** ([4.4](#44-glsl-kernels-declared-from-goose-types))
  serves shading as it serves compute, and removes the hazard of section 1.1
  without an emitter.

### 5.4 What other languages did

| System | A shader is | Layout between the two sides |
|---|---|---|
| rust-gpu ([rust-gpu-book]) | a Rust function with an attribute; its parameters, each with attributes, are the interface | the struct is shared from a common crate, must be `repr(C)` without padding, and the book warns that this is not verified |
| Slang ([slang]) | a language of its own, extending HLSL | no host language; an interface reports offsets per target |
| HXSL ([hxsl]) | a Haxe class with tagged variables and `vertex()` and `fragment()` | generated and hidden ([hxsl-flatten]) |
| ComputeSharp ([computesharp]) | a C# struct with an `Execute` method, for compute and pixel shaders | the struct's fields become the shader's constants and resources |
| TypeGPU ([typegpu]) | a TypeScript function marked for the GPU | a schema, from which the padded layout of a buffer is derived |
| Vcc ([vcc]) | any C or C++ | the program's own |

* **The parameter list as the interface works.** rust-gpu, Metal's language
  and ComputeSharp all read it from a function or a struct. They mark the
  parameters with attributes. Goose has none, and types can do the marking.
* **Layout is safe only where one definition generates both sides.**
  rust-gpu shares the definition and leaves the layout to the programmer.
* **The subset has to be stated and reported in the language's terms.**
  rust-gpu has been at this for years, pins one nightly compiler, and its
  README still calls it not ready for production ([rust-gpu]). ComputeSharp
  admits far less of C#, reports what it refuses when the program is built,
  and is used in shipped products.
* **Admitting the whole language costs.** Vcc removes the limits on
  pointers, functions and recursion by emulating them, and its paper
  measures a benchmark that calls through function pointers at about 23
  times the time of its CUDA reference.
* **Slang chose to be its own language** and is a Khronos project since 2024
  ([slang]). It is the alternative to writing an emitter: keep a shading
  language, and pick a better one. It has no host language to share types
  with, and Goose would still write every struct twice.

## 6. Both uses

A compute kernel is the body of a marked loop with a name. A vertex or
fragment stage is a pure function. Both are the same printing problem, and
most of the work is shared.

| Piece | Used by | Size, estimated |
|---|---|---|
| Declarations from types: blocks, vertex inputs, buffers, with layout checks | every form, GLSL as it is included | a few hundred lines |
| The subset's checks and messages | every form that compiles Goose | a few hundred lines beside the marked-loop rules |
| The printer of an inlined body | every form that compiles Goose | 1,500 to 3,000 lines |
| Shader names for `math`, sampling and derivatives | compute needs `math`; shading all three | a table |
| The interface of a stage | compute: an index and buffers; shading: position, passed values, targets, `discard` | 500 to 1,000 lines |
| Tests against the C backend on generated functions | every form that compiles Goose | a generator like `test/spmd_fuzz.py` |
| Buffers and pipelines that carry types | optional, for either use | work in the `gfx` package |
| Loops: outlining the body, generated calls into `gfx`, GPU arrays | `gpu for` only | not estimated; the compiler and the package change together |

So the second use costs little once the first exists, in either order: an
interface, and a few names. What costs separately is the last row. `gpu for`
is the only form that puts a GPU runtime behind generated code, and the only
one that needs something new in the type system.

In the forms where `embed_shader` takes a function, the two uses also meet
in one place. The same word compiles a kernel and a stage, the blob is the
same, and `gfx` does not change.

## 7. Recommendation

1. **Declarations from types first** ([4.4](#44-glsl-kernels-declared-from-goose-types)).
   It is small, it helps every program that draws today, and its mapping
   from Goose types to shader declarations is the first piece of every later
   step.
2. **Then functions as compute shaders** ([4.3](#43-kernel-functions-that-the-program-dispatches)).
   Compute has the smallest interface and the best test: the same function
   run on the CPU. This step decides the questions of section 3: the policy
   for aborts, layout by words, and what the float rule says.
3. **Then functions as vertex and fragment shaders** ([5.1](#51-a-stage-as-a-function)),
   with the additions to `vec` that
   [5.2](#52-what-goose-lacks-as-a-shading-language) lists, and one sample
   ported as the measure of whether Goose reads well enough.
4. **Decide on a loop form only after that,** and then over arrays that live
   on the GPU ([4.2](#42-gpu-for-over-arrays-that-live-on-the-gpu)). By then
   the emitter exists, and the question is only whether kernels as functions
   are clumsy enough to deserve the syntax.

`gpu for` over the program's own arrays
([4.1](#41-gpu-for-over-the-programs-own-arrays)) is the form to leave out.
On the machine measured it loses to `par simd for` whenever the data has to
come back, except where an iteration does thousands of operations per byte.
It cannot keep the promise that a marked loop computes what the plain loop
does. And every system that started there added explicit placement
afterwards.

Two measurements would change this. One is a machine whose GPU shares the
CPU's memory, with a path in the package that does not copy: the transfer
terms of section 2 then fall away, and the floor of a quarter millisecond is
what remains. The other is a machine with few cores, where the pool is three
or four times slower and the break-even moves the same way.

## 8. Open questions

* **The float rule.** What the specification says of a function compiled for
  the GPU: that its float results are the device's, within what the graphics
  APIs promise. Whether `precise` should be asked of cute_spirv, to get at
  least `+`, `-` and `*` equal where a device rounds to nearest.
* **The mark.** None, a claim, or an entry point
  ([4.3](#43-kernel-functions-that-the-program-dispatches)).
* **Aborts.** Refusal fits the language and makes every lookup at a computed
  index need a proof. Whether recording is wanted as well, for debug builds.
* **Images.** Loops over bytes are the common marked loops, and on a GPU
  their arrays are textures. Whether a kernel's parameter can be a texture
  that it indexes as an array of two dimensions.
* **Reductions.** A float `reduce var` has a fixed order of 256 blocks and 16
  lanes. A GPU could keep that order with one invocation per lane of a
  block, 4,096 in all. Whether sums belong in kernels at all, or stay with
  the program.
* **Typed bindings.** How far `gfx` should go: a buffer that knows its
  element type, a pipeline that knows its vertex and its blocks.
* **Long dispatches.** Who cuts a long computation below the watchdog's two
  seconds, when the program dispatches by hand.
* **WebGPU.** cute_spirv prints WGSL, whose rules are stricter. It rejects
  sampling with derived levels outside uniform control flow, for one
  ([wgsl]).

## 9. Considered and not chosen

* **The whole language on the GPU,** with data stacks in buffers and thread
  programs as shaders. Growth, references and recursion have no form there,
  and emulating them costs what Vcc measured.
* **`gpu` as a third permission word** that changes no result. Floats rule
  it out ([3.5](#35-floats)).
* **Clamping an index that is out of range**, as WebGPU implementations may.
  It changes results silently.
* **Converting layouts at every upload.** Words need no conversion and no
  second copy ([3.3](#33-layout)).
* **Printing SPIR-V from the compiler.** It would bypass the one printer
  that serves three backends.
* **CUDA or OpenCL as the target.** One vendor, or an API that Apple
  deprecated in 2018, and a second runtime beside the one that draws.
* **Memory shared with the GPU as the way to hide transfers.** SDL_GPU does
  not offer it, and where systems rely on it they restrict what may be
  placed there, or pay for page faults.

## References

The measurements are `bench/gpu_cost/gpu_cost.goose`,
`bench/gpu_cost/word_buffers.goose` and `bench/gpu_cost/shade_on_cpu.goose`.
The links above lead to:

* [cf-glsl], [sdl-cmd], [fxc-deprecated], [tdr]: the shader compiler, SDL's
  GPU API, and Windows.
* [vulkan-layout], [vulkan-robust], [vulkan-fp], [d3d-fp], [dxil],
  [hlsl-scalar], [msl-spec], [wgsl], [gpuinfo]: what the graphics APIs
  promise for layout, bounds, floats and number types, and how common the
  optional types are.
* [openmp-map], [openacc-data], [numba-memory], [numba-env],
  [numba-vectorize], [adaptivecpp], [kokkos-view], [cudajl-intro],
  [futhark-capi], [futhark-bounds], [chapel-gpu], [ispc-xe], [descend],
  [gregg]: computation on GPUs from other languages.
* [cuda-restrictions], [opencl-restrictions], [sycl-2020], [cudajl],
  [mojo-gpu], [compute-sanitizer], [ispc-dev]: what kernels may not do
  elsewhere, and the size of two translators.
* [rust-gpu], [rust-gpu-book], [slang], [hxsl], [hxsl-flatten],
  [computesharp], [typegpu], [vcc]: host languages as shading languages.

[cf-glsl]: https://github.com/RandyGaul/cute_framework/blob/master/docs/topics/glsl_support.md "Cute Framework: GLSL support, the subset cute_spirv compiles"
[sdl-cmd]: https://wiki.libsdl.org/SDL3/SDL_AcquireGPUCommandBuffer "SDL3: SDL_AcquireGPUCommandBuffer"
[fxc-deprecated]: https://learn.microsoft.com/en-us/windows/win32/direct3dhlsl/d3dcompile-constants "Microsoft: D3DCOMPILE constants, with the note on Shader Model 5.1"
[tdr]: https://learn.microsoft.com/en-us/windows-hardware/drivers/display/timeout-detection-and-recovery "Microsoft: timeout detection and recovery"
[vulkan-layout]: https://docs.vulkan.org/guide/latest/shader_memory_layout.html "Vulkan guide: shader memory layout"
[vulkan-robust]: https://docs.vulkan.org/spec/latest/chapters/shaders.html "Vulkan specification: shader memory access bounds"
[vulkan-fp]: https://docs.vulkan.org/spec/latest/appendices/spirvenv.html "Vulkan specification: precision and operation of SPIR-V instructions"
[d3d-fp]: https://microsoft.github.io/DirectX-Specs/d3d/archive/D3D11_3_FunctionalSpec.htm "Direct3D 11.3 functional specification: floating point rules"
[dxil]: https://github.com/microsoft/DirectXShaderCompiler/blob/main/docs/DXIL.rst "DirectX Intermediate Language"
[hlsl-scalar]: https://learn.microsoft.com/en-us/windows/win32/direct3dhlsl/dx-graphics-hlsl-scalar "Microsoft: HLSL scalar types"
[msl-spec]: https://developer.apple.com/metal/Metal-Shading-Language-Specification.pdf "Metal Shading Language specification"
[wgsl]: https://www.w3.org/TR/WGSL/ "WebGPU Shading Language specification"
[gpuinfo]: https://vulkan.gpuinfo.org/listfeaturescore10.php "Vulkan hardware database: core 1.0 features by platform"
[openmp-map]: https://www.openmp.org/spec-html/5.2/openmpsu60.html "OpenMP 5.2: implicit data-mapping attribute rules"
[openacc-data]: https://openacc-best-practices-guide.readthedocs.io/en/latest/05-Data-Locality.html "OpenACC best practices guide: optimize data locality"
[numba-memory]: https://nvidia.github.io/numba-cuda/user/memory.html "Numba CUDA: memory management"
[numba-env]: https://nvidia.github.io/numba-cuda/reference/envvars.html "Numba CUDA: environment variables"
[numba-vectorize]: https://numba.readthedocs.io/en/stable/user/vectorize.html "Numba: creating universal functions, and which target for which size"
[adaptivecpp]: https://adaptivecpp.github.io/AdaptiveCpp/performance/ "AdaptiveCpp: performance guide"
[kokkos-view]: https://kokkos.org/kokkos-core-wiki/ProgrammingGuide/View.html "Kokkos programming guide: View"
[cudajl-intro]: https://cuda.juliagpu.org/stable/tutorials/introduction/ "CUDA.jl: introduction"
[futhark-capi]: https://futhark.readthedocs.io/en/latest/c-api.html "Futhark: C API reference"
[futhark-bounds]: https://futhark-lang.org/blog/2020-07-13-bounds-checking.html "Futhark: bounds checking on GPUs"
[chapel-gpu]: https://chapel-lang.org/docs/technotes/gpu.html "Chapel: GPU programming technote"
[ispc-xe]: https://ispc.github.io/ispc_for_xe.html "Intel ISPC for Xe"
[descend]: https://arxiv.org/abs/2305.03448 "Köpcke et al.: Descend, a safe GPU systems programming language (PLDI 2024)"
[gregg]: https://web.stanford.edu/~cgregg/chris-gregg/pubs/WhereIsTheData.pdf "Gregg and Hazelwood: Where is the data? (ISPASS 2011)"
[cuda-restrictions]: https://docs.nvidia.com/cuda/cuda-programming-guide/05-appendices/cpp-language-support.html "CUDA C++ programming guide: C++ language support in device code"
[opencl-restrictions]: https://registry.khronos.org/OpenCL/sdk/3.0/docs/man/html/restrictions.html "OpenCL C 3.0: restrictions"
[sycl-2020]: https://www.khronos.org/blog/sycl-2020-what-do-you-need-to-know "Khronos: SYCL 2020"
[cudajl]: https://cuda.juliagpu.org/stable/usage/overview/ "CUDA.jl: overview and kernel restrictions"
[mojo-gpu]: https://max.modular.com/stable/gpu/fundamentals "Mojo GPU programming fundamentals"
[compute-sanitizer]: https://docs.nvidia.com/compute-sanitizer/ComputeSanitizer/index.html "NVIDIA Compute Sanitizer"
[ispc-dev]: https://github.com/ispc/ispc/wiki/ISPC-Development-Guide "ISPC development guide: LLVM dependency"
[rust-gpu]: https://github.com/Rust-GPU/rust-gpu "rust-gpu: Rust as a shader language"
[rust-gpu-book]: https://rust-gpu.github.io/rust-gpu/book/print.html "Rust GPU dev guide"
[slang]: https://www.khronos.org/news/press/khronos-group-launches-slang-initiative-hosting-open-source-compiler-contributed-by-nvidia "Khronos: the Slang initiative"
[hxsl]: https://heaps.io/documentation/hxsl.html "Heaps: HXSL"
[hxsl-flatten]: https://github.com/HeapsIO/heaps/blob/master/hxsl/Flatten.hx "Heaps: hxsl/Flatten.hx"
[computesharp]: https://github.com/Sergio0694/ComputeSharp "ComputeSharp"
[typegpu]: https://docs.swmansion.com/TypeGPU/apis/data-schemas/ "TypeGPU: data schemas"
[vcc]: https://graphics.cg.uni-saarland.de/publications/devillers-2025-hpg-vcc.html "Devillers et al.: No more shading languages, compiling C++ to Vulkan SPIR-V (HPG 2025)"
