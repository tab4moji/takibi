#pragma once
// 薪・炎・熾火床・粒子をまとめたシミュレーション本体。
// 世界座標は 1 単位 = 1 ピクセル、x は画面中央が 0、y は地面が 0 で上向き。
#include <array>
#include "fluid.hpp"
#include "wood.hpp"

enum class PK : uint8_t { Spark, Coal, Ash, Water };
struct Particle {
    PK kind;
    V2 p, v;
    float T, life, fuel;
};
struct Stone { V2 p; float r; };

struct World {
    Fluid fl;
    Rng rng;
    int W = 0, H = 0;
    std::vector<Log> logs;
    std::vector<Particle> parts;
    std::vector<Stone> stones;
    std::vector<float> coal, ash, bedT;     // 列ごとの熾の高さ・灰の高さ・温度
    int RW = 0, RH = 0;                     // 輻射場 (4x4px ごと)
    std::vector<float> rad, radE, radTmp;
    float time = 0, wind = 0, windSet = 0;
    float power = 0;                        // 発熱の目安
    int nextId = 1;
    float scale = 1;
    float kindle = 0;                       // 開始時の自動点火の残り秒数
    float view = 40;                        // 画面の半幅

    // マウス操作
    int held = 0;       // つかんでいる薪の id
    V2 heldLocal, mouse, mouseVel;
    float heldAng = 0;
    bool heldTurn = false;
    bool torch = false, blow = false, pour = false;

    float cx() const { return W * 0.5f; }
    int gx(float x) const { return int(std::floor(x + cx())); }

    void resize(int w, int h) {
        view = w * 0.5f;
        // 画面より少し大きい、切りのよい格子で計算する(はみ出しは左右と上に隠れる)
        const int sw = w, sh = h;
        w = (std::max(w, 32) + 15) & ~15; h = (std::max(h, 16) + 7) & ~7;
        std::vector<float> oc = coal, oa = ash, ot = bedT;
        int ow = W;
        W = w; H = h;
        fl.resize(w, h);
        rad.clear();
        coal.assign(w, 0); ash.assign(w, 0); bedT.assign(w, 15);
        for (int i = 0; i < ow; i++) {
            int k = i - ow / 2 + w / 2;
            if (k >= 0 && k < w) { coal[k] = oc[i]; ash[k] = oa[i]; bedT[k] = ot[i]; }
        }
        RW = (w + 3) / 4; RH = (h + 3) / 4;
        rad.assign(size_t(RW) * RH, 0); radE = radTmp = rad;
        scale = clampf(std::min(sw / 130.f, sh / 78.f), 0.55f, 1.35f);
        float R = std::min(33.f * scale, sw * 0.42f);
        stones = {{{-R, 1.5f * scale}, 4.6f * scale}, {{R, 1.2f * scale}, 5.0f * scale},
                  {{-R - 7 * scale, 0}, 3.4f * scale}, {{R + 7.5f * scale, 0}, 3.2f * scale}};
    }

    Log* find(int id) {
        for (auto& l : logs) if (l.id == id) return &l;
        return nullptr;
    }
    bool touching(const Log& a, const Log& b) const {
        auto inside = [](const Log& p, const Log& q) {
            for (V2 lp : p.pts) {
                V2 c = q.toCell(p.pos + p.rot(lp));
                int i = int(std::floor(c.x));
                if (i >= q.first && i <= q.last && c.y > q.clo[i] - .6f && c.y < q.chi[i] + .6f) return true;
            }
            return false;
        };
        return inside(a, b) || inside(b, a);
    }
    // 他の薪と重ならない高さまで持ち上げて置く(重なったまま出すと噛み合ってしまう)
    Log& add(Kind k, V2 p, float ang, float maxLen = 1e9f) {
        Log l = makeLog(k, scale, rng, maxLen);
        l.id = nextId++;
        l.pos = p;
        l.setAng(ang);
        for (int n = 0; n < 400; n++) {
            if (std::none_of(logs.begin(), logs.end(), [&](const Log& o) { return touching(l, o); })) break;
            l.pos.y += 1;
        }
        logs.push_back(std::move(l));
        return logs.back();
    }
    void reset() {
        logs.clear(); parts.clear();
        std::fill(coal.begin(), coal.end(), 0.f);
        std::fill(ash.begin(), ash.end(), 0.f);
        std::fill(bedT.begin(), bedT.end(), 15.f);
        std::fill(rad.begin(), rad.end(), 0.f);
        fl.resize(W, H);
        held = 0; time = 0;
        float s = scale;
        // 2 本を合掌に組み、その内側に収まる長さの台の薪と細枝を積む
        const float th = 1.0f, foot = stones[1].p.x - stones[1].r - 3.5f * s;
        auto room = [&](float y) { return 2 * (foot - y / std::tan(th) - 5.5f * s); };
        const float leg = (foot - 5.5f * s) / std::cos(th);
        const bool tent = leg >= 10 && room(12 * s) >= 8;  // 狭い画面では台の薪だけにする
        if (tent) for (float d : {-1.f, 1.f}) {
            Log& g = add(Kind::Log, {d * 1000, 0}, -d * th, leg);
            g.pos = {d * (foot - std::cos(th) * g.L * .5f), std::sin(th) * g.L * .5f + 4 * s};
        }
        add(Kind::Log, {0, 8 * s}, 0.02f, tent ? room(12 * s) : std::max(8.f, 2 * foot));
        for (int i = 0; tent && i < 5; i++) {  // 内側いっぱいに 1 段 1 本
            float y = (14.5f + i * 3.6f) * s, w = room(y + 1.5f * s);
            if (w < 7) break;
            add(Kind::Stick, {0, y}, rng.r(-.03f, .03f), w);
        }
        for (int i = 0; tent && i < 4; i++) {  // 残りの枝は外側に立て掛ける
            float d = i % 2 ? 1.f : -1.f, off = (7.5f + (i / 2) * 3.8f) * s;
            V2 c{d * (foot - std::cos(th) * leg * .5f), std::sin(th) * leg * .5f + 4 * s};
            add(Kind::Stick, c + V2{d * std::sin(th), std::cos(th)} * off, -d * th, leg * .8f);
        }
        kindle = 9;
        // 焚き付け: 最初から少し熾がある
        for (int i = 0; i < W; i++) {
            float d = std::fabs(i - cx()) / (15 * s);
            if (d < 1) { coal[i] = 3.2f * (1 - d * d); bedT[i] = 950; ash[i] = 0.5f * (1 - d); }
        }
    }

