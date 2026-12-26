#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

struct V2 {
    float x = 0, y = 0;
    V2 operator+(V2 o) const { return {x + o.x, y + o.y}; }
    V2 operator-(V2 o) const { return {x - o.x, y - o.y}; }
    V2 operator*(float s) const { return {x * s, y * s}; }
    V2& operator+=(V2 o) { x += o.x; y += o.y; return *this; }
    V2& operator-=(V2 o) { x -= o.x; y -= o.y; return *this; }
};
inline float dot(V2 a, V2 b) { return a.x * b.x + a.y * b.y; }
inline float cross(V2 a, V2 b) { return a.x * b.y - a.y * b.x; }
inline V2 perp(V2 a) { return {-a.y, a.x}; }  // cross(1, a)
inline float len(V2 a) { return std::sqrt(dot(a, a)); }

struct RGB {
    float r = 0, g = 0, b = 0;
    RGB operator+(RGB o) const { return {r + o.r, g + o.g, b + o.b}; }
    RGB operator*(float s) const { return {r * s, g * s, b * s}; }
    RGB operator*(RGB o) const { return {r * o.r, g * o.g, b * o.b}; }
    RGB& operator+=(RGB o) { r += o.r; g += o.g; b += o.b; return *this; }
};
inline float clampf(float x, float a, float b) { return x < a ? a : (x > b ? b : x); }
inline float lerp(float a, float b, float t) { return a + (b - a) * t; }
inline RGB mix(RGB a, RGB b, float t) { return a * (1 - t) + b * t; }
inline float smooth(float a, float b, float x) {
    float t = clampf((x - a) / (b - a), 0, 1);
    return t * t * (3 - 2 * t);
}

struct Rng {
    uint32_t s = 2463534242u;
    uint32_t next() { s ^= s << 13; s ^= s >> 17; s ^= s << 5; return s; }
    float f() { return (next() >> 8) * (1.0f / 16777216.0f); }
    float r(float a, float b) { return a + (b - a) * f(); }
    int i(int a, int b) { return a + int(next() % uint32_t(b - a + 1)); }
};

inline float hash2(int x, int y) {
    uint32_t h = uint32_t(x) * 374761393u + uint32_t(y) * 668265263u;
    h = (h ^ (h >> 13)) * 1274126177u;
    return ((h ^ (h >> 16)) & 0xffffff) * (1.0f / 16777216.0f);
}
inline float noise2(float x, float y) {
    int ix = int(std::floor(x)), iy = int(std::floor(y));
    float fx = x - ix, fy = y - iy;
    fx = fx * fx * (3 - 2 * fx);
    fy = fy * fy * (3 - 2 * fy);
    return lerp(lerp(hash2(ix, iy), hash2(ix + 1, iy), fx),
                lerp(hash2(ix, iy + 1), hash2(ix + 1, iy + 1), fx), fy);
}
