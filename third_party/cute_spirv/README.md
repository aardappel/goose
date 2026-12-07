# cute_spirv

`cute_spirv.h` (v1.11) and its dependency `ckit.h`, copied from
[RandyGaul/cute_framework](https://github.com/RandyGaul/cute_framework),
`libraries/cute/`, at commit `a5c53e4a7ce9ccda35ae28a1e773880b2d70ca0d`
(2026-10-07). `ckit.h` is unmodified; `cute_spirv.h` carries the local
changes listed below.

`cute_spirv.h` compiles a subset of GLSL 450 to SPIR-V and transpiles it to
HLSL (Shader Model 5.1) and MSL, following SDL_GPU's binding conventions. The
compiler uses it to implement `embed_shader`. Both headers are compiled in
`src/shaderc.c`.

Local changes to `cute_spirv.h`, to re-apply when updating. All but the
last two are offered upstream as three stacked pull requests,
[#659](https://github.com/RandyGaul/cute_framework/pull/659),
[#660](https://github.com/RandyGaul/cute_framework/pull/660) and
[#661](https://github.com/RandyGaul/cute_framework/pull/661), whose final
`cute_spirv.h` (v1.14) differs from this copy only in its version and
history lines and in those last two; once they are merged, a fresh copy
replaces this one with only those to re-apply.

* `image3D` storage images, like `image2D` with `ivec3` coordinates and
  sizes: SPIR-V `Dim 3D`, HLSL `RWTexture3D`/`Texture3D`, MSL `texture3d`,
  WGSL `texture_storage_3d`. GLSL ES 3.00 output rejects them.
* The `r8` and `rg8` image formats (HLSL `unorm float`/`unorm float2`, WGSL
  `r8unorm`/`rg8unorm`).
* In HLSL output, `imageLoad` of an image with fewer than four components
  fills in the rest as GLSL does, with 0 and an alpha of 1, and
  `imageStore` stores just the components the image has.
* `bitCount`, `findLSB`, `findMSB`, `bitfieldExtract`, `bitfieldInsert` and
  `bitfieldReverse` on every output but GLSL ES 3.00, which rejects them.
* Conversions between bool and the numeric types in constructors
  (`uint(b)`, `vec3(bv)`, `bool(x)`).
* Function prototypes; a prototype must be defined, and a call cycle through
  one is an error.
* Integer constant expressions in layout qualifiers (`binding = BASE + 1`).
  Constant folding rejects division by zero and folds uint operands, and
  shifts by their left operand's type, as unsigned.
* `uimage2D` for an image of an unsigned integer format; `iimage2D` is an
  error, as there are no signed integer formats.
* Atomics whose results are used, in HLSL and MSL output: computed ahead of
  their statements into temporaries, where that cannot change what the
  statement does (otherwise an error). MSL output implements
  `atomicCompSwap` (it had none) and casts an atomic's destination by its
  own type rather than its operand's.
* HLSL output's `<buffer>_len()` helpers name their locals so that they
  cannot clash with a buffer named `c` or `s`.
* Images are declared as SDL_GPU binds them. In SPIR-V a `readonly` image
  is a sampled image (Sampled 1, format Unknown, read by `OpImageFetch` and
  sized by `OpImageQuerySizeLod`), as SDL's Vulkan backend binds a
  read-only storage texture as `VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE`. MSL
  output declares an image that no `imageLoad` reads `access::write`, not
  `read_write`, `writeonly` or not: Metal's validation refuses a texture
  made without shader reads for a `read_write` argument. `imageLoad` of a
  `writeonly` image and `imageStore` to a `readonly` one are errors.
* MSL output's `bitfieldExtract` and `bitfieldInsert` go through `cf_bfe`
  and `cf_bfi`, which give 0 and the base unchanged for a field of 0 bits,
  as GLSL does: Apple GPUs' `extract_bits` returns other bits for a width
  of 0.

Licenses:

* `cute_spirv.h`: choose the zlib license or the public-domain dedication
  (Unlicense). The full text is at the end of the file.
* `ckit.h`: public domain.

To update, copy both files from a newer cute_framework commit, record that
commit here, and re-apply the local changes above that it lacks.
