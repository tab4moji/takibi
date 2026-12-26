#pragma once
// 薪 1 本 = 剛体 + 1px 単位の燃焼セル。
#include <string>
#include "util.hpp"

struct Cell {
    bool alive = false;
    float T = 15;      // ℃
    float water = 0;   // 水分
    float vol = 0;     // 揮発分(熱分解でガスになる木質)
    float chr = 0;     // 炭
    float ash = 0;     // 表面の灰
    float solid() const { return vol + chr; }
};

struct Species {
    RGB bark, wood;
    float dens, pop;
};
inline const Species SPECIES[] = {  // ナラ, シラカバ, マツ, スギ (名前は lang.hpp)
    {{.21f, .125f, .07f}, {.50f, .32f, .17f}, 1.15f, 0.6f},
    {{.60f, .55f, .47f}, {.62f, .45f, .27f}, 0.95f, 0.5f},
    {{.30f, .145f, .075f}, {.62f, .42f, .20f}, 0.90f, 2.0f},
    {{.33f, .16f, .10f}, {.60f, .33f, .20f}, 0.75f, 1.6f},
};

struct Log {
    int id = 0, L = 0, N = 0;  // N = 太さ方向のセル数
    int sp = 0, off = 0, seed = 0;
    bool stick = false;
    std::vector<Cell> c;
    std::vector<float> lo, hi;     // 列ごとの輪郭 (lo>=hi なら空)
    std::vector<float> clo, chi;   // 衝突用にならした輪郭(穴やギザギザで他の薪と噛み合わないように)
    std::vector<float> gas, vent;  // 列ごとの内部ガスと割れ目の通りやすさ
    int first = 0, last = -1;
    std::vector<V2> pts;           // 衝突判定に使う輪郭点(重心基準)
    V2 pos, vel, com;
    float ang = 0, w = 0, mass = 1, inertia = 1, cs = 1, sn = 0;
    V2 pv;             // めり込み補正専用の疑似速度(運動量に混ぜない)
    float pw = 0;
    int touch = 0;
    float impact = 0;  // 直近の衝撃
    float pyro = 0;    // 直近のガス発生量
    float m0 = 1;      // 初期の可燃質量

    Cell& at(int i, int j) { return c[j * L + i]; }
    const Cell& at(int i, int j) const { return c[j * L + i]; }
    bool alive(int i, int j) const { return i >= 0 && j >= 0 && i < L && j < N && c[j * L + i].alive; }
    V2 rot(V2 a) const { return {cs * a.x - sn * a.y, sn * a.x + cs * a.y}; }
    V2 unrot(V2 a) const { return {cs * a.x + sn * a.y, -sn * a.x + cs * a.y}; }
    V2 toWorld(V2 cell) const { return pos + rot(cell - com); }
    V2 toCell(V2 p) const { return unrot(p - pos) + com; }
    V2 velAt(V2 p) const { return vel + perp(p - pos) * w; }
    void setAng(float a) { ang = a; cs = std::cos(a); sn = std::sin(a); }