    float bedH(int i) const { i = std::clamp(i, 0, W - 1); return coal[i] + ash[i]; }
    float groundH(float x) const {
        float f = x + cx() - .5f;
        int i = int(std::floor(f));
        // 熾の山はやわらかいので薪は少し沈む
        return 0.75f * lerp(bedH(i), bedH(i + 1), f - i);
    }
    float radAt(V2 p) const {
        float x = clampf((p.x + cx()) / 4 - .5f, 0, RW - 1.001f), y = clampf(p.y / 4 - .5f, 0, RH - 1.001f);
        int i = int(x), j = int(y);
        const float* q = &rad[size_t(j) * RW + i];
        return lerp(lerp(q[0], q[1], x - i), lerp(q[RW], q[RW + 1], x - i), y - j);
    }
    void emit(PK k, V2 p, V2 v, float T, float life, float fuel = 0) {
        if (parts.size() < 1500) parts.push_back({k, p, v, T, life, fuel});
    }
    void sparks(V2 p, int n, float power_) {
        for (int i = 0; i < n; i++) {
            float a = rng.r(0.2f, 2.94f), s = rng.r(.3f, 1.f) * power_;
            emit(PK::Spark, p, {std::cos(a) * s, std::sin(a) * s}, rng.r(900, 1200), rng.r(.6f, 2.6f));
        }
    }

    // ---------------------------------------------------------------- 剛体
    struct Contact {
        int a, b;  // b=-1 は静的物体
        V2 p, n;
        float ra, rb, mn, mt, bias, jn, jt, jp, hit;  // hit = 接触前の接近速度
        bool heldAny;
    };
    std::vector<Contact> cts;

