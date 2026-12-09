// A writeonly image cannot be loaded from: MSL declares it access::write,
// which has no read.
fn main() {
    let cs = embed_shader("comp", """
        layout(local_size_x = 8, local_size_y = 8) in;
        layout(set = 1, binding = 0, r32f) uniform writeonly image2D img;
        void main() {
            ivec2 p = ivec2(gl_GlobalInvocationID.xy);
            imageStore(img, p, imageLoad(img, p) + vec4(1.0));
        }
        """);
    print(cs.len);
}
// error: 'imageLoad' of writeonly image 'img'
