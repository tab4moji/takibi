#pragma once
// 空気・炎・煙の 2D 流体。1 セル = 1 ピクセル、y は上向き(j=0 が地面)。
// 格子は幅 16 の倍数 x 高さ 8 の倍数に切り上げ、8 セル単位・16x8 タイル単位で処理する(端数処理なし)。
// 温度 T は外気からの差 (℃)。F=可燃ガス O=酸素 S=煤 K=白煙・蒸気 B=燃焼速度
#ifdef __SSE4_1__
#include <immintrin.h>
#endif
#include "swar.hpp"
#include "util.hpp"

struct Fluid {
    int W = 0, H = 0;
    std::vector<float> u, v, T, F, O, S, K, B, p, dv, src, curl, drag, du, dvv;
    std::vector<uint8_t> solid;
    std::vector<float> t0, t1, t2, t3, t4, t5, t6;
    std::vector<uint64_t> wUV, wTFO, wSK;  // SWAR 用のパック済みワード
    struct alignas(16) Word { int16_t l[8]; };
    std::vector<Word> pk;                  // 1 セル = u v T F 1-O S K 0 の 16bit x 8 レーン
    std::vector<float> pc[2], dc[2];       // 圧力と発散を市松の色ごとに詰めた配列(周囲に番兵 1 列/行)
    std::vector<int> ground;               // 列ごとの固体の高さ
    std::vector<uint8_t> quiet;            // 何も起きていないタイル
    std::vector<float> noise;
    int PS = 0;
    static constexpr int TW = 16, TH = 8;

    void resize(int w, int h) {  // w は 16 の倍数, h は 8 の倍数
        W = w; H = h;
        size_t n = size_t(w) * h;
        for (auto* a : {&u, &v, &T, &F, &S, &K, &B, &p, &dv, &src, &curl, &drag, &du, &dvv,
                        &t0, &t1, &t2, &t3, &t4, &t5, &t6})
            a->assign(n, 0.f);
        O.assign(n, 1.f);
        solid.assign(n, 0);
        for (auto* a : {&wUV, &wTFO, &wSK}) a->assign(n, 0);
        pk.assign(n, {});
        PS = w / 2 + 8;
        for (int c : {0, 1}) { pc[c].assign(size_t(PS) * (h + 2), 0.f); dc[c] = pc[c]; }
        ground.assign(w, 0);
        quiet.assign(size_t(w / TW) * (h / TH), 0);
        if (noise.empty()) {
            Rng g;
            for (int i = 0; i < 8192; i++) noise.push_back(g.r(-1, 1));
        }
    }
    int id(int i, int j) const { return j * W + i; }
    bool in(int i, int j) const { return i >= 0 && j >= 0 && i < W && j < H; }