    void addContact(int a, int b, V2 p, V2 n, float depth, float dt) {
        Contact c{};
        c.a = a; c.b = b; c.p = p; c.n = n;
        Log& A = logs[a];
        V2 t = perp(n), ra = p - A.pos;
        float kn = 1 / A.mass + cross(ra, n) * cross(ra, n) / A.inertia;
        float kt = 1 / A.mass + cross(ra, t) * cross(ra, t) / A.inertia;
        if (b >= 0) {
            Log& B = logs[b];
            V2 rb = p - B.pos;
            kn += 1 / B.mass + cross(rb, n) * cross(rb, n) / B.inertia;
            kt += 1 / B.mass + cross(rb, t) * cross(rb, t) / B.inertia;
        }
        c.mn = 1 / kn; c.mt = 1 / kt;
        c.bias = std::min(0.16f / dt * std::max(0.f, depth - 0.2f), 34.f);
        c.hit = -dot(A.velAt(p) - (b >= 0 ? logs[b].velAt(p) : V2{}), n);
        cts.push_back(c);
    }
    void collide(int a, int b, float dt) {
        Log &A = logs[a], &B = logs[b];
        float reach = (A.L + A.N + B.L + B.N) * .5f + 2;
        V2 dd = A.pos - B.pos;
        if (dot(dd, dd) > reach * reach) return;
        const V2 ac = B.toCell(A.pos);
        for (V2 lp : A.pts) {
            V2 w = A.pos + A.rot(lp), q = B.toCell(w);
            int i = int(std::floor(q.x));
            if (i < B.first || i > B.last) continue;
            const float SKIN = 0.55f;  // 薪どうしの間に保つ隙間
            float up = B.chi[i] + SKIN - q.y, dn = q.y - B.clo[i] + SKIN;
            if (up <= 0 || dn <= 0) continue;
            float l = q.x - B.first, r = B.last + 1 - q.x;
            // 押し出す向きは、近い面のうち A の本体がある側を優先する。
            // 深くめり込んだとき反対側へ抜けて噛み合うのを防ぐ
            // 浅い接触では単純に近い面を選ぶ(薄い枝で逆向きに引き込まないように)
            const float K = 4 * smooth(.25f, .45f, std::min(up, dn) / (up + dn));
            float cu = up + (ac.y < q.y - .5f ? K : 0), cd = dn + (ac.y > q.y + .5f ? K : 0);
            float cl = l + (ac.x > B.first ? K : 0), cr = r + (ac.x < B.last + 1 ? K : 0);
            float best = std::min({cu, cd, cl, cr}), m;
            V2 n;
            if (best == cu) { n = {0, 1}; m = up; }
            else if (best == cd) { n = {0, -1}; m = dn; }
            else if (best == cl) { n = {-1, 0}; m = l; }
            else { n = {1, 0}; m = r; }
            addContact(a, b, w, B.rot(n), m, dt);
        }
    }
    void physics(float dt) {
        const float G = 130;
        cts.clear();
        for (auto& l : logs) {
            l.vel.y -= G * dt;
            l.pv = {}; l.pw = 0;
            l.vel = l.vel * (1 - 0.15f * dt);
            l.w *= 1 - 0.8f * dt;
            if (l.id == held) {
                V2 p = l.toWorld(heldLocal);
                V2 want = (mouse - p) * 14.f;
                float s = len(want);
                if (s > 130) want = want * (130 / s);
                V2 dv = want - l.velAt(p);
                l.vel += dv * 0.35f;
                if (heldTurn) {
                    float d = std::remainder(heldAng - l.ang, 6.2831853f);
                    l.w += (clampf(d * 9, -6, 6) - l.w) * 0.3f;
                } else {
                    l.w += cross(p - l.pos, dv * 0.35f) * l.mass / l.inertia * 0.5f;
                    l.w *= 1 - 5 * dt;
                }
            }
        }
        int n = int(logs.size());
        for (int a = 0; a < n; a++) {
            Log& A = logs[a];
            for (V2 lp : A.pts) {
                V2 w = A.pos + A.rot(lp);
                float h = groundH(w.x);
                if (w.y < h) {
                    float s = clampf((groundH(w.x + 1.5f) - groundH(w.x - 1.5f)) / 3, -.6f, .6f);
                    float k = 1 / std::sqrt(1 + s * s);
                    addContact(a, -1, w, {-s * k, k}, (h - w.y) * k, dt);
                }
                float ex = view - 1;
                if (std::fabs(w.x) > ex) addContact(a, -1, w, {w.x > 0 ? -1.f : 1.f, 0}, std::fabs(w.x) - ex, dt);
                for (auto& s : stones) {
                    V2 d = w - s.p;
                    float q = dot(d, d);
                    if (q < s.r * s.r) {
                        float r = std::sqrt(q) + 1e-4f;
                        addContact(a, -1, w, d * (1 / r), s.r - r, dt);
                    }
                }
            }
            for (int b = 0; b < n; b++) if (b != a) collide(a, b, dt);
        }
        for (int it = 0; it < 12; it++)
            for (auto& c : cts) {
                Log& A = logs[c.a];
                Log* B = c.b >= 0 ? &logs[c.b] : nullptr;
                auto apply = [&](V2 j) {
                    A.vel += j * (1 / A.mass);
                    A.w += cross(c.p - A.pos, j) / A.inertia;
                    if (B) {
                        B->vel -= j * (1 / B->mass);
                        B->w -= cross(c.p - B->pos, j) / B->inertia;
                    }
                };
                V2 rv = A.velAt(c.p) - (B ? B->velAt(c.p) : V2{});
                float jn = std::max(c.jn - c.mn * dot(rv, c.n), 0.f);
                float d = jn - c.jn;
                c.jn = jn;
                apply(c.n * d);
                rv = A.velAt(c.p) - (B ? B->velAt(c.p) : V2{});
                V2 t = perp(c.n);
                float jt = clampf(c.jt - c.mt * dot(rv, t), -0.8f * c.jn, 0.8f * c.jn);
                d = jt - c.jt;
                c.jt = jt;
                apply(t * d);
                // めり込み補正
                V2 pr = A.pv + perp(c.p - A.pos) * A.pw;
                if (B) pr -= B->pv + perp(c.p - B->pos) * B->pw;
                float jp = std::max(c.jp + c.mn * (c.bias - dot(pr, c.n)), 0.f);
                V2 j = c.n * (jp - c.jp);
                c.jp = jp;
                A.pv += j * (1 / A.mass);
                A.pw += cross(c.p - A.pos, j) / A.inertia;
                if (B) { B->pv -= j * (1 / B->mass); B->pw -= cross(c.p - B->pos, j) / B->inertia; }
            }
        for (auto& l : logs) l.touch = 0;
        for (auto& c : cts) {
            logs[c.a].touch++;
            if (c.b >= 0) logs[c.b].touch++;
            float ia = c.hit;
            logs[c.a].impact = std::max(logs[c.a].impact, ia);
            if (c.b >= 0) logs[c.b].impact = std::max(logs[c.b].impact, ia);
            if (ia > 9 && rng.f() < 0.25f && surfaceT(logs[c.a], c.p) > 420) sparks(c.p, rng.i(1, 3), 45);
        }
        for (auto& l : logs) {
            float s = len(l.vel);
            if (s > 220) l.vel = l.vel * (220 / s);
            l.w = clampf(l.w, -12, 12);
            // 支えられてほぼ止まっているものは動かさない(微振動の防止)
            if (l.touch > 1 && l.id != held) {
                l.vel = l.vel * (1 - 1.5f * dt);  // 奥行き方向の支えのぶん、接触中は動きにくい
                l.w *= 1 - 3.f * dt;
                if (s + std::fabs(l.w) * l.L * .5f < 0.4f) { l.vel = {}; l.w = 0; }
            }
            l.pos += (l.vel + l.pv) * dt;
            l.setAng(l.ang + (l.w + l.pw) * dt);
        }
    }
    float surfaceT(const Log& l, V2 p) const {
        V2 q = l.toCell(p);
        float m = 0;
        for (int dj = -1; dj <= 1; dj++)
            for (int di = -1; di <= 1; di++) {
                int i = int(std::floor(q.x)) + di, j = int(std::floor(q.y)) + dj;
                if (l.alive(i, j)) m = std::max(m, l.at(i, j).T);
            }
        return m;
    }

