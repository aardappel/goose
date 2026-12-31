# Goose code on the GPU

<details>
<summary>Table of contents</summary>

- [1. What Goose has today](#1-what-goose-has-today)
  - [1.1 What a program writes twice](#11-what-a-program-writes-twice)
- [2. What the GPU costs](#2-what-the-gpu-costs)
  - [2.1 Fixed costs](#21-fixed-costs)
  - [2.2 Two kernels beside the CPU's loops](#22-two-kernels-beside-the-cpus-loops)
  - [2.3 What the numbers say](#23-what-the-numbers-say)
- [3. The direction](#3-the-direction)
- [4. Declarations from Goose types](#4-declarations-from-goose-types)
  - [4.1 What a program writes](#41-what-a-program-writes)
  - [4.2 What the compiler writes and checks](#42-what-the-compiler-writes-and-checks)
  - [4.3 What stays as it is](#43-what-stays-as-it-is)
- [5. What shader code needs from the library and the language](#5-what-shader-code-needs-from-the-library-and-the-language)
  - [5.1 In `vec` and `math`](#51-in-vec-and-math)
  - [5.2 A literal beside an `f32`](#52-a-literal-beside-an-f32)
  - [5.3 Left as it is](#53-left-as-it-is)
- [6. `gpu fn`: a Goose function as a shader](#6-gpu-fn-a-goose-function-as-a-shader)
  - [6.1 What the code may hold](#61-what-the-code-may-hold)
  - [6.2 Numbers](#62-numbers)
  - [6.3 Layout and lengths](#63-layout-and-lengths)
  - [6.4 Aborts](#64-aborts)
  - [6.5 Floats](#65-floats)
  - [6.6 The emitter](#66-the-emitter)
  - [6.7 `gpu` beside `simd` and the other words](#67-gpu-beside-simd-and-the-other-words)
- [7. Computation: kernel functions](#7-computation-kernel-functions)
  - [7.1 A kernel as a function](#71-a-kernel-as-a-function)
  - [7.2 For and against](#72-for-and-against)
  - [7.3 What other languages did](#73-what-other-languages-did)
- [8. Shading: stage functions](#8-shading-stage-functions)
  - [8.1 A stage as a function](#81-a-stage-as-a-function)
  - [8.2 What other languages did](#82-what-other-languages-did)
- [9. The pieces](#9-the-pieces)
- [10. Implementation plan](#10-implementation-plan)
  - [10.1 Step 1: declarations from types](#101-step-1-declarations-from-types)
  - [10.2 Step 2: `vec`, `math` and literals](#102-step-2-vec-math-and-literals)
  - [10.3 Step 3: kernel functions](#103-step-3-kernel-functions)
  - [10.4 Step 4: stage functions](#104-step-4-stage-functions)
  - [10.5 Later, each when a program asks for it](#105-later-each-when-a-program-asks-for-it)
- [11. Open questions](#11-open-questions)
- [12. Considered and not chosen](#12-considered-and-not-chosen)
- [References](#references)

</details>

Goose programs reach the GPU today through the `gfx` package, with shaders
written in GLSL inside the program. This note is about bringing Goose's
types, and then Goose itself, to those shaders, for two uses. One is
computation: a function of the program runs as a compute shader. The other is
shading: Goose in the vertex and fragment stages. The note measures what a
trip to the GPU costs beside `par simd for`, gives the direction chosen and
its reasons, and ends with a plan for the work. Nothing here is built. The
timings are of hand-written GLSL run through `gfx` as it is, and the sizes
given for compiler work are estimates.

In short:

* **GLSL stays.** Compiling Goose for the GPU puts a printer and a dialect in
  front of the shader compiler, and both are places for bugs. So a Goose
  function is a second way to write a shader, beside GLSL, and never the only
  one.
* **First, the declarations.** `embed_shader` writes a GLSL shader's blocks,
  inputs and buffer elements from Goose types, so that nothing is declared
  twice. `vec` and `math` gain what shader code needs, which code for the CPU
  gains from as well.
* **Then, functions.** `embed_shader` takes a Goose function where it takes
  GLSL. Such a function is declared `gpu fn`: it computes in 32 bits and with
  the device's floats, by rules that the word stands for. A compute kernel is
  the body of a marked loop with a name, and a vertex or fragment stage is a
  pure function. `gfx` runs both as it runs GLSL.
* **No `gpu for`.** Starting a kernel is cheap, and moving its data is not.
  On the machine measured, `par simd for` wins whenever the data has to come
  back, unless an iteration does thousands of operations per byte it moves.
  A loop that hides the transfer hides the cost that decides whether it
  helps.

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
  compiler checks. A release build runs the SPIR-V through `spirv-opt` where
  one is installed.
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
  two parts in a million. [Section 6.5](#65-floats) has the reasons.

The guide's example makes the same point at the size a program would first
try. Its Mandelbrot of 1021x768 takes 91 ms as a plain loop and 0.9 ms as a
`par for` over `simd for` rows
([parallel_loops.md](../parallel_loops.md#which-of-them-a-loop-gets)).
Reading its 3 MB of results back from a GPU costs about that much alone.

## 3. The direction

Two things were open: in what form Goose code reaches the GPU, and how much
of the GLSL in today's programs it replaces. What is chosen:

1. **The program decides when data crosses.** Buffers are made, uploaded,
   bound and read back by calls, as `gfx` has them. Section 2 says that the
   transfer is the cost, so it stays in the program's text. There is no
   `gpu for` ([section 12](#12-considered-and-not-chosen)).
2. **A shader is written in GLSL or as a Goose function, shader by shader.**
   Both go through `embed_shader`, give the same blob, and are bound and run
   by the same calls. A program can hold both kinds, and change a shader from
   one to the other without touching the code around it.
3. **GLSL is never the lesser form.** The path from GLSL to the three
   backends exists, and every sample runs on it. A Goose function as a shader
   adds a printer in the compiler and a dialect with rules of its own in
   front of that path, and each is a place for bugs that only programs with
   such shaders meet. So `gfx` and its `ui` module keep their own shaders in
   GLSL, no call of `gfx` asks for a shader that was made from a function,
   and whatever a shader can do stays reachable from GLSL.
4. **Types before code.** The first step gives every program that draws
   today one definition of each struct, and needs no dialect
   ([section 4](#4-declarations-from-goose-types)). The second is work on
   `vec`, `math` and one rule for literals
   ([section 5](#5-what-shader-code-needs-from-the-library-and-the-language)).
   Functions as shaders come after both, compute first
   ([section 10](#10-implementation-plan)).
5. **Code for the GPU is marked.** A function compiled as a shader is a
   `gpu fn` ([section 6](#6-gpu-fn-a-goose-function-as-a-shader)). It has to
   compute with what a GPU is fast at, 32-bit numbers and the device's own
   floats, so it goes by rules that the rest of the program does not have.
   The word says so where the function is declared.

The two ways to write a shader then differ like this:

| | GLSL with declarations from types | A `gpu fn` |
|---|---|---|
| Data moves | when the program says | when the program says |
| Structs are declared | once, in Goose | once, in Goose |
| Two invocations that write one element | a race that nothing reports | cannot be written: a kernel names only its own element |
| An index out of range | what the backend does with it ([6.4](#64-aborts)) | proven in range, or the function does not compile |
| Numbers | GLSL's, 32 bits wide | 32 bits wide as well: a 64-bit integer is proven to fit or is an error, and doubles are refused |
| Floats | the device's | the device's: the same function called on the CPU differs slightly |
| Atomics, memory shared by a group, barriers | yes | no, until they exist as functions only a shader may call |
| Runs on the CPU, under a debugger | no | yes: it is still a function |
| Shares code with the program | no | functions, constants, generics |
| Shader code that exists | pasted in | rewritten by hand |
| Can be wrong in | cute_spirv | cute_spirv, and the printer |

## 4. Declarations from Goose types

No Goose is compiled for the GPU here. `embed_shader` learns to write the
declarations a GLSL shader needs from Goose types, and to check that the two
layouts agree. This removes the second copies of
[section 1.1](#11-what-a-program-writes-twice). It is also the first piece of
everything after it: the map from Goose types to shader types, the layout
check and the numbering of resources are what a function's signature needs
too.

### 4.1 What a program writes

A declaration is a part of a shader's source, beside its strings. The map of
section 2 as a sketch:

```goose
struct Params { count: u32, width: u32, steps: u32, k: f32 }

let map_cs = embed_shader("comp",
    shader_buffer<f32>("v"),        // a read-write buffer: float v[]
    shader_uniforms<Params>(),      // a uniform block with Params's fields
    """
    layout(local_size_x = 64) in;
    void main() {
        uint i = gl_GlobalInvocationID.y * width + gl_GlobalInvocationID.x;
        if (i >= count) return;
        float x = v[i];
        for (uint s = 0u; s < steps; s++) x = k * x * (1.0 - x);
        v[i] = x;
    }
    """);
```

And the two stages of section 1.1, with a struct for what the vertex stage
hands on:

```goose
struct Passed { world: float3, normal: float3, uv: float2, shade: f32, material: f32 }

let scene = shader_uniforms<Scene>();       // a part that both stages name
let passed = shader_link<Passed>("v_");
let vertex = shader_vertex<Vertex>("a_");

let world_vs = embed_shader("vert", vertex, passed, scene, """
    void main() {
        gl_Position = view_proj * vec4(a_pos, 1.0);
        v_world = a_pos;
        v_normal = a_normal;
        ...
    }
    """);
let world_fs = embed_shader("frag", passed, scene, """
    layout(set = 2, binding = 0) uniform sampler2D atlas;
    layout(location = 0) out vec4 color;
    void main() { ... }
    """);
```

The spellings are a sketch. The program around the shaders does not change:
`Scene` is still pushed with `gfx::uniforms`, and vertices still go up with
`bytes_of`.

### 4.2 What the compiler writes and checks

| Part | The compiler writes | And checks |
|---|---|---|
| `shader_uniforms<T>()` | a uniform block named `T`, with `T`'s fields as its members | that `T` as Goose packs it is the block as std140 lays it out |
| `shader_buffer<T>(name)`, `shader_buffer<const T>(name)` | a storage buffer block that holds `T name[]`, read-write or read-only, and `T` as a GLSL struct where it is one | that `T` as Goose packs it is the element as std430 lays it out |
| `shader_vertex<T>(prefix)` | an `in` for each field of `T`, at locations 0, 1 and so on | that a vertex buffer can supply each field |
| `shader_link<T>(prefix)` | an `out` for each field in a vertex shader and an `in` for each in a fragment shader, `flat` where the field is an integer | the types of the fields |

* **Types.** `f32`, `i32` and `u32` are `float`, `int` and `uint`. `vec`'s
  vectors of them are `vec2` to `vec4`, `ivec2` to `ivec4` and `uvec2` to
  `uvec4`. A struct of four `float4` named `mat4`, as `gfx` has it, is a
  `mat4`. A fixed array of one of these is an array. Anything else in a
  struct that a part names is an error at the part: an `f64`, an integer of
  another width, a `bool`, a reference, a slice. A vertex field in a format
  of its own, such as a color in four bytes, keeps its location and is
  declared by hand.
* **Numbering.** A block takes the next binding among the stage's uniform
  blocks, in the order the parts are written. A buffer takes the next binding
  after the samplers and storage textures that the shader declares by hand,
  which the compiler counts. So the `slot` that a `bind_*` call names is the
  part's position among the parts of its kind, and nobody writes a set or a
  binding for a part.
* **Names.** A block's members have the fields' names, as shaders write them
  today: `view_proj`, `eye`. Inputs and passed values take a prefix, since a
  vertex shader holds `Vertex.normal` and `Passed.normal` at once. A struct
  inside a block's struct is flattened, each member named by both fields,
  because cute_spirv's blocks hold no structs.
* **Layout is checked, not converted.** The program still pads a struct by
  hand, and can no longer get it wrong: a field that std140 or std430 puts
  elsewhere than Goose does is a compile error that names the field and the
  `pad` that fixes it. For a uniform block the check compares Goose's offsets
  with those cute_spirv reports for the block it compiled, so it does not
  rest on a second implementation of std140. For a buffer's element
  cute_spirv reports nothing, and the compiler computes std430 itself.

Two stages that name one `shader_link` part cannot disagree. A pipeline made
from stages that name different ones is still not an error, as it is not
today ([10.5](#105-later-each-when-a-program-asks-for-it)).

### 4.3 What stays as it is

* The code is GLSL. No function is shared between the two sides, and nothing
  checks what a compute shader writes.
* Samplers, storage textures and a fragment shader's outputs are declared by
  hand. No Goose type says what they are.
* Binding is by position, and `gfx` does not check it. A buffer of another
  element type bound where `v` is expected is not an error.
* cute_spirv limits what a declaration can hold. A buffer's element can be a
  struct of scalars and vectors only, so a struct with a struct in it cannot
  be one. Neither can `struct Particle { p: float3, v: float3, m: f32 }`,
  since std430 aligns a `vec3` to 16 bytes. A Goose function does not meet
  these limits, because it reads a buffer as words
  ([6.3](#63-layout-and-lengths)).

It is a few hundred lines in the compiler, and changes neither the blob nor
the package.

## 5. What shader code needs from the library and the language

`bench/gpu_cost/shade_on_cpu.goose` holds the world shaders of
`samples/30_mini_minecraft.goose` as Goose functions
([section 8.1](#81-a-stage-as-a-function)). Writing them showed what Goose
lacks for such code. The fragment function has 39 lines where GLSL's has 31,
none of GLSL's 7 lines of declarations, and eight helpers for what GLSL has
built in. Most of what is missing is library work, and code for the CPU wants
it as much: a ray tracer, a physics step and a noise function use the same
functions of vectors.

### 5.1 In `vec` and `math`

* **Functions by component.** `floor`, `ceil`, `round`, `trunc`, `fract`,
  `sqrt`, `exp`, `log`, `pow`, `sin`, `cos` and the like of a vector, one
  line each, generic over `vec2<T>` to `vec4<T>` as `length` is.
* **`min`, `max`, `clamp`, `abs` and `sign` of vectors.** `std` declares
  these for any `T`. A form for `vec3<T>` ties with that one: both are
  generic matches, and no rule prefers the more specific of two
  ([spec §7.1](../goose_spec.md#71-declarations-and-generics)), so the call
  is ambiguous.
  A form for `float3` itself is an exact match, and is chosen. So these five
  are written once for each vector type.
* **What shading languages have built in:** `step`, `reflect`, `refract`,
  HLSL's `saturate`, and `smoothstep` and `lerp` with a vector for `t`.
* **Swizzles as functions.** `xy` and `xyz` exist. The others that shader
  code uses, such as `xz`, `yz`, `zxy` and `yzx`, are one line each. So is a
  `float4` from a `float3` and a scalar, GLSL's `vec4(v, 1.0)`.
* **Comparisons.** `a < b` on two vectors is an error, and `==` compares
  whole values. GLSL's `all(lessThan(a, b))` is spelled out by component
  today. `min_component` and `max_component` cover most uses:
  `max_component(off) < 0.1`.
* **Constants.** `float3_1` and the other seventeen are `let` globals. A
  marked loop refuses to read one beside an array that it writes, since the
  contents of a `let` global can be written through a reference, and its
  message proposes `const`. Declared `const`, they are accepted.
  `float3_1 * x` is then a splat, GLSL's `vec3(x)`.

The tie, the exact match and the `const` global were each tried with the
compiler as it is.

### 5.2 A literal beside an `f32`

`lerp(0.15, 0.72, sun.w)` and `smoothstep(34.0, 83.0, far)` do not compile
when `sun.w` and `far` are `f32`: the call is ambiguous between the `f32`
form and the `f64` form. So are `pow(x, 2.2)`, `atan2(x, 1.0)` and
`mul_add(x, 2.0, 1.0)`, and every other call of a function that is declared
once per float width and takes two or more arguments. (`clamp(x, 0.0, 1.0)`
and `max(x, 0.25)` resolve, since their one generic form takes its type from
`x`.) The fragment function names four constants with their type to get
around it.

The cause is one rank. The `f32` form adapts the literals, the `f64` form
widens the `f32` argument, and spec §7.1 counts both as a coercion. The rule
proposed: a literal that takes its parameter's type ranks ahead of a typed
value that is widened. The call then goes to the form that its typed
arguments fit exactly. The rule orders only candidates that tie today, so a
call that resolves keeps its choice.

Two points are for the step to settle. An integer literal has the same
trouble by another rule: `pow(x, 2)` is ambiguous because an integer converts
to either float type equally well. And the `f32` context of
[spec §7.7](../goose_spec.md#77-generics-and-monomorphization) resolves a
call a second time, so a comparison of the generated C over the test programs
has to show that only errors changed.

### 5.3 Left as it is

* **Swizzle syntax.** `v.zxy` and `c.rgb` would be a change to the language.
  Functions cover the common ones.
* **Products.** `*` on two vectors is by element, which is right for them. A
  matrix times a vector is `gfx`'s `mul(m, v)`, and stays a function.

## 6. `gpu fn`: a Goose function as a shader

This section and the two after it are about the second way to write a
shader. Whatever the stage, it comes down to one thing: a Goose function,
with everything it calls inlined into it, printed as GLSL. Such a function is
declared `gpu fn`:

```goose
gpu fn advance(p: Particle&, sim: Sim) { ... }
```

A GPU is fast at 32-bit numbers, and its floats are not the CPU's. Bridging
that is the cost of this path, and it is paid in rules: a `gpu fn` goes by
rules that the rest of the program does not have, and the word marks where
they apply. They are checked where the function is declared, in every build,
whether or not a shader is made from it.

1. **What it holds** is what the body of a marked loop may hold: no growth,
   no recursion, and no effect outside what it is handed
   ([6.1](#61-what-the-code-may-hold)).
2. **It computes in 32 bits.** There are no doubles. A 64-bit integer, which
   every length, index and untyped literal is, is proven to fit 32 bits, or
   it is an error that names the value ([6.2](#62-numbers)).
3. **Nothing in it can abort.** Every check is proven away, as in an
   `abortfree fn` ([6.4](#64-aborts)).
4. **Its floats are the device's.** Run as a shader it rounds as the GPU
   does. So the same function called on the CPU gives slightly different
   results, and so do two GPUs. The specification says this, and it is
   accepted ([6.5](#65-floats)). Integers are equal everywhere.

**What a proof may rely on.** A `checkfree fn` may rely on what its callers
establish. A `gpu fn` may not. The caller of a shader is a dispatch, which
establishes only what the interface says: that the invocation's index is
below the length of the buffers it owns. So the proofs of rules 2 and 3 rest
on the function's own text and its parameters' types. A kernel that reads
`pos[i]` in a buffer it does not own says what happens where `pos` is
shorter ([7.1](#71-a-kernel-as-a-function)).

`embed_shader` takes a function only if it is a `gpu fn`. Called from
ordinary code, a `gpu fn` runs on the CPU as any function does. What it calls
is held to the same rules without being declared `gpu`, judged where it runs
inside one, as `checkfree` judges what it calls
([spec §7.14](../goose_spec.md#714-checkfree-fn-no-bounds-check-left)). So
`vec` and `math` carry no marks, and a generic function is judged in the
specialization that is called: `dot` of two `float3` passes, and `dot` of two
`double3` is refused.

### 6.1 What the code may hold

| A shader has no | What Goose has for it |
|---|---|
| heap, and no stack that grows | the rule of a marked loop's body: no local or temporary of variable size, so nothing needs a data stack |
| recursion | recursive functions are declared `recursive` ([spec §7.8](../goose_spec.md#78-recursion)), and a `simd for` body already refuses to call one |
| call through a pointer | function values are static ([spec §7.6](../goose_spec.md#76-static-function-values)), and a `simd for` body is inlined whole |
| pointer in memory | an element that holds a reference, a slice or a relative reference cannot be a buffer's. A reference to a local or to the body's own element is another name for it, as the lane emitter resolves it (`src/codegen_spmd.h`) |
| effect outside its buffers | the rule of a marked loop: no `print`, queue, thread or `exit` |
| C library | `math`'s `sin`, `exp` and the rest are `extern pure fn`s into the C library, and each needs the name it has in a shader |
| way to abort | [section 6.4](#64-aborts) |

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

### 6.2 Numbers

A `gpu fn` computes with the numbers a GPU is fast at, which are 32 bits
wide.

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

### 6.3 Layout and lengths

A buffer's bytes have to mean the same to the program and to the shader.
There are three ways to get that.

1. **Admit only types whose packed layout is also std430's.** These are the
   scalars of 32 bits, `float2`, `float4`, and structs padded by hand, as
   programs pad for std140 today. The compiler checks, and its message names
   the field. This is the least work, and it refuses a `float3` field. It is
   what the declarations of section 4 do, since there the code that reads the
   buffer is GLSL written by hand.
2. **Convert at the upload and at the read back.** The package repacks each
   element. This costs a pass over the data and a second copy of it, and
   makes an update of part of a buffer a conversion as well.
3. **Treat a buffer as words.** The shader declares an array of `uint` and
   reads a field at Goose's own offset, with a bit cast for a float. Any
   struct whose numbers lie at multiples of four bytes then works as it is,
   uploaded with `bytes_of` and read back in place.

A function that Goose compiles takes the third, since the compiler writes
every access. `bench/gpu_cost/word_buffers.goose` tries it. A step over one
million particles of 28 bytes,
`struct Particle { p: float3, v: float3, m: f32 }`, which no std430 struct
matches, leaves the same bytes on the GPU as a `par simd for` leaves in the
program, on both backends. Words have a price where loads dominate. Bodies
written with four word loads per body in place of one `vec4` load ran 3 to 8%
slower at 16,384 bodies. At 65,536 the runs varied with other work on the
GPU; in the quietest, words were 24% slower on Direct3D 12 and 35% on Vulkan.
An emitter can use the wider load where an element's size and fields allow
it.

A field narrower than four bytes is read by a shift and a mask. It cannot be
written by itself: two invocations that store different bytes of one word
race. So an array of `u8` that the invocations write cannot be a buffer. Of
the five marked loop nests in `samples/` and `bench/goose`, four write one,
since they work on images of bytes. (The kernels of `bench/spmd` came from
ISPC and compute in `f32`.) On a GPU an image is a texture, and the dialect
has `r8` and `rgba8` storage images.

**Uniform blocks.** `gfx::uniforms` pushes a struct's bytes as they are. So
at first a function's uniform struct passes the check of section 4, as a GLSL
shader's does. Later the compiler can declare a block as words too, and read
each field at Goose's offset: HXSL packs a shader's parameters into arrays of
`vec4` and rewrites each read of a field as an index and a swizzle
([hxsl-flatten]).

**Lengths.** A slice has a length, and a kernel reads it: in `for q in pos`,
in the proof of an index, and to tell that an invocation in a dispatch's last
group is past the end. GLSL has `pos.length()`. cute_spirv compiles it for
SPIR-V and HLSL and prints `0` for it in MSL, since Metal has no way to ask a
buffer's length. So the lengths come from the package, which knows the size
of each buffer it binds: the compiler declares a small uniform block of
lengths, and the package fills it at a dispatch or a draw. This is the one
change that the function form needs in the blob and in the package.

Two other proposals touch layout. Column arrays ([soa.md](soa.md)) would make
each field a buffer of scalars, which has no layout to disagree about. And
structs that declare an alignment (open item 10 of the spec's
[Appendix B](../goose_spec.md#appendix-b-todo--open-items)) would let a
program write a type in the GPU's layout, for the types written with that in
mind.

### 6.4 Aborts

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
  loop's, after other invocations have written.
* **Clamp or skip silently.** This changes what a program computes without
  telling anyone, and Goose does not do that anywhere else.

The plan takes the first. A dispatch runs whole groups, so its last group
reaches past the array: an invocation past the length of its own buffers does
nothing, and that is no error.

The checks of a debug build, on overflow and on casts, are left out of a
shader. The same function called on the CPU has them.

### 6.5 Floats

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

* A `gpu fn` run as a shader gives the device's floats, not the CPU's. The
  same function called on the CPU differs slightly, and so do two GPUs. That
  is accepted, the specification says it, and it is one reason such a
  function is marked. `par` and `simd` are permissions because they change no
  result ([child_threads.md](child_threads.md#11-constraints-on-later-work)),
  and `gpu` is not one.
* Integer code is exact everywhere. A test of the emitter can demand equal
  bits for integers and has to allow a tolerance for floats.

### 6.6 The emitter

**What it prints.** GLSL text for cute_spirv is the choice that reuses what
exists: one printer in the compiler, and the path from GLSL to SPIR-V, HLSL
and MSL stays as it is. cute_spirv also prints WGSL, which a WebGPU target
would need ([wasm.md](wasm.md)). The price is its dialect: 32-bit numbers
only, and no `precise`. Its author takes requests, and the copy in
`third_party` is kept unmodified so that changes go upstream first. Printing
SPIR-V directly would leave Direct3D 12 and Metal without a shader, or need
SPIRV-Cross beside it.

The text is meant to be read: a statement for each statement of the function,
and the declarations as section 4 writes them. A flag prints it, and a
program can keep that text as a GLSL shader, which is the way out if the
printer ever stands in a program's way. The printer need not optimize: a
release build's SPIR-V goes through `spirv-opt` where one is installed, and
the HLSL and the MSL go through their systems' compilers.

**What it reuses.** The lane emitter already treats a body the way a shader
needs it. A struct value is its leaves, a reference is another name for a
place, and a field of an element is loaded at the element's stride. Masks are
not needed: an invocation has its own control flow, so the body is printed as
the scalar loop is. A kernel reaches the printer as the body of a `simd for`
that the compiler writes around it ([7.1](#71-a-kernel-as-a-function)), so it
has been through that loop's passes: inlined whole, its bounds checks removed
or reported, its 64-bit integers bounded.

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

### 6.7 `gpu` beside `simd` and the other words

`gpu` is a word before `fn`, where `checkfree` and `abortfree` are, and like
them a keyword only there. It combines with the words that say how a function
is compiled for the CPU, and takes nothing from them.

* **`gpu simd fn`** is a `gpu fn` with the versions of a `simd fn`
  ([spec §7.12](../goose_spec.md#712-simd-fn-versions-per-instruction-set)):
  called on the CPU, it runs the widest version the machine has. To the
  shader `simd` means nothing.
* **A kernel in a `simd for`.** A kernel gets lanes on the CPU from the loop
  around it: `par simd for &p in ps { advance(p, sim); }` inlines the call
  and compiles it to lanes.
* **A `gpu simd fn` in a `simd for`** gives up its versions there. It is
  inlined into the loop and compiled to lanes like any other call in the
  body. Nothing is lost by that: the function that holds a `simd for` has
  versions of its own, which the loop gives it
  ([spec §11.3](../goose_spec.md#113-parallel-loops-simd-for-par-for-par-simd-for)).
  So one kernel serves all three: a shader, lanes where a `simd for` calls
  it, and versions where anything else does. This changes a rule. Today a
  call of a `simd fn` in the body of a `simd for` is an error, because the
  body is inlined whole and such a call picks a version at run time.
* **`gpu inline fn`** is allowed. `checkfree` and `abortfree` are implied by
  `gpu`.
* **`recursive`, `coro` and `thread_fn`** are errors with `gpu`, since none
  has a form in a shader. So is `extern` at first.

## 7. Computation: kernel functions

### 7.1 A kernel as a function

A kernel is a `gpu fn` that is called once for each element, and
`embed_shader` takes it where it takes GLSL. A sketch:

```goose
struct Sim { dt: f32, ground: f32, wind: float2 }

// One call per particle. `p` is the invocation's own.
gpu fn advance(p: Particle&, sim: Sim) {
    p.v.y -= 9.8 * sim.dt;
    p.p = p.p + p.v * sim.dt;
}

// One call per body. `a` is the invocation's own, and `pos` is every body.
gpu simd fn accelerate(i: i64, pos: const float4[:], a: float4&) {
    if i >= pos.len { return; }         // nothing says that pos is as long
    var sum = float3 { 0.0, 0.0, 0.0 };
    for q in pos { sum = sum + pull(pos[i], q); }
    a = float4 { sum.x, sum.y, sum.z, 0.0 };
}

let advance_cs = embed_shader("comp", advance);
let accelerate_cs = embed_shader("comp", accelerate);
```

Everything after that is `gfx` as it is: `compute_pipeline(advance_cs)`,
`begin_compute`, `uniforms`, `dispatch`, a read back if the program wants
one. The signature is the interface, in the order `gfx` binds:

* each reference parameter is the invocation's own element of a read-write
  buffer, in the order `begin_compute` takes the buffers;
* each `const T[:]` is a read-only buffer, whole;
* an integer parameter, if there is one, is the invocation's index;
* each other parameter is a flat struct, and a uniform block.

**The check is the one Goose has.** A kernel stands for a loop:

```goose
par for &a, i in acc { accelerate(i, pos, a); }
```

That loop is how a program runs the function on the CPU. The compiler checks
a kernel's writes by checking that loop, with the rules of spec §11.3 as they
are: both functions above, written without `gpu` and called from such loops,
pass today and run. So a kernel cannot write an element that is not its own,
because it has no name for one. GLSL has no such check: two invocations that
write one element are a race that nothing reports.

On the CPU, each gets lanes from a `par simd for` around its call. Under a
`par for` or a plain loop, `accelerate` runs its inner loop in the widest
version the machine has, since it is also a `simd fn`
([6.7](#67-gpu-beside-simd-and-the-other-words)).

### 7.2 For and against

For it:

* It is the smallest step from a kernel in GLSL. The compiler gains the
  printer, the program uses `gfx` as before, and the package changes in one
  place, the lengths ([6.3](#63-layout-and-lengths)).
* The program decides when data moves, what stays, what is waited for, and
  in what order with drawing.
* A kernel is still a function. A test can call it in a loop on the CPU,
  under a debugger and with a debug build's checks, and a program can run
  that loop where there is no device. Its floats then differ slightly from
  the shader's ([6.5](#65-floats)).
* Its writes are checked and its indexing is proven.
* It is the form shading needs anyway ([section 8](#8-shading-stage-functions)).

Against it:

* A kernel takes more writing than a marked loop: a function apart from the
  algorithm, a pipeline, the binding calls, the count of groups.
* It goes by stricter rules than the code around it. A function that computes
  in `f64`, or keeps an integer that needs 64 bits, cannot be called from
  one, so a program may hold some helpers twice.
* It is a map over elements. Atomics, memory shared by a group, a write to an
  element chosen at run time and a dispatch sized by an earlier one have no
  form in it. Such kernels stay GLSL, or wait for functions that only a
  shader may call.
* Loops over bytes do not fit, since an invocation cannot own a byte
  ([6.3](#63-layout-and-lengths)).
* Binding is by position and unchecked. A buffer of another element type
  bound where `pos` is expected is not an error, as it is not today, unless
  `gfx` gains buffers and pipelines that carry types.

### 7.3 What other languages did

The systems that compute on a GPU from a general language differ most in who
decides when data crosses.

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

## 8. Shading: stage functions

A vertex or fragment stage is a function from its inputs to its outputs. It
is a `gpu fn` ([section 6](#6-gpu-fn-a-goose-function-as-a-shader)), with an
interface of its own.

### 8.1 A stage as a function

`bench/gpu_cost/shade_on_cpu.goose` holds the world shaders of
`samples/30_mini_minecraft.goose` as Goose functions. They check and run
today, as ordinary functions with a stand-in for the texture. In outline, as
the `gpu fn`s they would be:

```goose
// What the vertex stage hands the fragment stage.
struct Surface { clip: float4, world: float3, normal: float3, uv: float2, shade: f32, material: f32 }

gpu fn world_vertex(v: Vertex, scene: Scene) -> Surface {
    Surface { clip: mul(scene.view_proj, float4 { v.pos.x, v.pos.y, v.pos.z, 1.0 }), world: v.pos,
              normal: v.normal, uv: v.uv, shade: v.shade, material: v.material }
}

gpu fn world_fragment(s: Surface, scene: Scene, atlas: Texture2D) -> float4 {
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
parameter, the two cannot disagree. With two results, the position and a
struct of what is passed on, that struct could be the one a GLSL shader names
in `shader_link` ([4.1](#41-what-a-program-writes)).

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
* Goose is less convenient for this code than GLSL is, until the additions of
  [section 5](#5-what-shader-code-needs-from-the-library-and-the-language)
  exist.
* A graphics debugger shows the generated shader, not the Goose.
* The emitter has to stay right on three backends, for a part of the
  language that only programs with shaders use.

### 8.2 What other languages did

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
  with. Section 4 is that sharing, for the shading language Goose already
  compiles.

## 9. The pieces

A compute kernel is the body of a marked loop with a name. A vertex or
fragment stage is a pure function. Both are the same printing problem, and
most of the work is shared.

| Piece | Used by | Size, estimated |
|---|---|---|
| Declarations from types: blocks, vertex inputs, passed values and buffers, with their layout checks and numbering | GLSL shaders, and every function's signature | 400 to 600 lines |
| Additions to `vec` and `math`, and the rank of a literal | code for the CPU, and functions as shaders | 150 to 250 lines of library, about twenty of compiler |
| `gpu fn`: the word, and its rules checked at the declaration | every function compiled as a shader | a few hundred lines, with the editors' grammars and the formatter |
| A kernel's interface, and its check as a marked loop | kernels | a few hundred lines |
| The printer of an inlined body | every function compiled as a shader | 1,500 to 3,000 lines |
| Shader names for `math`, and later for sampling and derivatives | kernels need `math`; stages all three | a table |
| Lengths: a block the package fills, and the blob's next version | every function with a slice parameter | small, in the compiler and in the package |
| The interface of a stage: position, passed values, targets, textures, `discard` | stages | 500 to 1,000 lines |
| Tests against the C backend on generated functions | every function compiled as a shader | a generator like `test/spmd_fuzz.py` |
| Buffers and pipelines that carry types | optional, for either way to write a shader | work in the `gfx` package |

So the second use costs little once the first exists: an interface, and a few
names. The two ways to write a shader meet in one place as well. The same
builtin compiles GLSL, a kernel and a stage, the blob is the same, and `gfx`
runs them alike.

## 10. Implementation plan

Nothing is started. When the work begins, it follows these steps. The first
two are independent of each other and of the rest, and each is worth having
if nothing after it is built. Steps 3 and 4 are the second way to write a
shader, and each ends in a measure that decides whether to go on. The sizes
are estimates of the kind [6.6](#66-the-emitter) warns about.

| Step | A program gains | Changes | Needs |
|---|---|---|---|
| 1 | one definition of each struct that a GLSL shader uses | the compiler | nothing |
| 2 | functions of vectors, and literals beside an `f32` | `vec`, `math`, one rule of the specification | nothing |
| 3 | compute kernels written in Goose | the compiler; lengths in the blob and in the package | step 1 |
| 4 | vertex and fragment stages written in Goose | the compiler; Goose code in the package | step 3, and step 2 to read well |

### 10.1 Step 1: declarations from types

What a program gains is [section 4](#4-declarations-from-goose-types).

* **The parts.** `TypeCheck::EmbedShader` (`src/typecheck_builtins.h`) takes
  each part of a shader's source through `ConstStrLit` today: a string
  literal, or a `let` or `const` global initialized with one. A part can then
  also be a declaration: a call of one of the new builtins
  (`src/builtins.h`), or a global initialized with one. A declaration is a
  part and nothing else. It has no value that a program could use otherwise.
* **One new header beside `src/gfx.h`** holds what every later step uses
  again: the map from Goose types to GLSL types, the three layouts (Goose's
  packed one, std140 and std430) with the message that names a field and its
  `pad`, and the printer of declarations.
* **Numbering** follows SDL_GPU's rule, which `check_bindings`
  (`src/shaderc.c`) enforces today. Uniform blocks have a set of their own in
  each stage, so their bindings follow from the order of the parts. A buffer
  comes after the samplers and storage textures of its set, which are written
  by hand. The compiler takes their count from cute_spirv's reflection of a
  first compile of the shader.
* **The layout check.** For a block, reflection gives each member's offset
  and the block's size, to compare with the struct's. For a buffer's element
  the compiler computes std430.
* **Messages.** The lines the compiler writes are not the program's. An error
  in the GLSL keeps pointing at its line of the program, since `EmbedShader`
  already maps a line of the joined source to its part. An error about a
  declaration is reported at the part and names the Goose field.
* **Not changed:** the blob, the package, cute_spirv, and shaders in files,
  since `embed_shader("x.frag")` takes no parts.

Tests:

* Programs in `test/gfx/` that draw and compute through declared parts. They
  compile in every configuration, and run where there is a device.
* A fixture with an `// error:` marker for each refusal: a `float3` field off
  its std140 offset, a struct whose size is not the block's, an `f64` or a
  `bool` field, a struct inside a buffer's element, a part outside
  `embed_shader`. The shader is compiled when the program is, so these need
  no device.
* The compiler's own std140 against cute_spirv's reflection, over generated
  structs.

Documentation: the Shaders section of `docs/stdlib.md`, and the builtins of
the specification (§12).

Done when the four samples that hold shaders (`samples/27_gfx_cube.goose`,
`28_physics_boxes`, `30_mini_minecraft` and `31_mini_doom`) declare no block,
vertex input or passed value by hand, and a wrong `pad` in any of their
structs is a compile error that names the field.

Size: 400 to 600 lines in the compiler.

### 10.2 Step 2: `vec`, `math` and literals

What a program gains is
[section 5](#5-what-shader-code-needs-from-the-library-and-the-language).

* **The library.** The functions of [5.1](#51-in-vec-and-math) in
  `stdlib/vec.goose`, with their entries in `docs/stdlib.md`, and the
  constants made `const`. Each function is a line or two. `min`, `max`,
  `clamp`, `abs` and `sign` are written for each vector type, because of the
  tie with `std`'s.
* **Lanes.** These functions will be called in `simd for` bodies, so
  `--simd-report` has to keep saying that such a body is lowered. They inline
  to operations on a vector's leaves, which the lane emitter has. Those that
  call `math` are a call per lane wherever the scalar function is one, as
  `sin` and `exp` are today
  ([child_threads.md](child_threads.md#32-math-functions)).
* **The rank of a literal** ([5.2](#52-a-literal-beside-an-f32)). One more
  rank in `MatchInfo::tier` (`src/typecheck.h`), set where `UnifyArgRaw`
  (`src/typecheck_calls.h`) finds that an argument fits by coercion: an
  adaptable literal ahead of a widened value. The text of spec §7.1 changes
  with it. Whether an integer literal gets the same treatment is decided
  here.

Tests: fixtures for the new functions beside those `vec` has; the calls of
5.2 as programs that compile, and the fixtures that expect an ambiguous call
of this shape changed; the generated C of every test program compared between
the compiler before and after, which should differ nowhere.

Done when the fragment function of `bench/gpu_cost/shade_on_cpu.goose` has no
helper of its own and no constant named for its type, and its length is near
GLSL's 31 lines.

Size: 150 to 250 lines of library, and about twenty in the compiler.

### 10.3 Step 3: kernel functions

What a program gains is [section 7](#7-computation-kernel-functions).

1. **`gpu fn`.** The word is read where `checkfree` is (`AtCheckfree` in
   `src/parser.h`), a keyword only there, and joins the editors' grammars
   (`tree-sitter/grammar.js`, `vscode/syntaxes/goose.tmLanguage.json`) and
   the formatter. Its rules
   ([section 6](#6-gpu-fn-a-goose-function-as-a-shader)) are checked at the
   declaration. What the function holds is judged from what the checker
   already summarizes for every function, for the sake of marked loops
   (`FnSpec::effects`, `FnSpec::outerwrites`). Its numbers and its aborts are
   judged by the passes of point 3. For `gpu simd fn` the versions are
   `simd`'s, and the shader ignores them. One rule changes for it: where the
   check of a `simd for` body refuses a call of a `simd fn`
   (`src/typecheck_flow.h`), a `gpu simd fn` is inlined instead
   ([6.7](#67-gpu-beside-simd-and-the-other-words)), and spec §7.12 and
   §11.3 say so.
2. **Acceptance.** `embed_shader("comp", f)` names a `gpu fn`. The checker
   reads the interface from its signature ([7.1](#71-a-kernel-as-a-function))
   into the declarations of step 1, with step 1's layout rule for the uniform
   structs. It then builds the loop that the kernel stands for, a function
   that holds a `simd for` around a call of `f` over buffers of its own, and
   checks it as any marked loop (`TypeCheck::CheckParBody`). An error is
   reported at the `embed_shader` call with the chain into the function, as
   an error in a generic function is reported at what instantiated it.
3. **The passes.** The loop goes through what a `simd for` goes through: its
   body inlined whole, and the bounds-check pass over the result. Two things
   that pass already computes are used.
   * What `abortfree fn` uses: each bounds check and each abort left in the
     body is an error at its line (`BCE::ClaimError` and `RefuseAborts`,
     [implementation.md §5.11](../implementation.md#511-verification)).
   * The lane ranges (`Ast::lanefacts`), which say which 64-bit integers fit
     32 bits. One that does not is an error that names the value, in the
     words of `--simd-report`. The ranges are kept for the body of each
     `simd for` today, and a `gpu fn` that no shader is made from needs them
     for its own body.

   The loop is a function that nothing calls, so these proofs rest on the
   kernel's own text and not on what the program's calls of it establish.
   Today's `abortfree` accepts the kernel of 7.1 without its test of
   `pos.len`, from the lengths at its one call; a shader's buffers are not
   those arrays.

   So the blob of a function is made after the optimizer and the bounds-check
   pass, where a GLSL shader's is made in the checker. `goose check` and the
   language server already run the generator without writing C, to report
   what `abortfree` refuses, and a `gpu fn`'s errors join those.
4. **The printer,** a new `src/codegen_glsl.h` beside `src/codegen_spmd.h`.
   It walks the inlined body as the lane emitter does, with struct values as
   their leaves and references as other names for places, and prints scalar
   GLSL:
   * the declarations as step 1 writes them, with each buffer an array of
     `uint`;
   * `main`, which returns at once in an invocation past the length of its
     own buffers;
   * loads and stores of fields as words at Goose's offsets
     ([6.3](#63-layout-and-lengths));
   * Goose's rules for integers and conversions, written out
     ([6.2](#62-numbers));
   * `math`'s externs by a table of names. A function without a name in GLSL
     is an error.

   The text goes to `CompileShader` (`src/gfx.h`) as hand-written GLSL does,
   and `--shader-source glsl` prints it, beside `msl` and `hlsl`. Buffers of
   words with bit casts are the one thing in it that hand-written shaders
   seldom use. `bench/gpu_cost/word_buffers.goose` runs them on two backends.
5. **Lengths,** the change outside the compiler. The blob gets its next
   version (`src/gfx_blob.h`, and the package's copy of it): a flag, and the
   slot of a uniform block that holds the length of each buffer. The package
   fills that block at a dispatch, from the sizes of the buffers bound. The
   block is also a part that a GLSL shader can name.
6. **Tests.**
   * A generator of kernels in the manner of `test/spmd_fuzz.py`. Each kernel
     runs as its loop on the CPU and as a shader through `gfx` without a
     window. Integers must agree bit for bit, and floats within the bounds of
     [6.5](#65-floats). It runs on Direct3D 12 and Vulkan on a developer's
     machine, and on lavapipe in Linux CI.
   * A fixture for each rule of `gpu fn` and each refusal of an interface,
     and the printed GLSL of a handful of kernels compared with expected
     text.
7. **The specification:** a section for `gpu fn` beside §7.19, with its four
   rules and what it says of floats, and the interface of a kernel.

Done when:

* the two kernels of `bench/gpu_cost/gpu_cost.goose` and the particles of
  `bench/gpu_cost/word_buffers.goose`, written as Goose functions, give what
  their GLSL gives within the float bounds, in times within a tenth of the
  GLSL written with the same loads;
* the generator finds nothing on those backends over a long run;
* what had to be asked of cute_spirv is known.

If the printer comes out at several times its estimate, or the backends keep
disagreeing in ways the generator finds, the path ends here, and steps 1 and
2 stand as they are.

Size: 3,000 to 5,000 lines with checks and tests.

### 10.4 Step 4: stage functions

What a program gains is [section 8](#8-shading-stage-functions).

1. **The interface** of a vertex and of a fragment `gpu fn`
   ([8.1](#81-a-stage-as-a-function)) onto step 1's declarations: the vertex
   parameter as inputs, the result as the position and the passed values, a
   fragment function's result as its targets.
2. **In the package, as Goose code:** the types a texture parameter has, and
   `sample`, the derivatives and `discard` as functions that only a shader
   may call. Their names in a shader come from their declarations
   ([6.1](#61-what-the-code-may-hold)). The compiler refuses each outside the
   stage it belongs to.
3. **The printer** gains `in` and `out`, the position, samplers and
   `discard`.
4. **A sample ported.** The world shaders of
   `samples/30_mini_minecraft.goose` exist as Goose functions in
   `bench/gpu_cost/shade_on_cpu.goose`. With both forms in one test, their
   frames are compared pixel by pixel within a tolerance, and so are their
   times and their lengths.

Done when the port draws the same frame. Reading the two forms side by side
then says which the samples should use.

Size: 800 to 1,500 lines.

### 10.5 Later, each when a program asks for it

* **Bindings that carry types.** A buffer that knows its element type, and a
  pipeline that knows its vertex, its blocks and what its stages pass on, so
  that `gfx` reports a mismatch. This is more of the blob, and work in the
  package.
* **Typed loads in a function's buffers,** where an element's layout is
  std430's. Words cost 3 to 8% in a kernel that mostly loads, and up to 35%
  at the largest size measured ([6.3](#63-layout-and-lengths)).
* **Uniform blocks as words,** so that a function's uniform struct needs no
  padding.
* **Functions only a shader may call** for atomics and for memory shared by a
  group, if kernels in Goose are to cover what kernels in GLSL do.
* **Images.** A texture as a kernel's parameter, indexed in two dimensions,
  for the loops over bytes.
* **`precise`,** asked of cute_spirv, if equal bits for `+`, `-` and `*` are
  wanted where a device rounds to nearest.
* **The report.** `--claims` saying which functions would hold `gpu`, as it
  does for `checkfree` and `abortfree`
  ([llm_frontier.md](llm_frontier.md#12-rules-for-a-new-claim)).
* **WGSL,** with a WebGPU target ([wasm.md](wasm.md)).

## 11. Open questions

* **The spelling of the parts** ([4.1](#41-what-a-program-writes)): a builtin
  per kind with the type as its argument, as sketched, or one builtin that
  takes the kind as a string. And which Goose type is a `mat4`: any struct of
  four `float4` with that name, or `gfx`'s alone.
* **The integer literal** ([5.2](#52-a-literal-beside-an-f32)): whether
  `pow(x, 2)` should go where `pow(x, 2.0)` goes.
* **The float bounds.** The specification says that a `gpu fn`'s floats are
  the device's. Whether it also states bounds, those the graphics APIs give
  for each operation, or only that results may differ. Whether `precise`
  should be asked of cute_spirv, to get at least `+`, `-` and `*` equal where
  a device rounds to nearest.
* **Every `simd fn` in a `simd for`.** A `gpu simd fn` called there is
  inlined ([6.7](#67-gpu-beside-simd-and-the-other-words)). The reason is not
  about the GPU: the loop gives its function versions of its own. Whether the
  same should hold for every `simd fn`, in place of today's error.
* **A 64-bit parameter of a `gpu fn`.** A kernel's index is bounded by its
  buffer. A helper that is itself declared `gpu` has no such bound for an
  `i64` parameter. Whether a `requires` clause gives it one, or the parameter
  has to be 32 bits wide.
* **Aborts.** Refusal fits the language and makes every lookup at a computed
  index need a proof. Whether recording is wanted as well, for debug builds.
* **A vertex function's result:** one struct that begins with the position,
  or the position and a struct ([8.1](#81-a-stage-as-a-function)).
* **Functions only a shader may call.** How one is declared, for which
  `extern gpu fn` with the shader's name is one spelling, and what it does
  when a test runs its caller on the CPU: a stand-in body, as the texture of
  `bench/gpu_cost/shade_on_cpu.goose` has, or a refusal.
* **Images.** Loops over bytes are the common marked loops, and on a GPU
  their arrays are textures. Whether a kernel's parameter can be a texture
  that it indexes as an array of two dimensions.
* **Reductions.** A float `reduce var` has a fixed order of 256 blocks and 16
  lanes. A GPU could keep that order with one invocation per lane of a
  block, 4,096 in all. Whether sums belong in kernels at all, or stay with
  the program.
* **Typed bindings.** How far `gfx` should go: a buffer that knows its
  element type, a pipeline that knows its vertex and its blocks.
* **Long dispatches.** Windows resets a GPU that does not answer for two
  seconds, and the program's device is lost ([tdr]). Who cuts a long
  computation below that, when the program dispatches by hand.
* **WebGPU.** cute_spirv prints WGSL, whose rules are stricter. It rejects
  sampling with derived levels outside uniform control flow, for one
  ([wgsl]).

## 12. Considered and not chosen

**`gpu for`,** a third qualifier beside `simd` and `par`, which would compile
a loop's body as a compute shader and run it where the loop stands:

```goose
gpu for &a, i in acc {
    var sum = float3 { 0.0, 0.0, 0.0 };
    for q in ps { sum = sum + pull(ps[i], q); }
    a = float4 { sum.x, sum.y, sum.z, 0.0 };
}
```

It is one word on a loop that exists, with rules the programmer knows from
`par for`, and it is the idea this note began with. The reasons against it:

* **Every loop pays its round trip.** The arrays a loop captures are the
  program's, so they go up before the loop and come back after it, and two
  loops over one array move it twice. Section 2 measures that: `par simd for`
  wins unless an iteration does thousands of operations per byte moved. The
  loop must also be waited for, since the program may read the array next.
* **It uploads what is captured, not what is read.** A loop that looks up 100
  entries of a large table uploads the table, each time.
* **Whether the word helps depends on sizes that are known at run time.** It
  either always offloads, and slows a small loop by a quarter of a
  millisecond, or a runtime guesses.
* **The results change** ([6.5](#65-floats)). `par` and `simd` are
  permissions that change no result, and this word could not be one. With a
  CPU form beside it, one program would give different bits on different
  machines.
* **Few loops qualify as they are written.** Loops that write bytes do not
  ([6.3](#63-layout-and-lengths)), nor do loops over `f64` or `i64` elements
  ([6.2](#62-numbers)). `samples/21_raytrace.goose`, the kind of loop one
  would mark first, shades by a `recursive fn`.
* **A GPU runtime moves into the language.** Generated code would open a
  device, make pipelines and buffers, and wait. That is the `gfx` package,
  which a program would then depend on without importing it, or a second
  runtime inside the language's own. SDL_GPU's command buffers belong to the
  thread that acquired them ([sdl-cmd]) and `gfx` is for the main thread
  only, so a `thread_fn` worker could not run such a loop. One dispatch must
  stay well below the two seconds of Windows's watchdog ([tdr]), so the
  runtime would cut a long loop up without knowing how long an iteration
  takes. And SDL_GPU's limits, 8 buffers read and 8 written, would be the
  loop's.
* **It is a map and nothing more,** as a kernel function is, but with no GLSL
  beside it for the rest.

A second form kept the loop and dropped the hidden transfer. The loop would
run over arrays that live on the GPU, a new kind of array that the CPU reads
only by a call, or over arrays lent to the GPU for the length of a block.
That answers the first three points and keeps the others. It also needs
something new in the type system, to say what a buffer and a kernel function
already say. Every system that started with a directive on a loop grew such
placement afterwards ([7.3](#73-what-other-languages-did)).

Two measurements could move the first point: a GPU that shares the CPU's
memory, with a path in the package that does not copy, and a machine with few
cores ([2.3](#23-what-the-numbers-say)). They would not move the others.

The rest:

* **Goose as the only shading language,** with GLSL removed. The printer and
  the dialect are a risk that a program must be able to step around
  ([section 3](#3-the-direction)).
* **A function compiled as a shader without a mark,** refused only where
  `embed_shader` names it. It is the least syntax. But such a function goes
  by other rules than the code around it, 32 bits and the device's floats,
  and a reader should see that at the function.
* **A kernel as an entry point of its own kind,** as `thread_fn` is. Such a
  function could not be called on the CPU, which is how a kernel is tested
  and what a program runs where there is no device.
* **A kernel that takes its whole buffer and an index,** and writes `ps[i]`.
  It reads as GLSL does, and needs a new rule for what `i` owns: today's
  rules refuse it, since a marked loop hands a function its captured arrays
  read-only. A reference to the element needs no rule
  ([7.1](#71-a-kernel-as-a-function)).
* **A shader declaration with syntax of its own:** inputs, uniforms and
  stage functions in one block, as HXSL has them in a class. It makes the
  interface explicit and lets several shaders be combined. It is a second
  kind of declaration to learn, where a function's signature is one the
  language has.
* **The whole language on the GPU,** with data stacks in buffers and thread
  programs as shaders. Growth, references and recursion have no form there,
  and emulating them costs what Vcc measured.
* **Clamping an index that is out of range**, as WebGPU implementations may.
  It changes results silently.
* **Converting layouts at every upload.** Words need no conversion and no
  second copy ([6.3](#63-layout-and-lengths)).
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