    // --- 圧力 (赤黒 SOR) ---
    // 色 c の行 j には i = 2m + ((j+c)&1) のセルだけが m 順に並ぶ。隣はすべて反対色なので、
    // 分岐もマスクもなしに 8 セルずつ更新できる。固体は「真上の圧力を写す」番兵として扱う。
    float* prow(int c, int j) { return pc[c].data() + size_t(j + 1) * PS + 1; }
    void ghosts(int c) {
        std::memcpy(prow(c, -1), prow(c ^ 1, 0), sizeof(float) * (W / 2));  // 地面 (勾配 0)
        for (int i = 0; i < W; i++)
            for (int j = ground[i] - 1; j >= 0; j--)
                if (((i + j) & 1) == c) {
                    // (i,j) の色が c。真上は反対色なのでそのまま写す
                    prow(c, j)[i >> 1] = prow(c ^ 1, j + 1)[i >> 1];
                }
    }
    void sor(float omega, int iters) {
        const int M = W / 2;
        for (int it = 0; it < iters; it++)
            for (int c = 0; c < 2; c++) {
                ghosts(c ^ 1);
                for (int j = 0; j < H; j++) {
                    float* __restrict q = prow(c, j);
                    const float* o = prow(c ^ 1, j);
                    const float* side = ((j + c) & 1) ? o + 1 : o - 1;
                    const float* up = prow(c ^ 1, j + 1);
                    const float* dn = prow(c ^ 1, j - 1);
                    const float* d = dc[c].data() + size_t(j + 1) * PS + 1;
                    for (int b = 0; b < M; b += 8)
                        for (int m = b; m < b + 8; m++)
                            q[m] += omega * ((o[m] + side[m] + up[m] + dn[m] - d[m]) * 0.25f - q[m]);
                }
            }
        ghosts(0); ghosts(1);
    }
    void sorRef(float omega, int iters) {  // 比較用: 普通の並びのまま
        auto g = [&](int c) {
            for (int i = 0; i < W; i++)
                for (int j = ground[i] - 1; j >= 0; j--)
                    if (((i + j) & 1) == c) p[id(i, j)] = p[id(i, j) + W];
        };
        for (int it = 0; it < iters; it++)
            for (int c = 0; c < 2; c++) {
                g(c ^ 1);
                for (int j = 0; j < H; j++)
                    for (int i = (j + c) & 1; i < W; i += 2) {
                        int k = id(i, j);
                        float r = i + 1 < W ? p[k + 1] : 0, l = i > 0 ? p[k - 1] : 0;
                        float t = j + 1 < H ? p[k + W] : 0, b = j > 0 ? p[k - W] : p[k];
                        p[k] += omega * ((r + l + t + b - dv[k]) * 0.25f - p[k]);
                    }
            }
    }
    void splitDiv() {
        for (int j = 0; j < H; j++) {
            int s = j & 1;  // 色 0 の先頭列
            const float* d = &dv[size_t(j) * W];
            float *a = &dc[0][size_t(j + 1) * PS + 1], *b = &dc[1][size_t(j + 1) * PS + 1];
            for (int m = 0; m < W / 2; m++) { a[m] = d[2 * m + s]; b[m] = d[2 * m + 1 - s]; }
        }
    }
    void joinP() {
        for (int j = 0; j < H; j++) {
            int s = j & 1;
            float* d = &p[size_t(j) * W];
            const float *a = prow(0, j), *b = prow(1, j);
            for (int m = 0; m < W / 2; m++) { d[2 * m + s] = a[m]; d[2 * m + 1 - s] = b[m]; }
        }
    }
    void project(float omega, int iters) {
        for (int i = 0; i < W; i++) {
            int g = 0;
            while (g < H && solid[id(i, g)]) { u[id(i, g)] = v[id(i, g)] = 0; g++; }
            ground[i] = g;
        }
        for (int j = 0; j < H; j++) {
            const float *a = &u[size_t(j) * W], *vv = &v[size_t(j) * W], *sr = &src[size_t(j) * W];
            const float *t = j + 1 < H ? vv + W : vv, *b = j ? vv - W : nullptr;
            float* d = &dv[size_t(j) * W];
            for (int i = 1; i < W - 1; i++) d[i] = 0.5f * (a[i + 1] - a[i - 1] + t[i] - (b ? b[i] : -vv[i])) - sr[i];
            d[0] = 0.5f * (a[1] - a[0] + t[0] - (b ? b[0] : -vv[0])) - sr[0];
            d[W - 1] = 0.5f * (a[W - 1] - a[W - 2] + t[W - 1] - (b ? b[W - 1] : -vv[W - 1])) - sr[W - 1];
        }
        splitDiv();
        sor(omega, iters);
        joinP();
        for (int j = 0; j < H; j++) {
            float *a = &u[size_t(j) * W], *vv = &v[size_t(j) * W];
            const float* q = &p[size_t(j) * W];
            const float *b = j ? q - W : q;
            for (int i = 1; i < W - 1; i++) a[i] -= 0.5f * (q[i + 1] - q[i - 1]);
            a[0] -= 0.5f * q[1];
            a[W - 1] += 0.5f * q[W - 2];
            if (j + 1 < H) for (int i = 0; i < W; i++) vv[i] -= 0.5f * (q[i + W] - b[i]);
            else for (int i = 0; i < W; i++) vv[i] += 0.5f * b[i];
        }
        for (int i = 0; i < W; i++)
            for (int j = 0; j < ground[i]; j++) u[id(i, j)] = v[id(i, j)] = 0;
    }