    // ---------------------------------------------------------------- 薪の燃焼
    std::vector<float> tNew;
    void burn(Log& g, float dt) {
        const float GAS = 230.f;
        tNew.resize(g.c.size());
        g.pyro = 0;
        bool changed = false;
        for (int j = 0; j < g.N; j++)
            for (int i = 0; i < g.L; i++) {
                Cell& c = g.at(i, j);
                if (!c.alive) continue;
                // 内部の熱伝導。炭は断熱性が高く、水は熱を食う
                float cond = 0;
                V2 nrm;
                int open = 0;
                auto nb = [&](int di, int dj, float k) {
                    if (g.alive(i + di, j + dj)) cond += k * (g.at(i + di, j + dj).T - c.T);
                    else { nrm += V2{float(di), float(dj)}; open++; }
                };
                nb(1, 0, .34f); nb(-1, 0, .34f); nb(0, 1, .26f); nb(0, -1, .26f);
                float cap = 0.30f + 0.75f * c.solid() + 2.2f * c.water;
                float q = cond * (0.55f + 0.45f * std::min(1.f, c.vol * 1.5f));
                if (open) {
                    float l = len(nrm);
                    V2 n = l > 0 ? g.rot(nrm * (1 / l)) : V2{0, 1};
                    V2 wp = g.toWorld({i + .5f, j + .5f});
                    V2 op = wp + n * 1.2f;
                    int x = std::clamp(gx(op.x), 0, W - 1), y = std::clamp(int(op.y), 0, H - 1);
                    int k = fl.id(x, y);
                    float expo = 0.6f + 0.4f * std::min(open, 2);
                    float wsp = std::sqrt(fl.u[k] * fl.u[k] + fl.v[k] * fl.v[k]);
                    float Ta = fl.T[k] + 15;
                    float dq = (0.20f + 0.0022f * std::min(wsp, 90.f)) * (Ta - c.T) * expo;
                    if (Ta < c.T) dq *= 0.18f;
                    q += dq;
                    q += 58.f * absorb(radAt(op)) * expo;
                    float a = (c.T + 273) * 0.001f;
                    q -= 74.f * a * a * a * a * (0.55f + 0.45f * a) * expo;
                    // 炭の表面燃焼(熾火)
                    if (c.chr > 0 && c.T > 330) {
                        float o2 = fl.O[k] * (0.75f + 0.018f * std::min(wsp, 110.f));
                        float ready = 1 - smooth(0.02f, 0.22f, c.vol);
                        float r = smooth(330, 700, c.T) * o2 * ready * (1 - 0.45f * std::min(c.ash, 1.f));
                        float dc = std::min(c.chr, 0.0062f * r * dt * expo);
                        c.chr -= dc;
                        c.ash = std::min(1.2f, c.ash + dc * 5.5f);
                        q += dc / dt * 13000.f;
                        fl.O[k] = std::max(0.f, fl.O[k] - 0.9f * r * dt);
                        fl.T[k] += std::max(0.f, c.T - 15 - fl.T[k]) * std::min(1.f, 5.f * dt);
                        fl.F[k] += 0.12f * r * dt;  // CO の青い炎
                        power += dc * 30;
                    }
                    if (c.ash > 0.1f && wsp > 55 && rng.f() < (wsp - 55) * 0.0006f) {
                        c.ash *= 0.5f;  // 風で灰が飛ぶ
                        if (rng.f() < 0.3f) emit(PK::Ash, op, {fl.u[k] * .5f, fl.v[k] * .5f + 8}, 200, rng.r(2, 5));
                    }
                    if (c.T > 520 && c.chr > 0.03f && rng.f() < 0.003f * dt * SPECIES[g.sp].pop * (1 + wsp * .02f))
                        sparks(op, rng.i(1, 3), 30);
                }
                float T = c.T + q / cap * dt;
                if (c.water > 0 && T > 100) {  // 沸点で足踏みしながら乾いていく
                    float ev = std::min(c.water, (T - 100) * cap * 0.0014f);
                    c.water -= ev;
                    T -= ev / (cap * 0.0014f);
                    if (c.water < 1e-3f) c.water = 0;
                    vapor(g, i, j, ev * 46.f);
                }
                if (c.vol > 0 && T > 190) {  // 熱分解: 木質 → 可燃ガス + 炭
                    float s = smooth(190, 430, T);
                    float dv = std::min(c.vol, (0.038f * s * c.vol + 0.007f * s) * dt);
                    c.vol -= dv;
                    if (c.vol < 0.01f) c.vol = 0;
                    c.chr += dv * 0.36f;
                    T -= dv * 330.f;
                    g.gas[i] += dv * 0.64f * GAS;
                    g.pyro += dv;
                }
                tNew[j * g.L + i] = clampf(T, 15, 1250);
                if (c.solid() < 0.022f) {
                    c.alive = false;
                    changed = true;
                    V2 wp = g.toWorld({i + .5f, j + .5f});
                    ash[std::clamp(gx(wp.x), 0, W - 1)] += 0.035f;
                    if (rng.f() < 0.25f) emit(PK::Ash, wp, {rng.r(-4, 4), rng.r(-2, 6)}, 300, rng.r(1, 4));
                    for (auto [di, dj] : {std::pair{0, 1}, {0, -1}})
                        if (g.alive(i + di, j + dj)) g.at(i + di, j + dj).ash = std::min(1.f, g.at(i + di, j + dj).ash + .3f);
                }
            }
        for (size_t k = 0; k < g.c.size(); k++) if (g.c[k].alive) g.c[k].T = tNew[k];

        // ガスは繊維に沿って木の中を動き、割れ目や木口から噴き出す
        for (int i = 0; i + 1 < g.L; i++) {
            float d = (g.gas[i + 1] - g.gas[i]) * std::min(0.4f, 7.f * dt);
            g.gas[i] += d; g.gas[i + 1] -= d;
        }
        for (int i = 0; i < g.L; i++) {
            if (g.gas[i] < 1e-4f || g.lo[i] >= g.hi[i]) continue;
            float puff = 0.35f + 1.3f * noise2(time * 1.7f + i * 7.7f, g.seed * 0.37f);
            float rel = g.gas[i] * std::min(0.9f, g.vent[i] * puff * 2.2f * dt);
            g.gas[i] -= rel;
            bool top = rng.f() < 0.72f;
            V2 n{0, top ? 1.f : -1.f};
            V2 cp{i + .5f, top ? g.hi[i] + .6f : g.lo[i] - .6f};
            if (i <= g.first + 1) { n = {-1, 0}; cp = {g.first - .8f, (g.lo[i] + g.hi[i]) / 2}; }
            if (i >= g.last - 1) { n = {1, 0}; cp = {g.last + 1.8f, (g.lo[i] + g.hi[i]) / 2}; }
            V2 wp = g.toWorld(cp), wn = g.rot(n);
            int x = gx(wp.x), y = std::max(0, int(wp.y));
            if (!fl.in(x, y)) continue;
            int k = fl.id(x, y);
            int jc = std::clamp(int(cp.y - n.y), 0, g.N - 1), ic = std::clamp(i, 0, g.L - 1);
            float Tc = g.alive(ic, jc) ? g.at(ic, jc).T : 250;
            fl.F[k] = std::min(4.f, fl.F[k] + rel);
            fl.T[k] += std::max(0.f, Tc * .85f - fl.T[k]) * std::min(.5f, rel * .6f);
            float jet = std::min(rel * 55.f, 26.f);
            fl.u[k] += wn.x * jet;
            fl.v[k] += wn.y * jet;
            if (rel > 0.25f && Tc > 330 && rng.f() < 0.05f * dt * SPECIES[g.sp].pop) sparks(wp, rng.i(3, 9), 60);  // パチッ
        }
        if (changed) g.rebuild();
    }
    void vapor(Log& g, int i, int j, float amt) {
        V2 p = g.toWorld({i + .5f, (j + .5f > g.N * .5f) ? g.hi[i] + .5f : g.lo[i] - .5f});
        int x = gx(p.x), y = std::max(0, int(p.y));
        if (!fl.in(x, y)) return;
        int k = fl.id(x, y);
        fl.K[k] = std::min(3.f, fl.K[k] + amt);
        fl.T[k] = std::max(fl.T[k] - amt * 25, std::min(fl.T[k], 70.f));
    }

