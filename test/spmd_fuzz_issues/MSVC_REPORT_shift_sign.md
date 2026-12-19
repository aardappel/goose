# Draft: Developer Community report (not filed)

Found December 18 2026 by differential fuzzing of generated C (seed 51144 of
the stage2 preset; seed 60089 probably too, see README.md). Reproducer:
`msvc_shift_sign.c` beside this file.

---

**Title:** MSVC 19.51 /O1 /O2: sign test of `(int8_t)((uint64_t)k << 5)` folded to the sign of `k`

The sign of a narrow value shifted left in a 64-bit unsigned type and
converted back to the narrow type is computed as the sign of the value
before the shift. All of it is defined C: the shift is of an unsigned
value, and the conversion to `int8_t` is modulo 2^8 as MSVC documents.

```c
#include <stdio.h>
#include <stdint.h>

/* Bit 2 of x: shifted left by 5, it is the sign bit of the low byte. */
__declspec(noinline) int bit2(int x)
{
    int8_t k = (int8_t)x;
    return (int8_t)((uint64_t)k << 5) < 0;
}

/* Bit 10 of x, the same way through 16 bits. */
__declspec(noinline) int bit10(int x)
{
    int16_t k = (int16_t)x;
    return (int16_t)((uint64_t)k << 5) < 0;
}

int main(void)
{
    printf("%d %d %d %d\n", bit2(4), bit2(-128), bit10(1024), bit10(-32768));
    return 0;
}
```

```
> cl /O2 msvc_shift_sign.c && msvc_shift_sign
0 1 0 1
> cl /Od msvc_shift_sign.c && msvc_shift_sign
1 0 1 0
```

Expected `1 0 1 0` (clang-cl, gcc, and cl /Od print it). x64 code for
`bit2` at /O2:

```
movzx   eax, cl
shr     eax, 7          ; the sign of k; 19.50 emits shr eax, 2 / and eax, 1
ret
```

**Scope.** Wrong at /O1 and /O2, also with /arch:AVX2, on x64, x86 (`shr al, 7`)
and ARM64 (`ubfx w0,w0,#7,#1`). The same with `>= 0`, with a 16-bit
type, and with `k` an `uint8_t`. Right with an `int` source not narrowed
first, with `== -128` or `< 5`, and with the shift done in `uint32_t` in
the function above; but in a loop where the condition is loop-invariant
the `uint32_t` form and `(int8_t)(((uint32_t)k << 5) & 0xff)` fail too.

**Versions** (assembly on Compiler Explorer, x64 /O2): 19.20, 19.29,
19.30, 19.38, 19.40, 19.43, 19.44, 19.50 (VS 18.0 and 18.2) right; 19.51
(VS 18.6, 19.51.36246) and "latest" wrong. Locally cl 19.51.36260
(toolset 14.51.36231) wrong; 19.44.35229 and the 19.52.36725 preview
(toolset 14.52.36725) right, at /O1 and /O2.

**Workaround.** `/d2ssa-patterns-cmp-`, a switch 19.50 does not have yet,
restores the right result; so do `/d2ssa-undef-int-overflow-` and
`/d2SSAOptimizer-`. `/d2ssa-patterns-conv-` fixes the function above but
not the loop-invariant forms.
