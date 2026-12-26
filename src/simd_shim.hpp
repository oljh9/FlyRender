// Apple의 <simd/simd.h> 가운데 이 프로젝트가 쓰는 부분만 같은 이름으로 제공한다
#pragma once
#ifdef __APPLE__
#include <simd/simd.h>
#else
#include <cmath>
struct simd_float3 { float x, y, z; float& operator[](int i) { return (&x)[i]; } float operator[](int i) const { return (&x)[i]; } };
struct alignas(16) simd_float4 { float x, y, z, w; float& operator[](int i) { return (&x)[i]; } float operator[](int i) const { return (&x)[i]; } };
struct simd_float4x4 { simd_float4 columns[4]; };
struct simd_double3 { double x, y, z; };
static inline simd_float3 simd_make_float3(float x, float y, float z) { return {x, y, z}; }
static inline simd_float4 simd_make_float4(float x, float y, float z, float w) { return {x, y, z, w}; }
static inline simd_float3 operator+(simd_float3 a, simd_float3 b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
static inline simd_float3 operator-(simd_float3 a, simd_float3 b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
static inline simd_float3 operator*(simd_float3 a, float s) { return {a.x * s, a.y * s, a.z * s}; }
static inline simd_float3 operator*(float s, simd_float3 a) { return a * s; }
static inline simd_float4 operator+(simd_float4 a, simd_float4 b) { return {a.x + b.x, a.y + b.y, a.z + b.z, a.w + b.w}; }
static inline simd_float4 operator-(simd_float4 a, simd_float4 b) { return {a.x - b.x, a.y - b.y, a.z - b.z, a.w - b.w}; }
static inline float simd_dot(simd_float3 a, simd_float3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
static inline simd_float3 simd_cross(simd_float3 a, simd_float3 b) { return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }
static inline simd_float3 simd_normalize(simd_float3 a) { float l = std::sqrt(simd_dot(a, a)); return l > 0 ? a * (1 / l) : a; }
static inline simd_float4x4 simd_mul(const simd_float4x4& a, const simd_float4x4& b) { simd_float4x4 r; for (int c = 0; c < 4; c++) for (int k = 0; k < 4; k++) { float s = 0; for (int j = 0; j < 4; j++) s += a.columns[j][k] * b.columns[c][j]; r.columns[c][k] = s; } return r; }
static inline simd_float4x4 simd_transpose(const simd_float4x4& a) { simd_float4x4 r; for (int c = 0; c < 4; c++) for (int k = 0; k < 4; k++) r.columns[c][k] = a.columns[k][c]; return r; }
static inline simd_float4x4 simd_inverse(const simd_float4x4& a) {
    double m[16], inv[16]; for (int c = 0; c < 4; c++) for (int k = 0; k < 4; k++) m[c * 4 + k] = a.columns[c][k];
    inv[0] = m[5]*m[10]*m[15] - m[5]*m[11]*m[14] - m[9]*m[6]*m[15] + m[9]*m[7]*m[14] + m[13]*m[6]*m[11] - m[13]*m[7]*m[10];
    inv[4] = -m[4]*m[10]*m[15] + m[4]*m[11]*m[14] + m[8]*m[6]*m[15] - m[8]*m[7]*m[14] - m[12]*m[6]*m[11] + m[12]*m[7]*m[10];
    inv[8] = m[4]*m[9]*m[15] - m[4]*m[11]*m[13] - m[8]*m[5]*m[15] + m[8]*m[7]*m[13] + m[12]*m[5]*m[11] - m[12]*m[7]*m[9];
    inv[12] = -m[4]*m[9]*m[14] + m[4]*m[10]*m[13] + m[8]*m[5]*m[14] - m[8]*m[6]*m[13] - m[12]*m[5]*m[10] + m[12]*m[6]*m[9];
    inv[1] = -m[1]*m[10]*m[15] + m[1]*m[11]*m[14] + m[9]*m[2]*m[15] - m[9]*m[3]*m[14] - m[13]*m[2]*m[11] + m[13]*m[3]*m[10];
    inv[5] = m[0]*m[10]*m[15] - m[0]*m[11]*m[14] - m[8]*m[2]*m[15] + m[8]*m[3]*m[14] + m[12]*m[2]*m[11] - m[12]*m[3]*m[10];
    inv[9] = -m[0]*m[9]*m[15] + m[0]*m[11]*m[13] + m[8]*m[1]*m[15] - m[8]*m[3]*m[13] - m[12]*m[1]*m[11] + m[12]*m[3]*m[9];
    inv[13] = m[0]*m[9]*m[14] - m[0]*m[10]*m[13] - m[8]*m[1]*m[14] + m[8]*m[2]*m[13] + m[12]*m[1]*m[10] - m[12]*m[2]*m[9];
    inv[2] = m[1]*m[6]*m[15] - m[1]*m[7]*m[14] - m[5]*m[2]*m[15] + m[5]*m[3]*m[14] + m[13]*m[2]*m[7] - m[13]*m[3]*m[6];
    inv[6] = -m[0]*m[6]*m[15] + m[0]*m[7]*m[14] + m[4]*m[2]*m[15] - m[4]*m[3]*m[14] - m[12]*m[2]*m[7] + m[12]*m[3]*m[6];
    inv[10] = m[0]*m[5]*m[15] - m[0]*m[7]*m[13] - m[4]*m[1]*m[15] + m[4]*m[3]*m[13] + m[12]*m[1]*m[7] - m[12]*m[3]*m[5];
    inv[14] = -m[0]*m[5]*m[14] + m[0]*m[6]*m[13] + m[4]*m[1]*m[14] - m[4]*m[2]*m[13] - m[12]*m[1]*m[6] + m[12]*m[2]*m[5];
    inv[3] = -m[1]*m[6]*m[11] + m[1]*m[7]*m[10] + m[5]*m[2]*m[11] - m[5]*m[3]*m[10] - m[9]*m[2]*m[7] + m[9]*m[3]*m[6];
    inv[7] = m[0]*m[6]*m[11] - m[0]*m[7]*m[10] - m[4]*m[2]*m[11] + m[4]*m[3]*m[10] + m[8]*m[2]*m[7] - m[8]*m[3]*m[6];
    inv[11] = -m[0]*m[5]*m[11] + m[0]*m[7]*m[9] + m[4]*m[1]*m[11] - m[4]*m[3]*m[9] - m[8]*m[1]*m[7] + m[8]*m[3]*m[5];
    inv[15] = m[0]*m[5]*m[10] - m[0]*m[6]*m[9] - m[4]*m[1]*m[10] + m[4]*m[2]*m[9] + m[8]*m[1]*m[6] - m[8]*m[2]*m[5];
    double det = m[0]*inv[0] + m[1]*inv[4] + m[2]*inv[8] + m[3]*inv[12]; det = det != 0 ? 1 / det : 0; simd_float4x4 r; for (int c = 0; c < 4; c++) for (int k = 0; k < 4; k++) r.columns[c][k] = (float)(inv[c * 4 + k] * det); return r;
}
#endif