    // 弱った所で折れる・小片は砕けて熾になる
    void breakLogs() {
        std::vector<Log> born;
        for (size_t k = 0; k < logs.size();) {
            Log& g = logs[k];
            if (g.mass <= 0) { drop(k); continue; }
            float full = g.N * 0.95f;
            std::vector<std::pair<int, int>> runs;
            int start = -1;
            bool cut = false;
            for (int i = g.first; i <= g.last + 1; i++) {
                bool ok = i <= g.last && g.lo[i] < g.hi[i];
                if (ok) {
                    float need = 0.06f * full + std::min(g.impact * 0.0035f, 0.25f) * full;
                    float edge = float(std::min(i - g.first, g.last - i));
                    need *= smooth(-2, 9, edge);
                    if (g.strength(i) < need) { ok = false; cut = true; }
                }
                if (ok && start < 0) start = i;
                if (!ok && start >= 0) { runs.push_back({start, i - 1}); start = -1; }
            }
            g.impact = 0;
            bool tiny = g.last - g.first + 1 < (g.stick ? 4 : 6) || g.mass < (g.stick ? 1.2f : 5.f);
            if (!cut && runs.size() == 1 && !tiny) { k++; continue; }
            // 折れ目の列は火の粉と熾の粒になる
            std::vector<uint8_t> keep(g.L, 0);
            if (!tiny) for (auto [a, b] : runs)
                if (b - a + 1 >= (g.stick ? 4 : 6)) for (int i = a; i <= b; i++) keep[i] = 1;
            for (int i = g.first; i <= g.last; i++)
                if (!keep[i]) crumble(g, i);
            for (auto [a, b] : runs) {
                if (!keep[a]) continue;
                Log h;
                h.id = nextId++;
                h.L = b - a + 1; h.N = g.N; h.sp = g.sp; h.off = g.off + a; h.seed = g.seed;
                h.stick = g.stick;
                h.m0 = g.m0 * h.L / g.L;
                h.c.resize(size_t(h.L) * h.N);
                for (int j = 0; j < h.N; j++)
                    for (int i = 0; i < h.L; i++) h.at(i, j) = g.at(a + i, j);
                h.gas.assign(g.gas.begin() + a, g.gas.begin() + b + 1);
                h.vent.assign(g.vent.begin() + a, g.vent.begin() + b + 1);
                h.vent.front() = h.vent.back() = 3;
                h.setAng(g.ang);
                h.pos = g.toWorld({float(a), 0});
                h.com = {};
                h.rebuild();
                if (h.mass <= 0) continue;
                h.vel = g.velAt(h.pos);
                h.w = g.w + rng.r(-.4f, .4f);
                if (held == g.id && dot(mouse - h.pos, mouse - h.pos) < sq(h.L * .6f + 3)) { held = h.id; heldLocal = h.com; }
                born.push_back(std::move(h));
            }
            drop(k);
        }
        for (auto& h : born) logs.push_back(std::move(h));
    }
    static float absorb(float r) { return 1.9f * r / (r + 1.4f); }  // 照り返しは自分も熱いほど頭打ち
    static float sq(float x) { return x * x; }
    void drop(size_t k) {
        if (logs[k].id == held && k + 1 <= logs.size()) { /* held は次のフレームで find が外す */ }
        if (k + 1 != logs.size()) std::swap(logs[k], logs.back());
        logs.pop_back();
    }
    void crumble(Log& g, int i) {
        for (int j = 0; j < g.N; j++) {
            if (!g.alive(i, j)) continue;
            Cell& c = g.at(i, j);
            V2 p = g.toWorld({i + .5f, j + .5f});
            V2 v = g.velAt(p) + V2{rng.r(-9, 9), rng.r(-3, 9)};
            emit(PK::Coal, p, v, c.T, 20, c.chr + c.vol * 0.36f);
            if (c.T > 450 && rng.f() < .35f) sparks(p, rng.i(1, 2), 45);
            c.alive = false;
        }
    }

