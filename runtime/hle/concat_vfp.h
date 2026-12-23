#pragma once
// NEON handles only the byte order. Scalar VFP preserves subnormals and rounds after each guest step.
// d16..21 hold the six fixed double factors. s12..20 hold the other factors and signed zeros.
// Process two columns together, reusing their six input registers only after their last read.
inline void concat_vfp(const uint8_t* left, const uint8_t* in, uint8_t* out, unsigned count) {
    asm volatile(R"(
        .macro cols x,y,u,v,w,z
        vcvt.f64.f32 d22, \u
        vcvt.f64.f32 d23, \v
        vcvt.f64.f32 d24, \w
        vcvt.f64.f32 d25, \z
        vmul.f32 s21, \x, s12
        vmul.f32 s22, \y, s12
        vmul.f32 s23, \x, s13
        vmul.f32 s24, \y, s13
        vmul.f32 s25, \x, s14
        vmul.f32 s26, \y, s14
        vcvt.f64.f32 d26, s21
        vcvt.f64.f32 d27, s22
        vcvt.f64.f32 d28, s23
        vcvt.f64.f32 d29, s24
        vcvt.f64.f32 d30, s25
        vcvt.f64.f32 d31, s26
        vmla.f64 d26, d22, d16
        vmla.f64 d27, d23, d16
        vmla.f64 d28, d22, d18
        vmla.f64 d29, d23, d18
        vmla.f64 d30, d22, d20
        vmla.f64 d31, d23, d20
        vcvt.f32.f64 s21, d26
        vcvt.f32.f64 s22, d27
        vcvt.f32.f64 s23, d28
        vcvt.f32.f64 s24, d29
        vcvt.f32.f64 s25, d30
        vcvt.f32.f64 s26, d31
        vcvt.f64.f32 d26, s21
        vcvt.f64.f32 d27, s22
        vcvt.f64.f32 d28, s23
        vcvt.f64.f32 d29, s24
        vcvt.f64.f32 d30, s25
        vcvt.f64.f32 d31, s26
        vmla.f64 d26, d24, d17
        vmla.f64 d27, d25, d17
        vmla.f64 d28, d24, d19
        vmla.f64 d29, d25, d19
        vmla.f64 d30, d24, d21
        vmla.f64 d31, d25, d21
        vcvt.f32.f64 \x, d26
        vcvt.f32.f64 \y, d27
        vcvt.f32.f64 \u, d28
        vcvt.f32.f64 \v, d29
        vcvt.f32.f64 \w, d30
        vcvt.f32.f64 \z, d31
        .endm
        vld1.8 {d0-d3}, [%[left]]!
        vld1.8 {d4-d5}, [%[left]]
        vrev32.8 q0, q0
        vrev32.8 q1, q1
        vrev32.8 q2, q2
        veor q5, q5, q5
        vcvt.f64.f32 d16, s1
        vcvt.f64.f32 d17, s2
        vcvt.f64.f32 d18, s5
        vcvt.f64.f32 d19, s6
        vcvt.f64.f32 d20, s9
        vcvt.f64.f32 d21, s10
        vmov.f32 s12, s0
        vmov.f32 s13, s4
        vmov.f32 s14, s8
        vmov.f32 s15, s3
        vmov.f32 s16, s7
        vmov.f32 s17, s11
        vmul.f32 s18, s2, s21
        vmul.f32 s19, s6, s21
        vmul.f32 s20, s10, s21
    1:
        vld1.8 {d0-d3}, [%[in]]!
        vld1.8 {d4-d5}, [%[in]]!
        vrev32.8 q0, q0
        vrev32.8 q1, q1
        vrev32.8 q2, q2
        cols s0,s1,s4,s5,s8,s9
        cols s2,s3,s6,s7,s10,s11
        vadd.f32 s2, s2, s18
        vadd.f32 s3, s3, s15
        vadd.f32 s6, s6, s19
        vadd.f32 s7, s7, s16
        vadd.f32 s10, s10, s20
        vadd.f32 s11, s11, s17
        vrev32.8 q0, q0
        vrev32.8 q1, q1
        vrev32.8 q2, q2
        vst1.8 {d0-d3}, [%[out]]!
        vst1.8 {d4-d5}, [%[out]]!
        subs %[n], %[n], #1
        bne 1b
        .purgem cols
    )" : [left] "+&r"(left), [in] "+&r"(in), [out] "+&r"(out), [n] "+&r"(count)
       : : "memory", "cc", "q0","q1","q2","q3","q4","q5","q6",
           "q8","q9","q10","q11","q12","q13","q14","q15");
}