    // --- 移流 (semi-Lagrangian) ---
    // 場ごとに配列を分けると、出発点の 4 近傍 x 7 場ぶんの gather が要る。
    // 1 セルの全場を 1 ワードに詰めれば、4 ロードだけで全場をまとめて補間できる。
    //   advect128:  16bit x 8 レーンを 128bit に詰める (SSE4.1 以上。通常はこれ)
    //   advectSwar: 64bit 整数 3 本に詰める (比較用。実測では float 版より遅かった)
    static constexpr float UVB = 512.f, UVS = 1024.f;             // ±512px/s, 1/1024 刻み
    static constexpr float TS = 8191.f / 1600.f, FS = 8191.f / 4.f, OS = 8191.f / 1.25f;
    static constexpr float SKS = 1048575.f / 8.f;
    void advect(float dt) {
#ifdef __SSE4_1__
        advect128(dt);
#else
        advectRef(dt);
#endif
    }
#ifdef __SSE4_1__
    static void transpose8(__m128i* r) {  // 8x8 の 16bit 転置
        __m128i a[8], b[8];
        for (int i = 0; i < 4; i++) {
            a[2 * i] = _mm_unpacklo_epi16(r[2 * i], r[2 * i + 1]);
            a[2 * i + 1] = _mm_unpackhi_epi16(r[2 * i], r[2 * i + 1]);
        }
        for (int i : {0, 4}) {
            b[i] = _mm_unpacklo_epi32(a[i], a[i + 2]);
            b[i + 1] = _mm_unpackhi_epi32(a[i], a[i + 2]);
            b[i + 2] = _mm_unpacklo_epi32(a[i + 1], a[i + 3]);
            b[i + 3] = _mm_unpackhi_epi32(a[i + 1], a[i + 3]);
        }
        for (int i = 0; i < 4; i++) {
            r[2 * i] = _mm_unpacklo_epi64(b[i], b[i + 4]);
            r[2 * i + 1] = _mm_unpackhi_epi64(b[i], b[i + 4]);
        }
    }
    // wab, wcd: 重みの組 (合計 2^14)。丸めは u v だけ四捨五入、他は切り捨て
    static __m128i lerpWord(const Word* pk, int W, int q, int wab, int wcd) {
        auto ld = [&](int k) { return _mm_load_si128(reinterpret_cast<const __m128i*>(pk + k)); };
        __m128i a = ld(q), b = ld(q + 1), c = ld(q + W), d = ld(q + W + 1);
        __m128i x = _mm_set1_epi32(wab), y = _mm_set1_epi32(wcd);
        __m128i lo = _mm_add_epi32(_mm_madd_epi16(_mm_unpacklo_epi16(a, b), x), _mm_madd_epi16(_mm_unpacklo_epi16(c, d), y));
        __m128i hi = _mm_add_epi32(_mm_madd_epi16(_mm_unpackhi_epi16(a, b), x), _mm_madd_epi16(_mm_unpackhi_epi16(c, d), y));
        lo = _mm_add_epi32(lo, _mm_setr_epi32(8192, 8192, 0, 0));
        return _mm_packs_epi32(_mm_srai_epi32(lo, 14), _mm_srai_epi32(hi, 14));
    }
#if defined(__AVX2__) && defined(__FMA__)
    // u と v だけを 8 セル分。16bit x 2 を 1 レーンに詰めたまま集めるので gather は 4 回で済む
    static __m256i lerpUV8(const Word* pk, int W, const int* q, const int* ab, const int* cd) {
        auto ld = [](const int* a) { return _mm256_load_si256(reinterpret_cast<const __m256i*>(a)); };
        const int* base = reinterpret_cast<const int*>(pk);
        __m256i i = _mm256_slli_epi32(ld(q), 1), x = ld(ab), y = ld(cd), r = _mm256_set1_epi32(8192);
        __m256i a = _mm256_i32gather_epi32(base, i, 8), b = _mm256_i32gather_epi32(base + 4, i, 8);
        __m256i c = _mm256_i32gather_epi32(base + 4 * W, i, 8), d = _mm256_i32gather_epi32(base + 4 * W + 4, i, 8);
        auto lo = [](__m256i p, __m256i s) { return _mm256_blend_epi16(p, _mm256_slli_epi32(s, 16), 0xAA); };
        auto hi = [](__m256i p, __m256i s) { return _mm256_blend_epi16(_mm256_srli_epi32(p, 16), s, 0xAA); };
        __m256i u = _mm256_add_epi32(_mm256_madd_epi16(lo(a, b), x), _mm256_madd_epi16(lo(c, d), y));
        __m256i v = _mm256_add_epi32(_mm256_madd_epi16(hi(a, b), x), _mm256_madd_epi16(hi(c, d), y));
        u = _mm256_srai_epi32(_mm256_add_epi32(u, r), 14);
        v = _mm256_srai_epi32(_mm256_add_epi32(v, r), 14);
        return _mm256_blend_epi16(u, _mm256_slli_epi32(v, 16), 0xAA);
    }
    // 2 セル x 8 場を同時に
    static __m256i lerpWord2(const Word* pk, int W, int q0, int q1, int ab0, int ab1, int cd0, int cd1) {
        auto ld = [&](int k0, int k1) {
            return _mm256_inserti128_si256(_mm256_castsi128_si256(_mm_load_si128(reinterpret_cast<const __m128i*>(pk + k0))),
                                           _mm_load_si128(reinterpret_cast<const __m128i*>(pk + k1)), 1);
        };
        auto w2 = [](int a, int b) { return _mm256_inserti128_si256(_mm256_castsi128_si256(_mm_set1_epi32(a)), _mm_set1_epi32(b), 1); };
        __m256i a = ld(q0, q1), b = ld(q0 + 1, q1 + 1), c = ld(q0 + W, q1 + W), d = ld(q0 + W + 1, q1 + W + 1);
        __m256i x = w2(ab0, ab1), y = w2(cd0, cd1);
        __m256i lo = _mm256_add_epi32(_mm256_madd_epi16(_mm256_unpacklo_epi16(a, b), x), _mm256_madd_epi16(_mm256_unpacklo_epi16(c, d), y));
        __m256i hi = _mm256_add_epi32(_mm256_madd_epi16(_mm256_unpackhi_epi16(a, b), x), _mm256_madd_epi16(_mm256_unpackhi_epi16(c, d), y));
        lo = _mm256_add_epi32(lo, _mm256_setr_epi32(8192, 8192, 0, 0, 8192, 8192, 0, 0));
        return _mm256_packs_epi32(_mm256_srai_epi32(lo, 14), _mm256_srai_epi32(hi, 14));
    }
#endif
    void advect128(float dt) {
        static constexpr float VS = 32767.f / 512.f;
        static constexpr float SC[8] = {VS, VS, 32767.f / 1600.f, 32767.f / 4.f, 32767.f, 32767.f / 8.f, 32767.f / 8.f, 0};
        // メンバーを直接触ると別名の可能性でベクトル化が止まるので、すべて局所変数に写す
        const int W = this->W, H = this->H, n = W * H;
        Word* const pk = this->pk.data();
        const float *const U = u.data(), *const V = v.data();
        const float* f[7] = {u.data(), v.data(), T.data(), F.data(), O.data(), S.data(), K.data()};
        float* o[7] = {t0.data(), t1.data(), t2.data(), t3.data(), t4.data(), t5.data(), t6.data()};
        for (int k = 0; k < n; k += 8) {
            alignas(16) int16_t l[8][8] = {};
            auto* r = reinterpret_cast<__m128i*>(l);
            const __m128 lim = _mm_set1_ps(32767.f), zero = _mm_setzero_ps();
            for (int m = 0; m < 7; m++) {
                const __m128 sc = _mm_set1_ps(SC[m]), lowest = m < 2 ? _mm_set1_ps(-32767.f) : zero;
                __m128 a = _mm_loadu_ps(f[m] + k), b = _mm_loadu_ps(f[m] + k + 4);
                if (m == 4) { a = _mm_sub_ps(_mm_set1_ps(1), a); b = _mm_sub_ps(_mm_set1_ps(1), b); }
                a = _mm_max_ps(lowest, _mm_min_ps(lim, _mm_mul_ps(a, sc)));
                b = _mm_max_ps(lowest, _mm_min_ps(lim, _mm_mul_ps(b, sc)));
                r[m] = _mm_packs_epi32(_mm_cvttps_epi32(a), _mm_cvttps_epi32(b));
            }
            transpose8(r);
            std::memcpy(&pk[k], r, 128);
        }
        const float hx = W - 1.001f, hy = H - 1.001f;
        const __m128i scal = _mm_setr_epi16(0, 0, -1, -1, -1, -1, -1, 0);
        alignas(32) int q[8], ab[8], cd[8];
        // 出発点 (i - s*vx, j - s*vy) の番地と重みを 8 セル分まとめて求める。
        // 端数は 7bit x 7bit なので 4 つの重みの合計は必ず 2^14
#if defined(__AVX2__) && defined(__FMA__)
        const __m256 ramp = _mm256_setr_ps(0, 1, 2, 3, 4, 5, 6, 7), zero = _mm256_setzero_ps();
        const __m256i c128 = _mm256_set1_epi32(128);
        auto prep = [&](int i, int j, float s, __m256 vx, __m256 vy) {
            __m256 X = _mm256_fnmadd_ps(_mm256_set1_ps(s), vx, _mm256_add_ps(_mm256_set1_ps(float(i)), ramp));
            __m256 Y = _mm256_fnmadd_ps(_mm256_set1_ps(s), vy, _mm256_set1_ps(float(j)));
            X = _mm256_max_ps(zero, _mm256_min_ps(_mm256_set1_ps(hx), X));
            Y = _mm256_max_ps(zero, _mm256_min_ps(_mm256_set1_ps(hy), Y));
            __m256i xi = _mm256_cvttps_epi32(X), yi = _mm256_cvttps_epi32(Y);
            __m256i fx = _mm256_cvtps_epi32(_mm256_mul_ps(_mm256_sub_ps(X, _mm256_cvtepi32_ps(xi)), _mm256_set1_ps(128)));
            __m256i fy = _mm256_cvtps_epi32(_mm256_mul_ps(_mm256_sub_ps(Y, _mm256_cvtepi32_ps(yi)), _mm256_set1_ps(128)));
            // (128-fx) | fx<<16 に fy を 16bit レーンで一括して掛ける
            __m256i wx = _mm256_or_si256(_mm256_sub_epi32(c128, fx), _mm256_slli_epi32(fx, 16));
            __m256i y2 = _mm256_or_si256(fy, _mm256_slli_epi32(fy, 16)), y1 = _mm256_sub_epi16(_mm256_set1_epi16(128), y2);
            auto st = [](int* o, __m256i r) { _mm256_store_si256(reinterpret_cast<__m256i*>(o), r); };
            st(q, _mm256_add_epi32(_mm256_mullo_epi32(yi, _mm256_set1_epi32(W)), xi));
            st(ab, _mm256_mullo_epi16(wx, y1));
            st(cd, _mm256_mullo_epi16(wx, y2));
        };
#else
        auto prep = [&, W](int i, int j, float s, const float* vx, const float* vy) {
            for (int e = 0; e < 8; e++) {
                float x = clampf(float(i + e) - s * vx[e], 0, hx), y = clampf(float(j) - s * vy[e], 0, hy);
                int xi = int(x), yi = int(y);
                int fx = int((x - xi) * 128.f + .5f), fy = int((y - yi) * 128.f + .5f);
                q[e] = yi * W + xi;
                ab[e] = (128 - fx) * (128 - fy) | (fx * (128 - fy)) << 16;
                cd[e] = (128 - fx) * fy | (fx * fy) << 16;
            }
        };
#endif
        for (int tj = 0; tj < H; tj += TH)
            for (int ti = 0; ti < W; ti += TW) {
                __m128i any = _mm_setzero_si128();
                for (int j = tj; j < tj + TH; j++)
                    for (int i = ti; i < ti + TW; i += 8) {
                        const int k = j * W + i;
#if defined(__AVX2__) && defined(__FMA__)
                        prep(i, j, 0.5f * dt, _mm256_loadu_ps(U + k), _mm256_loadu_ps(V + k));
                        __m256i mid = lerpUV8(pk, W, q, ab, cd);
                        prep(i, j, dt / VS, _mm256_cvtepi32_ps(_mm256_srai_epi32(_mm256_slli_epi32(mid, 16), 16)),
                             _mm256_cvtepi32_ps(_mm256_srai_epi32(mid, 16)));
#else
                        prep(i, j, 0.5f * dt, U + k, V + k);
                        float mu[8], mv[8];
                        for (int e = 0; e < 8; e++) {
                            int16_t m[2];
                            _mm_storeu_si32(m, lerpWord(pk, W, q[e], ab[e], cd[e]));
                            mu[e] = m[0]; mv[e] = m[1];
                        }
                        prep(i, j, dt / VS, mu, mv);
#endif
                        __m128i r[8];
#if defined(__AVX2__) && defined(__FMA__)
                        for (int e = 0; e < 8; e += 2) {
                            __m256i z = lerpWord2(pk, W, q[e], q[e + 1], ab[e], ab[e + 1], cd[e], cd[e + 1]);
                            r[e] = _mm256_castsi256_si128(z);
                            r[e + 1] = _mm256_extracti128_si256(z, 1);
                        }
#else
                        for (int e = 0; e < 8; e++) r[e] = lerpWord(pk, W, q[e], ab[e], cd[e]);
#endif
                        for (int e = 0; e < 8; e++) any = _mm_or_si128(any, r[e]);  // 全場を一度に「空か」調べる
                        transpose8(r);
                        for (int m = 0; m < 7; m++) {
                            const __m128 s = _mm_set1_ps(m == 4 ? -1 / SC[4] : 1 / SC[m]), b = _mm_set1_ps(m == 4 ? 1.f : 0.f);
                            _mm_storeu_ps(o[m] + k, _mm_add_ps(b, _mm_mul_ps(s, _mm_cvtepi32_ps(_mm_cvtepi16_epi32(r[m])))));
                            _mm_storeu_ps(o[m] + k + 4, _mm_add_ps(b, _mm_mul_ps(s, _mm_cvtepi32_ps(_mm_cvtepi16_epi32(_mm_srli_si128(r[m], 8))))));
                        }
                    }
                quiet[(tj / TH) * (W / TW) + ti / TW] = _mm_testz_si128(any, scal);
            }
        swapFields();
    }
#endif
    void advectSwar(float dt) {
        std::fill(quiet.begin(), quiet.end(), 0);
        int n = W * H;
        for (int k = 0; k < n; k++) {
            auto q = [](float x, float hi) { return uint64_t(uint32_t(int32_t(clampf(x, 0, hi)))); };
            wUV[k] = q((u[k] + UVB) * UVS + .5f, 1048575.f) | q((v[k] + UVB) * UVS + .5f, 1048575.f) << 32;
            wTFO[k] = q(T[k] * TS, 8191.f) | q(F[k] * FS, 8191.f) << 21 | q(O[k] * OS + .5f, 8191.f) << 42;
            wSK[k] = q(S[k] * SKS, 1048575.f) | q(K[k] * SKS, 1048575.f) << 32;
        }
        const float hx = W - 1.001f, hy = H - 1.001f;
        auto uv = [&](float x, float y, float& ou, float& ov) {
            int x0 = int(x), y0 = int(y), q = y0 * W + x0;
            uint64_t r = swar::lerp2(wUV[q], wUV[q + 1], wUV[q + W], wUV[q + W + 1],
                                     swar::weights(x - x0, y - y0));
            ou = int32_t(uint32_t(r)) * (1 / UVS) - UVB;
            ov = int32_t(r >> 32) * (1 / UVS) - UVB;
        };
        for (int j = 0; j < H; j++)
            for (int i = 0; i < W; i++) {
                int k = id(i, j);
                float a, b;
                uv(clampf(i - 0.5f * dt * u[k], 0, hx), clampf(j - 0.5f * dt * v[k], 0, hy), a, b);
                float x = clampf(i - dt * a, 0, hx), y = clampf(j - dt * b, 0, hy);
                int x0 = int(x), y0 = int(y), q = y0 * W + x0;
                auto w = swar::weights(x - x0, y - y0);
                uint64_t r = swar::lerp2(wUV[q], wUV[q + 1], wUV[q + W], wUV[q + W + 1], w);
                uint64_t s = swar::lerp3(wTFO[q], wTFO[q + 1], wTFO[q + W], wTFO[q + W + 1], w, 128ull << 42);
                uint64_t z = swar::lerp2(wSK[q], wSK[q + 1], wSK[q + W], wSK[q + W + 1], w);
                t0[k] = int32_t(uint32_t(r)) * (1 / UVS) - UVB;
                t1[k] = int32_t(r >> 32) * (1 / UVS) - UVB;
                t2[k] = int32_t(s & 0x1FFF) * (1 / TS);
                t3[k] = int32_t(s >> 21 & 0x1FFF) * (1 / FS);
                t4[k] = int32_t(s >> 42) * (1 / OS);
                t5[k] = int32_t(uint32_t(z)) * (1 / SKS);
                t6[k] = int32_t(z >> 32) * (1 / SKS);
            }
        swapFields();
    }
    void swapFields() {
        u.swap(t0); v.swap(t1); T.swap(t2); F.swap(t3); O.swap(t4); S.swap(t5); K.swap(t6);
    }
    void advectRef(float dt) {
        std::fill(quiet.begin(), quiet.end(), 0);
        for (int j = 0; j < H; j++)
            for (int i = 0; i < W; i++) {
                int k = id(i, j);
                float mx = clampf(i - 0.5f * dt * u[k], 0, W - 1.001f);
                float my = clampf(j - 0.5f * dt * v[k], 0, H - 1.001f);
                float x = clampf(i - dt * sample(u, mx, my), 0, W - 1.001f);
                float y = clampf(j - dt * sample(v, mx, my), 0, H - 1.001f);
                int x0 = int(x), y0 = int(y);
                float fx = x - x0, fy = y - y0;
                int q = id(x0, y0);
                float a = (1 - fx) * (1 - fy), b = fx * (1 - fy), c = (1 - fx) * fy, d = fx * fy;
                auto s = [&](const std::vector<float>& f) {
                    return a * f[q] + b * f[q + 1] + c * f[q + W] + d * f[q + W + 1];
                };
                t0[k] = s(u); t1[k] = s(v); t2[k] = s(T); t3[k] = s(F);
                t4[k] = s(O); t5[k] = s(S); t6[k] = s(K);
            }
        swapFields();
    }