    // ---------------------------------------------------------------- 熾火床
    void bed(float dt) {
        for (int i = 0; i < W; i++) {
            int y = std::min(H - 1, int(bedH(i)));
            int k = fl.id(i, y);
            float wsp = std::sqrt(sq(fl.u[k]) + sq(fl.v[k]));
            float x = i + .5f - cx();
            float thick = std::min(coal[i], 2.5f);
            float cap = 0.5f + 0.5f * thick;
            float a = (bedT[i] + 273) * 0.001f;
            float q = 13.f * absorb(radAt({x, y + 2.f})) - 42.f * a * a * a * a - 0.02f * (bedT[i] - 15);
            if (coal[i] > 0.02f && bedT[i] > 300) {
                float r = smooth(300, 650, bedT[i]) * fl.O[k] * (0.6f + 0.02f * std::min(wsp, 100.f)) * std::min(1.f, coal[i]);
                float dc = 0.0125f * r * dt * (1 + 0.55f * coal[i] + 0.05f * coal[i] * coal[i]);  // 厚い山ほど速く燃え沈む
                coal[i] = std::max(0.f, coal[i] - dc);
                ash[i] += dc * 0.06f;
                q += r * 58.f * (0.5f + 0.2f * thick);
                fl.T[k] += std::max(0.f, bedT[i] * .85f - fl.T[k]) * std::min(1.f, 9.f * dt);
                fl.F[k] += 0.14f * r * dt;
                fl.O[k] = std::max(0.f, fl.O[k] - 0.6f * r * dt);
                power += dc * 6;
                if (rng.f() < 0.02f * dt * (1 + wsp * .1f)) sparks({x, bedH(i) + 1}, 1, 25);
            }
            ash[i] -= std::max(0.f, ash[i] - 1.5f) * 0.02f * dt;  // 積もった灰は締まっていく
            bedT[i] = clampf(bedT[i] + q / cap * dt, 15, 1150);
            if (wsp > 60 && ash[i] > 0.05f && rng.f() < (wsp - 60) * 0.0004f) {
                ash[i] -= 0.03f;
                emit(PK::Ash, {x, bedH(i) + 1}, {fl.u[k] * .4f, 12 + fl.v[k] * .3f}, 200, rng.r(2, 5));
            }
        }
        // 山がなだらかに崩れる
        for (int i = 0; i + 1 < W; i++) {
            float d = bedH(i) - bedH(i + 1);
            float mv = std::fabs(d) > 0.45f ? (std::fabs(d) - 0.45f) * std::min(0.4f, 5 * dt) : 0;
            if (mv > 0) {
                int f = d > 0 ? i : i + 1, t = d > 0 ? i + 1 : i;
                float tot = bedH(f), cc = mv * coal[f] / tot, ca = mv * ash[f] / tot;
                bedT[t] = (bedT[t] * (coal[t] + .3f) + bedT[f] * cc) / (coal[t] + .3f + cc);
                coal[f] -= cc; coal[t] += cc;
                ash[f] -= ca; ash[t] += ca;
            }
            float h = (bedT[i + 1] - bedT[i]) * std::min(0.3f, 0.25f * dt);
            bedT[i] += h; bedT[i + 1] -= h;
        }
    }

