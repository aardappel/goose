// An atomic whose result is used runs ahead of its statement in HLSL and
// MSL, so one that might not run at all, in an operand of ?:, is an error.
fn main() {
    let cs = embed_shader("comp", """
        layout(local_size_x = 64) in;
        layout(std430, set = 1, binding = 0) buffer Count { uint count[]; };
        void main() {
            uint i = gl_GlobalInvocationID.x;
            count[1] = i > 3u ? atomicAdd(count[0], 1u) : 0u;
        }
        """);
    print(cs.len);
}
// error: the result of 'atomicAdd' in an operand of &&, || or ?: is not supported in HLSL/MSL output