    void step(float dt, float wind, Rng& rng) {
        const float dragA = 1 - std::exp(-9.f * dt);
        // --- 外力: 浮力・風・薪による抵抗 ---
        for (int j = 0; j < H; j++) {
            const float *n1 = &noise[rng.next() % (8192 - W)], *n2 = &noise[rng.next() % (8192 - W)];
            float wy = wind * (0.35f + 0.65f * smooth(0, 40, float(j)));
            for (int i = 0; i < W; i++) {
                int k = id(i, j);
                v[k] += dt * (190.f * T[k] / (T[k] + 330.f) + 14.f * std::min(K[k], 1.5f));
                float edge = (i < 3 || i > W - 4) ? 6.f : 0.35f;
                u[k] += (wy - u[k]) * std::min(1.f, edge * dt);
                v[k] -= v[k] * 0.25f * dt;
                float hot = T[k] > 150 ? 1.f : 0.f;  // 細かな乱れ
                u[k] += n1[i] * 5.f * hot;
                v[k] += n2[i] * 3.f * hot;
                float a = dragA * drag[k];
                u[k] += (du[k] - u[k]) * a;
                v[k] += (dvv[k] - v[k]) * a;
            }
        }
        // --- 渦度強化 ---
        for (int j = 1; j < H - 1; j++)
            for (int i = 1; i < W - 1; i++) {
                int k = id(i, j);
                curl[k] = 0.5f * (v[k + 1] - v[k - 1] - u[k + W] + u[k - W]);
            }
        for (int j = 2; j < H - 2; j++)
            for (int i = 2; i < W - 2; i++) {
                int k = id(i, j);
                float gx = 0.5f * (std::fabs(curl[k + 1]) - std::fabs(curl[k - 1]));
                float gy = 0.5f * (std::fabs(curl[k + W]) - std::fabs(curl[k - W]));
                float l = std::sqrt(gx * gx + gy * gy) + 1e-3f;
                float e = 5.5f * dt;
                u[k] += e * gy / l * curl[k];
                v[k] -= e * gx / l * curl[k];
            }
        project(1.75f, 26);

        advect(dt);
        for (int j = 0; j < H; j++)
            for (int i : {0, W - 1}) {
                int k = id(i, j);
                T[k] = F[k] = S[k] = K[k] = 0;
                O[k] = 1;
            }

        // --- 気相燃焼 ---
        for (int tj = 0; tj < H; tj += TH)
            for (int ti = 0; ti < W; ti += TW) {
                bool q = quiet[(tj / TH) * (W / TW) + ti / TW];
                for (int j = tj; j < tj + TH; j++) {
                    int k = id(ti, j);
                    if (q) {
                        std::memset(&B[k], 0, sizeof(float) * TW);
                        std::memset(&src[k], 0, sizeof(float) * TW);
                    } else react(k, dt);
                }
            }
    }
    void react(const int k0, const float dt) {  // 16 セル分
        auto at = [&](std::vector<float>& a) { return a.data() + k0; };
        float *__restrict T = at(this->T), *__restrict F = at(this->F), *__restrict O = at(this->O);
        float *__restrict S = at(this->S), *__restrict K = at(this->K), *__restrict B = at(this->B), *__restrict src = at(this->src);
        for (int k = 0; k < TW; k++) {
            float ign = smooth(260, 460, T[k]);
            float b = std::min(F[k], O[k]) * ign * std::min(1.f, 9.f * dt);
            F[k] -= b;
            O[k] -= b;
            T[k] += 1500.f * b;
            S[k] += 0.55f * b;
            B[k] = lerp(B[k], b / dt, 0.6f);
            src[k] = std::min(0.35f * b / dt, 2.f);
            float h = T[k] / 1100.f;
            T[k] -= T[k] * std::min(0.5f, (1.1f + 2.9f * h * h * h) * dt);
            T[k] = clampf(T[k], 0, 1500);
            S[k] -= S[k] * std::min(1.f, (0.28f + 3.2f * O[k] * smooth(550, 850, T[k])) * dt);
            // 冷えた可燃ガスはタール分が凝縮して白煙になる
            float c = F[k] * (1 - smooth(150, 380, T[k])) * std::min(1.f, 1.6f * dt);
            F[k] -= c;
            K[k] += 0.8f * c;
            K[k] -= K[k] * 0.33f * dt;
            F[k] -= F[k] * 0.1f * dt;
            O[k] += (1 - O[k]) * std::min(1.f, 1.6f * dt);  // 奥行き方向からの空気の巻き込み
        }
    }
    float sample(const std::vector<float>& f, float x, float y) const {
        x = clampf(x, 0, W - 1.001f);
        y = clampf(y, 0, H - 1.001f);
        int x0 = int(x), y0 = int(y);
        float fx = x - x0, fy = y - y0;
        int q = id(x0, y0);
        return lerp(lerp(f[q], f[q + 1], fx), lerp(f[q + W], f[q + W + 1], fx), fy);
    }
};