    // ---------------------------------------------------------------- 粒子
    void particles(float dt) {
        for (size_t n = 0; n < parts.size();) {
            Particle& q = parts[n];
            int x = gx(q.p.x), y = int(std::floor(q.p.y));
            bool dead = (q.life -= dt) <= 0 || x < 0 || x >= W || y >= H * 2;
            float gT = 0;
            V2 air;
            if (!dead && fl.in(x, y)) {
                int k = fl.id(x, y);
                air = {fl.u[k], fl.v[k]};
                gT = fl.T[k];
            }
            if (dead) { parts[n] = parts.back(); parts.pop_back(); continue; }
            switch (q.kind) {
            case PK::Spark:
                q.v += (air + V2{rng.r(-30, 30), rng.r(-20, 20)} - q.v) * std::min(1.f, 2.6f * dt);
                q.v.y -= 16 * dt;
                q.T -= (gT > 500 ? 40 : 260) * dt;
                dead = q.T < 480 || q.p.y < bedH(x);
                break;
            case PK::Ash:
                q.v += (air * .8f + V2{rng.r(-25, 25), rng.r(-15, 15)} - q.v) * std::min(1.f, 3.f * dt);
                q.v.y -= 9 * dt;
                dead = q.p.y < bedH(x) - .5f;
                break;
            case PK::Coal:
                q.v.y -= 130 * dt;
                if (q.p.y <= bedH(x) + .3f) {
                    float add = std::min(0.6f, q.fuel * 1.7f);
                    bedT[x] = (bedT[x] * (coal[x] + .2f) + q.T * add) / (coal[x] + .2f + add);
                    coal[x] += add;
                    if (q.T > 500 && rng.f() < .1f) sparks(q.p, 1, 30);
                    dead = true;
                }
                break;
            case PK::Water: {
                q.v.y -= 130 * dt;
                bool hit = false;
                for (auto& l : logs) {
                    V2 c = l.toCell(q.p);
                    int i = int(std::floor(c.x)), j = int(std::floor(c.y));
                    if (!l.alive(i, j)) continue;
                    hit = true;
                    float hot = 0;
                    for (int dj = -1; dj <= 1; dj++)
                        for (int di = -1; di <= 1; di++)
                            if (l.alive(i + di, j + dj)) {
                                Cell& e = l.at(i + di, j + dj);
                                hot += std::max(0.f, e.T - 100);
                                e.T = std::min(e.T, 100 + (e.T - 100) * .45f);
                                e.water = std::min(0.7f, e.water + .03f);
                            }
                    if (fl.in(x, y)) fl.K[fl.id(x, y)] += std::min(1.2f, hot * .0012f);
                }
                if (!hit && q.p.y <= bedH(x) + .3f) {
                    hit = true;
                    if (fl.in(x, y + 1)) fl.K[fl.id(x, y + 1)] += std::min(1.5f, std::max(0.f, bedT[x] - 100) * .003f);
                    for (int d = -1; d <= 1; d++) if (x + d >= 0 && x + d < W) bedT[x + d] = std::max(15.f, bedT[x + d] - 60);
                }
                if (fl.in(x, y)) fl.T[fl.id(x, y)] *= .55f;
                dead = hit;
                break;
            }
            }
            if (dead) { parts[n] = parts.back(); parts.pop_back(); continue; }
            parts[n].p += parts[n].v * dt;
            n++;
        }
    }

    // ---------------------------------------------------------------- 輻射
    void radiation() {
        std::fill(radE.begin(), radE.end(), 0.f);
        for (int j = 0; j < H; j++)
            for (int i = 0; i < W; i++) {
                int k = fl.id(i, j);
                float t = fl.T[k];
                if (t < 350) continue;
                float a = t * 0.001f;
                radE[(j / 4) * RW + i / 4] += a * a * a * a * std::min(1.f, 0.05f * fl.B[k] + fl.S[k] * 1.2f) * 0.030f;
            }
        for (auto& g : logs)
            for (int j = 0; j < g.N; j++)
                for (int i = 0; i < g.L; i++) {
                    const Cell& c = g.at(i, j);
                    if (!c.alive || c.T < 350) continue;
                    if (g.alive(i - 1, j) && g.alive(i + 1, j) && g.alive(i, j - 1) && g.alive(i, j + 1)) continue;
                    V2 p = g.toWorld({i + .5f, j + .5f});
                    int x = gx(p.x), y = std::max(0, int(p.y));
                    if (!fl.in(x, y)) continue;
                    float a = (c.T + 273) * .001f;
                    radE[(y / 4) * RW + x / 4] += a * a * a * a * 0.052f;
                }
        for (int i = 0; i < W; i++)
            if (bedT[i] > 350) {
                float a = (bedT[i] + 273) * .001f;
                radE[(std::min(H - 1, int(bedH(i))) / 4) * RW + i / 4] += a * a * a * a * 0.075f * std::min(1.f, coal[i]);
            }
        for (int it = 0; it < 6; it++) {
            for (int j = 0; j < RH; j++)
                for (int i = 0; i < RW; i++) {
                    int k = j * RW + i;
                    float l = i ? rad[k - 1] : 0, r = i + 1 < RW ? rad[k + 1] : 0;
                    float b = j ? rad[k - RW] : rad[k] * .8f, t = j + 1 < RH ? rad[k + RW] : 0;
                    radTmp[k] = radE[k] + 0.232f * (l + r + b + t);
                }
            rad.swap(radTmp);
        }
    }

