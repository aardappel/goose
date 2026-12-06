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

Local changes to `cute_spirv.h`, to re-apply (or send upstream) when
updating:

* `image3D` storage images, like `image2D` with `ivec3` coordinates and
  sizes: SPIR-V `Dim 3D`, HLSL `RWTexture3D`/`Texture3D`, MSL `texture3d`,
  WGSL `texture_storage_3d`. GLSL ES 3.00 output rejects them.
* The `r8` and `rg8` image formats (HLSL `unorm float`/`unorm float2`, WGSL
  `r8unorm`/`rg8unorm`).
* In HLSL output, `imageLoad` of an image with fewer than four components
  fills in the rest as GLSL does, with 0 and an alpha of 1, and
  `imageStore` stores just the components the image has.

Licenses:

* `cute_spirv.h`: choose the zlib license or the public-domain dedication
  (Unlicense). The full text is at the end of the file.
* `ckit.h`: public domain.

To update, copy both files from a newer cute_framework commit, record that
commit here, and re-apply the local changes above that it lacks.
