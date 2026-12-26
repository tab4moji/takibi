#pragma once
// ソフトウェアパックド SIMD (SWAR)。
// 汎用 64bit レジスタに複数レーンを詰め、1 回の整数演算で全レーンを同時に処理する。
//
//  P2: 2 レーン x 32bit  (値 20bit x 重み 12bit)
//  P3: 3 レーン x 21bit  (値 13bit x 重み  8bit)
//
// 双線形補間の重みは整数で合計がぴったり 2^n になるように作る。すると
// 「Σ 重み*値」がレーン幅を超えないので、隣のレーンへ桁があふれない。
// 同じ理由で、符号付きの値は下駄 (バイアス) を履かせておけばそのまま補間できる。
#include <cstdint>
#include <cstring>

namespace swar {

inline constexpr uint64_t P2_MASK = 0x000FFFFF'000FFFFFull;
inline constexpr uint64_t P2_HALF = 0x00000800'00000800ull;
inline constexpr uint64_t P3_MASK = 0x1FFFull | 0x1FFFull << 21 | 0x1FFFull << 42;

struct Weights { uint32_t a, b, c, d; };  // 合計 4096

inline Weights weights(float fx, float fy) {
    uint32_t x = uint32_t(fx * 4096.f + .5f), y = uint32_t(fy * 4096.f + .5f);
    uint32_t d = (x * y + 2048) >> 12;
    return {4096 - x - y + d, x - d, y - d, d};
}
inline uint64_t lerp2(uint64_t p, uint64_t q, uint64_t r, uint64_t s, Weights w) {
    return ((p * w.a + q * w.b + r * w.c + s * w.d + P2_HALF) >> 12) & P2_MASK;
}
// round: レーンごとの丸め。0 なら切り捨て (減衰する量が最下位ビットで止まるのを防ぐ)
inline uint64_t lerp3(uint64_t p, uint64_t q, uint64_t r, uint64_t s, Weights w, uint64_t round) {
    uint64_t b = w.b >> 4, c = w.c >> 4, d = w.d >> 4, a = 256 - b - c - d;
    return ((p * a + q * b + r * c + s * d + round) >> 8) & P3_MASK;
}

// 8bit x 8 レーン: どこかのレーンで |a-b| > tol なら非 0 (tol < 128)
// 偶数・奇数バイトを 16bit レーンに広げ、+256 の下駄を履かせて引く。
inline uint64_t anyDiffOver(uint64_t a, uint64_t b, uint32_t tol) {
    constexpr uint64_t E = 0x00FF00FF00FF00FFull, ONE = 0x0001000100010001ull;
    auto half = [&](uint64_t x, uint64_t y) {
        uint64_t d = (x | ONE * 0x100) - y;             // 256 + (x-y)
        uint64_t t = d + ONE * (0x8000 - 0x100 + tol);  // x-y+tol  <0 なら最上位が落ちる
        uint64_t u = d + ONE * (0x7FFF - 0x100 - tol);  // x-y-tol >0 なら最上位が立つ
        return (~t | u) & (ONE * 0x8000);
    };
    return half(a & E, b & E) | half((a >> 8) & E, (b >> 8) & E);
}

// 0..255 の 10 進文字列 + ';' を 4 バイトにまとめた表。1 回のストアで書ける
struct Dec {
    uint32_t s[256];
    uint8_t n[256];
    constexpr Dec() : s(), n() {
        for (int i = 0; i < 256; i++) {
            uint32_t v = 0;
            int k = 0;
            auto put = [&](int ch) { v |= uint32_t(ch) << (8 * k++); };
            if (i >= 100) put('0' + i / 100);
            if (i >= 10) put('0' + i / 10 % 10);
            put('0' + i % 10);
            put(';');
            s[i] = v;
            n[i] = uint8_t(k);
        }
    }
};
inline constexpr Dec DEC{};
inline char* putDec(char* o, unsigned v) {
    std::memcpy(o, &DEC.s[v], 4);
    return o + DEC.n[v];
}
}  // namespace swar