    // ---------------------------------------------------------------- 1 ステップ
    void rasterDrag() {
        std::fill(fl.drag.begin(), fl.drag.end(), 0.f);
        for (auto& g : logs) {
            float r = std::sqrt(float(g.L * g.L + g.N * g.N)) + 1;
            int x0 = std::max(0, gx(g.pos.x - r)), x1 = std::min(W - 1, gx(g.pos.x + r));
            int y0 = std::max(0, int(g.pos.y - r)), y1 = std::min(H - 1, int(g.pos.y + r));
            for (int y = y0; y <= y1; y++)
                for (int x = x0; x <= x1; x++) {
                    V2 p{x + .5f - cx(), y + .5f}, c = g.toCell(p);
                    if (!g.alive(int(std::floor(c.x)), int(std::floor(c.y)))) continue;
                    int k = fl.id(x, y);
                    V2 v = g.velAt(p);
                    fl.drag[k] = 1; fl.du[k] = v.x; fl.dvv[k] = v.y;
                }
        }
        std::fill(fl.solid.begin(), fl.solid.end(), 0);
        for (int i = 0; i < W; i++)
            for (int j = 0; j < std::min(H / 3, int(bedH(i))); j++) {
                int k = fl.id(i, j);
                fl.solid[k] = 1;
                fl.T[k] *= .5f; fl.F[k] = 0; fl.K[k] *= .5f; fl.S[k] *= .5f;
            }
    }
    void tools(float dt) {
        if (held && !find(held)) held = 0;
        auto disc = [&](V2 c, float r, auto f) {
            for (int y = int(c.y - r); y <= int(c.y + r); y++)
                for (int x = gx(c.x - r); x <= gx(c.x + r); x++)
                    if (fl.in(x, y)) {
                        float d = len(V2{x + .5f - cx(), y + .5f} - c) / r;
                        if (d < 1) f(fl.id(x, y), 1 - d);
                    }
        };
        auto flame = [&](V2 c) { disc(c, 3.2f, [&](int k, float a) {
            fl.T[k] = std::max(fl.T[k], 1150 * std::min(1.f, a * 2));
            fl.F[k] += 5.f * a * dt;
            fl.O[k] = std::max(fl.O[k], .5f);
        }); };
        if (torch) flame(mouse);
        if (kindle > 0) { kindle -= dt; for (float x : {-9.f, 0.f, 9.f}) flame({x * scale, bedH(gx(x * scale)) + 2}); }
        if (blow) {
            // 焚き火の根元へ向けて吹く。ドラッグ中はその向き
            V2 d = len(mouseVel) > 25 ? mouseVel : V2{0, 3} - mouse;
            float l = len(d);
            d = l > 1 ? d * (1 / l) : V2{0, -1};
            for (int s = 0; s < 14; s++)
                disc(mouse + d * (s * 2.2f), 3.f + s * .22f, [&](int k, float a) {
                    float t = std::min(1.f, a * 9 * dt * (1 - s / 18.f));
                    fl.u[k] += (d.x * 170 - fl.u[k]) * t;
                    fl.v[k] += (d.y * 170 - fl.v[k]) * t;
                    fl.O[k] += (1 - fl.O[k]) * t;
                });
        }
        if (pour)
            for (int i = 0; i < 3; i++)
                emit(PK::Water, mouse + V2{rng.r(-3, 3), rng.r(-1, 1)}, V2{rng.r(-8, 8), -20}, 15, 6);
    }
    void step(float dt) {
        time += dt;
        power *= std::exp(-1.5f * dt);
        wind = windSet + 5.f * (noise2(time * .23f, 3.3f) - .5f) + (3.f + std::fabs(windSet) * .7f) * (noise2(time * .9f, 9.1f) - .5f);
        tools(dt);
        rasterDrag();
        for (auto& g : logs) burn(g, dt);
        bed(dt);
        breakLogs();
        fl.step(dt, wind, rng);
        for (float b : fl.B) power += b * dt * 0.0022f;
        radiation();
        for (int i = 0; i < 8; i++) physics(dt / 8);
        particles(dt);
        mouseVel = mouseVel * std::exp(-6 * dt);
    }
    int pick(V2 p, float tol = 2.2f) const {
        int best = 0;
        float bd = tol;
        for (auto& l : logs) {
            V2 q = l.toCell(p);
            int i = std::clamp(int(std::floor(q.x)), l.first, std::max(l.first, l.last));
            if (l.last < 0 || l.lo[i] >= l.hi[i]) continue;
            float dx = std::max({float(l.first) - q.x, q.x - l.last - 1, 0.f});
            float dy = std::max({l.lo[i] - q.y, q.y - l.hi[i], 0.f});
            float d = std::sqrt(dx * dx + dy * dy);
            if (d < bd) { bd = d; best = l.id; }
        }
        return best;
    }
};
