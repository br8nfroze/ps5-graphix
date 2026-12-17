// GRAPHIX - Minimal column-major 3D math utilities (no exceptions, no RTTI).
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <cmath>

namespace graphix
{

constexpr float kPi = 3.14159265359f;
constexpr float kTau = 6.28318530718f;

inline float radians(float deg)
{
    return deg * (kPi / 180.0f);
}

inline float clampf(float v, float lo, float hi)
{
    return v < lo ? lo : (v > hi ? hi : v);
}

inline float lerpf(float a, float b, float t)
{
    return a + (b - a) * t;
}

struct Vec2
{
    float x = 0.0f;
    float y = 0.0f;
};

inline Vec2 operator+(Vec2 a, Vec2 b) { return {a.x + b.x, a.y + b.y}; }
inline Vec2 operator-(Vec2 a, Vec2 b) { return {a.x - b.x, a.y - b.y}; }
inline Vec2 operator*(Vec2 a, float s) { return {a.x * s, a.y * s}; }

inline float length(Vec2 v)
{
    return std::sqrt(v.x * v.x + v.y * v.y);
}

struct Vec3
{
    float x = 0.0f;
    float y = 0.0f;
    float z = 0.0f;
};

inline Vec3 operator+(Vec3 a, Vec3 b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
inline Vec3 operator-(Vec3 a, Vec3 b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
inline Vec3 operator-(Vec3 a) { return {-a.x, -a.y, -a.z}; }
inline Vec3 operator*(Vec3 a, float s) { return {a.x * s, a.y * s, a.z * s}; }

inline float dot(Vec3 a, Vec3 b)
{
    return a.x * b.x + a.y * b.y + a.z * b.z;
}

inline Vec3 cross(Vec3 a, Vec3 b)
{
    return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
}

inline float length(Vec3 v)
{
    return std::sqrt(v.x * v.x + v.y * v.y + v.z * v.z);
}

inline Vec3 normalize(Vec3 v)
{
    const float len = length(v);
    if (len < 1e-6f)
        return {0.0f, 0.0f, 1.0f};
    const float inv = 1.0f / len;
    return {v.x * inv, v.y * inv, v.z * inv};
}

// Column-major 4x4 matrix matching OpenGL conventions: m[col * 4 + row].
struct Mat4
{
    float m[16] = {
        1, 0, 0, 0,
        0, 1, 0, 0,
        0, 0, 1, 0,
        0, 0, 0, 1,
    };

    static Mat4 identity() { return Mat4{}; }

    static Mat4 translation(Vec3 t)
    {
        Mat4 r;
        r.m[12] = t.x;
        r.m[13] = t.y;
        r.m[14] = t.z;
        return r;
    }

    static Mat4 scaling(Vec3 s)
    {
        Mat4 r;
        r.m[0] = s.x;
        r.m[5] = s.y;
        r.m[10] = s.z;
        return r;
    }

    static Mat4 scaling(float s) { return scaling({s, s, s}); }

    static Mat4 rotation_x(float a)
    {
        Mat4 r;
        const float c = std::cos(a);
        const float s = std::sin(a);
        r.m[5] = c;
        r.m[6] = s;
        r.m[9] = -s;
        r.m[10] = c;
        return r;
    }

    static Mat4 rotation_y(float a)
    {
        Mat4 r;
        const float c = std::cos(a);
        const float s = std::sin(a);
        r.m[0] = c;
        r.m[2] = -s;
        r.m[8] = s;
        r.m[10] = c;
        return r;
    }

    static Mat4 rotation_z(float a)
    {
        Mat4 r;
        const float c = std::cos(a);
        const float s = std::sin(a);
        r.m[0] = c;
        r.m[1] = s;
        r.m[4] = -s;
        r.m[5] = c;
        return r;
    }

    static Mat4 perspective(float fovy_rad, float aspect, float znear, float zfar)
    {
        Mat4 r;
        for (float &v : r.m)
            v = 0.0f;
        const float f = 1.0f / std::tan(fovy_rad * 0.5f);
        r.m[0] = f / (aspect > 1e-4f ? aspect : 1.0f);
        r.m[5] = f;
        r.m[10] = (zfar + znear) / (znear - zfar);
        r.m[11] = -1.0f;
        r.m[14] = (2.0f * zfar * znear) / (znear - zfar);
        return r;
    }

    static Mat4 look_at(Vec3 eye, Vec3 center, Vec3 up)
    {
        const Vec3 f = normalize(center - eye);
        const Vec3 s = normalize(cross(f, up));
        const Vec3 u = cross(s, f);
        Mat4 r;
        r.m[0] = s.x;  r.m[4] = s.y;  r.m[8]  = s.z;  r.m[12] = -dot(s, eye);
        r.m[1] = u.x;  r.m[5] = u.y;  r.m[9]  = u.z;  r.m[13] = -dot(u, eye);
        r.m[2] = -f.x; r.m[6] = -f.y; r.m[10] = -f.z; r.m[14] = dot(f, eye);
        r.m[3] = 0.0f; r.m[7] = 0.0f; r.m[11] = 0.0f; r.m[15] = 1.0f;
        return r;
    }
};

inline Mat4 operator*(const Mat4 &a, const Mat4 &b)
{
    Mat4 r;
    for (int col = 0; col < 4; ++col)
    {
        for (int row = 0; row < 4; ++row)
        {
            r.m[col * 4 + row] =
                a.m[0 * 4 + row] * b.m[col * 4 + 0] +
                a.m[1 * 4 + row] * b.m[col * 4 + 1] +
                a.m[2 * 4 + row] * b.m[col * 4 + 2] +
                a.m[3 * 4 + row] * b.m[col * 4 + 3];
        }
    }
    return r;
}

inline Vec3 transform_point(const Mat4 &m, Vec3 p)
{
    return {
        m.m[0] * p.x + m.m[4] * p.y + m.m[8] * p.z + m.m[12],
        m.m[1] * p.x + m.m[5] * p.y + m.m[9] * p.z + m.m[13],
        m.m[2] * p.x + m.m[6] * p.y + m.m[10] * p.z + m.m[14],
    };
}

inline Vec3 transform_dir(const Mat4 &m, Vec3 v)
{
    return normalize({
        m.m[0] * v.x + m.m[4] * v.y + m.m[8] * v.z,
        m.m[1] * v.x + m.m[5] * v.y + m.m[9] * v.z,
        m.m[2] * v.x + m.m[6] * v.y + m.m[10] * v.z,
    });
}

// Computes column-major 3x3 inverse-transpose of the upper-left 3x3 of m.
inline void compute_normal_matrix(const Mat4 &m, float out[9])
{
    const float a = m.m[0], b = m.m[4], c = m.m[8];
    const float d = m.m[1], e = m.m[5], f = m.m[9];
    const float g = m.m[2], h = m.m[6], i = m.m[10];

    const float c00 = e * i - f * h;
    const float c01 = -(d * i - f * g);
    const float c02 = d * h - e * g;
    const float c10 = -(b * i - c * h);
    const float c11 = a * i - c * g;
    const float c12 = -(a * h - b * g);
    const float c20 = b * f - c * e;
    const float c21 = -(a * f - c * d);
    const float c22 = a * e - b * d;

    const float det = a * c00 + b * c01 + c * c02;
    const float inv = (std::fabs(det) > 1e-8f) ? (1.0f / det) : 1.0f;

    // Cofactor matrix stored in column-major order IS transpose(adjugate) = transpose(inverse)*det
    out[0] = c00 * inv; out[3] = c01 * inv; out[6] = c02 * inv;
    out[1] = c10 * inv; out[4] = c11 * inv; out[7] = c12 * inv;
    out[2] = c20 * inv; out[5] = c21 * inv; out[8] = c22 * inv;
}

} // namespace graphix