    // セルの増減に合わせて質量・重心・輪郭を作り直す
    void rebuild() {
        float m = 0;
        V2 cm;
        lo.assign(L, 0); hi.assign(L, 0);
        first = L; last = -1;
        for (int i = 0; i < L; i++) {
            int a = N, b = -1;
            for (int j = 0; j < N; j++) {
                const Cell& q = at(i, j);
                if (!q.alive) continue;
                float qm = q.solid() + q.water + 0.05f;
                m += qm;
                cm += V2{i + .5f, j + .5f} * qm;
                a = std::min(a, j);
                b = std::max(b, j);
            }
            if (b >= 0) {
                lo[i] = float(a); hi[i] = float(b + 1);
                first = std::min(first, i);
                last = i;
            }
        }
        if (last < 0) { mass = 0; pts.clear(); return; }
        cm = cm * (1 / m);
        pos += rot(cm - com);  // 重心が動いても見た目の位置は変えない
        com = cm;
        mass = m;
        float I = 0;
        for (int j = 0; j < N; j++)
            for (int i = 0; i < L; i++) {
                const Cell& q = at(i, j);
                if (!q.alive) continue;
                V2 d = V2{i + .5f, j + .5f} - com;
                I += (q.solid() + q.water + 0.05f) * (dot(d, d) + 1.f / 6);
            }
        inertia = std::max(I, 1.f);
        // 抜けた列は手前の列で埋め、前後 2 列と平均する
        std::vector<float> a = lo, b = hi;
        for (int i = first + 1; i <= last; i++)
            if (a[i] >= b[i]) { a[i] = a[i - 1]; b[i] = b[i - 1]; }
        clo = a; chi = b;
        for (int i = first; i <= last; i++) {
            float sa = 0, sb = 0;
            int n = 0;
            for (int k = std::max(first, i - 2); k <= std::min(last, i + 2); k++) { sa += a[k]; sb += b[k]; n++; }
            clo[i] = sa / n; chi[i] = sb / n;
        }
        pts.clear();
        for (int i = first; i <= last; i++) {
            if (i != first && i != last && (i & 1)) continue;
            float x = i == first ? float(i) : (i == last ? i + 1.f : i + .5f);
            pts.push_back(V2{x, clo[i]} - com);
            pts.push_back(V2{x, chi[i]} - com);
        }
        pts.push_back(V2{float(first), (clo[first] + chi[first]) / 2} - com);
        pts.push_back(V2{last + 1.f, (clo[last] + chi[last]) / 2} - com);
    }

    // 列の強度: 生木 ≒ 1/セル、炭はもろい
    float strength(int i) const {
        float s = 0;
        for (int j = 0; j < N; j++)
            if (alive(i, j)) s += at(i, j).vol * 1.35f + at(i, j).chr * 0.9f;
        return s;
    }
};

enum class Kind { Log, Stick, Green };

inline Log makeLog(Kind kind, float scale, Rng& rng, float maxLen = 1e9f) {
    Log g;
    g.stick = kind == Kind::Stick;
    float R = kind == Kind::Stick ? rng.r(1.1f, 1.7f) : rng.r(3.1f, 4.3f) * scale;
    g.L = int((kind == Kind::Stick ? rng.r(20, 30) : rng.r(34, 44)) * scale);
    g.L = std::max(6, std::min(g.L, int(maxLen)));
    g.N = int(std::ceil(R * 2)) + (g.stick ? 0 : 1);
    g.sp = rng.i(0, 3);
    g.seed = rng.i(0, 100000);
    g.c.resize(size_t(g.L) * g.N);
    g.gas.assign(g.L, 0);
    g.vent.resize(g.L);
    float ph = rng.r(0, 100);
    float wet = kind == Kind::Green ? 0.42f : (g.stick ? 0.03f : rng.r(0.07f, 0.12f));
    for (int i = 0; i < g.L; i++) {
        float e = std::min(i + .5f, g.L - i - .5f);
        float r = R * (0.88f + 0.24f * noise2(ph + i * 0.13f, 0));
        if (!g.stick && e < 1) r -= 0.7f;
        float mid = g.N / 2.f;
        for (int j = 0; j < g.N; j++) {
            Cell& q = g.at(i, j);
            q.alive = std::fabs(j + .5f - mid) <= std::max(r, 0.8f);
            if (!q.alive) continue;
            q.vol = 0.75f * SPECIES[g.sp].dens * rng.r(0.9f, 1.1f);
            q.water = wet * rng.r(0.8f, 1.2f);
        }
        // 木口と割れ目からガスが吹き出しやすい
        g.vent[i] = e < 2 ? 3.f : (rng.f() < 0.14f ? rng.r(2.f, 5.f) : rng.r(0.1f, 0.5f));
    }
    g.rebuild();
    g.pos = {};
    for (auto& q : g.c) if (q.alive) g.m0 += q.vol;
    return g;
}
