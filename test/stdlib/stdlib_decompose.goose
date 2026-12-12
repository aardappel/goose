// runtime-debug: decompose works from checkfree code at either float width.
import std;
import quat;

checkfree fn rebuild<T>(m: vec4<T>[4], reflected: bool, eps: T) {
    let t, q, s, ok = decompose(m);
    assert(ok && t == xyz(m[3]) && abs(length_sq(q) - 1.0) < eps);
    assert((s.x < 0.0) == reflected && s.y > 0.0 && s.z > 0.0);
    // Compare each axis at its own scale: their magnitudes can be too far
    // apart even to form a ratio, let alone a common error bound.
    let actual = compose(t, q, s);
    for i in 3 {
        let d = xyz(actual[i] - m[i]);
        let magnitude = if i == 0 { abs(s.x) } else if i == 1 { s.y } else { s.z };
        assert(length(d / magnitude) < eps);
    }
    assert(actual[3] == m[3]);
}

checkfree fn reject<T>(m: vec4<T>[4]) {
    let t, q, s, ok = decompose(m);
    assert(!ok && t == default<vec3<T>>() && s == default<vec3<T>>());
    assert(q == quat<T> { 0.0, 0.0, 0.0, 1.0 });
}

checkfree fn main() {
    // A quarter turn about z, with a reflection on y, in column order.
    let mirrored: double4x4 = [
        double4 { 0.0, 2.0, 0.0, 0.0 }, double4 { 3.0, 0.0, 0.0, 0.0 },
        double4 { 0.0, 0.0, 4.0, 0.0 }, double4 { 7.0, -2.0, 9.0, 1.0 },
    ];
    rebuild(mirrored, true, 1e-12);
    let t, q, s, ok = decompose(mirrored);
    assert(ok && t.z == 9.0 && s == double3 { -2.0, 3.0, 4.0 });
    assert(rotate(q, double3 { 1.0, 0.0, 0.0 }).y < -0.999999);
    rebuild(double4x4_identity, false, 1e-12);
    for x in [-2.0, 2.0] {
        for y in [-0.5, 0.5] {
            for z in [-7.0, 7.0] {
                let m = mul(rotate_y(PI), scale(double3 { x, y, z }));
                rebuild(m, x * y * z < 0.0, 1e-12);
            }
        }
    }
    let rot = rotate(double3 { 2.0, -1.0, 3.0 }, 0.72);
    rebuild(mul(rot, scale(double3 { 1e-300, 1e300, -4.0 })), true, 1e-12);
    let small = rotate(float3 { 2.0, 5.0, 1.0 }, 1.2);
    rebuild(mul(small, scale(float3 { -1e30, 1.0, -1e-30 })), false, 1e-5);

    reject(scale(float3 { 1.0, 0.0, 1.0 }));
    reject(scale(double3 { -1.0, 1.0, INF }));
    reject(translate(double3 { NAN, 0.0, 0.0 }));
    var shear = double4x4_identity;
    shear[1].x = 1e-8;
    reject(shear);
    var perspective = float4x4_identity;
    perspective[0].w = 1e-10;
    reject(perspective);
    var nonunit = double4x4_identity;
    nonunit[3].w = 2.0;
    reject(nonunit);
    var huge = double4x4_identity;
    huge[2].y = 1.6e308;
    huge[2].z = 1.6e308;
    reject(huge);
    print("decompose: signed scales, rotations and affine checks passed");
}
