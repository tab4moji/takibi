#pragma once
// 世界 → リニア RGB → 8bit ピクセル
#include <array>
#include "world.hpp"

struct Renderer {
    int W = 0, PH = 0, GP = 0;       // 横, 縦ピクセル, 地面の厚み
    std::vector<RGB> buf;
    std::vector<uint32_t> out;       // 0x00RRGGBB
    std::vector<float> cover;        // 薪の被覆率
    std::array<uint8_t, 4097> tone;
    std::array<RGB, 1601> bbLut;
    bool thermal = false;

    Renderer() {
        for (int i = 0; i <= 4096; i++) {
            float x = i / 4096.f * 8.f;
            tone[i] = uint8_t(255 * std::pow(1 - std::exp(-x * 1.25f), 1 / 2.2f) + .5f);
        }
        for (int t = 0; t <= 1600; t++) {  // 黒体っぽい色。暗赤 → 橙 → 黄 → 白
            float x = std::max(0.f, (t - 430) / 700.f);
            bbLut[t] = {1.9f * std::pow(x, 1.6f), 0.98f * std::pow(x, 2.7f), 0.42f * std::pow(x, 4.6f)};
        }
    }
    // 固体の熾火: 炎より赤い
    RGB ember(float t) const {
        float x = std::max(0.f, (t - 430) / 620.f);
        return {1.15f * std::pow(x, 1.5f), .34f * std::pow(x, 2.6f), .055f * std::pow(x, 4.f)};
    }
    RGB bb(float t) const { return bbLut[int(clampf(t, 0, 1600))]; }
    void resize(int w, int ph) {
        W = w; PH = ph;
        GP = std::clamp(ph / 9, 4, 14);
        buf.resize(size_t(w) * ph);
        out.resize(size_t(w) * ph);
        cover.resize(size_t(w) * ph);
    }
    int simH() const { return PH - GP; }
    V2 toWorld(float px, float py, const World& w) const { return {px - (w.cx() - (w.W - W) / 2), PH - GP - py}; }

    static float soft(float l) { return 1.8f * l / (l + 1.8f); }
    static RGB thermalMap(float t) {
        static const RGB s[] = {{.01f, .01f, .06f}, {.10f, .02f, .35f}, {.45f, .03f, .40f}, {.95f, .15f, .08f}, {1.6f, .7f, .05f}, {2.6f, 2.3f, .9f}};
        float x = clampf(t / 1100.f, 0, .9999f) * 5;
        int i = int(x);
        return mix(s[i], s[i + 1], x - i);
    }

    // 薪のセル 1 点の色
    RGB woodColor(const World& w, const Log& g, int i, int j, float glow, V2 n) const {
        const Cell& c = g.at(i, j);
        const Species& s = SPECIES[g.sp];
        int gi = i + g.off;
        bool edge = !g.alive(i, j - 1) || !g.alive(i, j + 1);
        bool endc = (i == 0 && g.off == 0) || i == g.L - 1;
        float gr = noise2(gi * .22f + g.seed, j * 1.7f), fine = hash2(gi + g.seed, j * 7 + 3);
        RGB col;
        if (g.stick) col = mix(s.bark, s.wood, .35f) * (.75f + .5f * gr);
        else if (endc) col = s.wood * (.8f + .3f * (j & 1));
        else {
            col = s.bark * (.62f + .75f * gr) * (.85f + .3f * fine);
            if (g.sp == 1 && noise2(gi * .5f + g.seed, j * 2.3f) > .72f) col = col * .22f;  // 白樺の皮目
            if (!edge && noise2(gi * .15f + g.seed * 3, j * .9f) > .66f) col = mix(col, s.wood, .4f);
        }
        col = col * (1 - .45f * std::min(1.f, c.water * 1.6f));
        // 炭化: 揮発分が抜けるほど黒く
        float ch = clampf(1.25f * c.chr / (c.chr + c.vol * .32f + 1e-4f), 0, 1);
        ch = std::max(ch, .8f * smooth(180, 330, c.T));
        bool crack = ((gi + ((j / 2) & 1) * 2) % 5 == 0) || (j % 3 == 2 && fine > .35f);
        col = mix(col, RGB{.020f, .017f, .016f} * (crack ? .45f : 1.2f + .6f * fine), ch);
        float cold = 1 - smooth(480, 680, c.T);
        float a = clampf(c.ash, 0, 1) * (crack ? .25f : .75f) * (.55f + .45f * cold);
        col = mix(col, RGB{.36f, .34f, .32f} * (.75f + .5f * fine), a);
        // 光: 環境光(木の茶色が分かるよう白に近い色) + 炎の照り返し
        float lit = std::max(0.f, .35f + .65f * n.y);
        RGB light = RGB{.78f, .70f, .66f} * (.6f + .4f * lit) + RGB{1.75f, .92f, .40f} * glow;
        RGB r = col * light;
        // 熾火の発光: 割れ目ほど明るく、ゆっくり息をする
        if (c.T > 430) {
            // 赤く光る所と、黒い炭・白い灰に覆われた所がまだらになる
            float br = .72f + .5f * noise2(w.time * 1.3f + gi * .35f, j * .6f + g.seed * .7f);
            float patch = smooth(.22f, .72f, noise2(gi * .21f + g.seed * 1.3f + w.time * .05f, j * .42f + w.time * .07f));
            float pat = crack ? .55f + .9f * patch : patch * (.35f + .75f * fine) + .06f;
            r += ember(c.T + (crack ? 60 : -25)) * (br * pat * smooth(.0f, .5f, ch) * (1 - .55f * a) * 1.7f);
        }
        return r;
    }

    void render(const World& w) {
        const Fluid& f = w.fl;
        int SH = std::min(simH(), w.H);
        const int ox = (w.W - W) / 2;  // 計算格子は画面より広い
        float cx = w.cx() - ox;
        float R0 = w.stones.empty() ? 30 : std::fabs(w.stones[0].p.x);
        // --- 背景 ---
        float total = 0;
        for (int i = 0; i < w.RW; i++) total += w.rad[i + w.RW * std::min(1, w.RH - 1)];
        total = std::min(total / 40.f, 1.6f);
        for (int y = 0; y < PH; y++)
            for (int x = 0; x < W; x++) {
                RGB c;
                int jy = PH - GP - 1 - y;
                float dx = x - cx;
                if (jy >= 0) {
                    float t = float(jy) / std::max(1, SH);
                    c = mix(RGB{.021f, .027f, .052f}, RGB{.005f, .008f, .023f}, t);
                    float h = hash2(x * 3 + 11, y * 5 + 7);
                    if (h > .9955f && t > .25f) {
                        float tw = .5f + .5f * std::sin(w.time * (1 + h * 700 - 696) + x);
                        c += RGB{.5f, .55f, .7f} * ((h - .9955f) * 160 * (.35f + .65f * tw));
                    }
                    // 森のシルエット。火が強いと手前がほのかに染まる
                    float tree = SH * (.20f + .16f * noise2(x * .045f + 5, 1) + .10f * std::fabs(std::fmod(x * .16f + noise2(x * .02f, 7) * 6, 2.f) - 1));
                    if (jy < tree) {
                        float d = std::exp(-dx * dx / (W * W * .06f + 1));
                        c = RGB{.016f, .025f, .026f} + RGB{.060f, .029f, .011f} * (total * d * (.5f + .5f * hash2(x, y / 2)));
                    }
                } else {
                    float d = float(-jy) / GP;
                    float n = .6f + .5f * noise2(x * .35f, y * .9f) + .3f * hash2(x, y);
                    float r2 = std::exp(-dx * dx / (R0 * R0 * 3.2f));
                    float L = soft(w.radAt({x + .5f - cx, 1.f})) * .55f + total * r2 * .35f;
                    c = RGB{.10f, .078f, .055f} * n * (RGB{.50f, .49f, .52f} + RGB{1.9f, .92f, .34f} * (L * (1.1f - .6f * d)));
                }
                buf[y * W + x] = c;
            }
        auto px = [&](int i, int j) -> RGB* {
            int y = PH - GP - 1 - j;
            return (i >= 0 && i < W && y >= 0 && y < PH) ? &buf[y * W + i] : nullptr;
        };
        auto stone = [&](V2 p, float r, int seed) {
            for (int j = int(p.y - r) - 1; j <= int(p.y + r) + 1; j++)
                for (int i = int(p.x + cx - r) - 1; i <= int(p.x + cx + r) + 1; i++) {
                    RGB* q = px(i, j);
                    if (!q) continue;
                    V2 d{(i + .5f - cx - p.x) / r, (j + .5f - p.y) / r};
                    float l2 = dot(d, d) * (.86f + .3f * noise2(i * .4f + seed, j * .4f));
                    float cov = clampf((1 - std::sqrt(l2)) * r + .5f, 0, 1);
                    if (cov <= 0) continue;
                    float side = p.x > 0 ? -d.x : d.x;
                    float L = soft(w.radAt({i + .5f - cx, std::max(1.f, j + .5f)})) * (.35f + .65f * clampf(.5f + .7f * side + .2f * d.y, 0, 1));
                    RGB a = RGB{.20f, .19f, .185f} * (.65f + .6f * noise2(i * .7f + seed, j * .8f));
                    *q = mix(*q, a * (RGB{.42f, .43f, .49f} * (.45f + .55f * clampf(d.y + .3f, 0, 1)) + RGB{1.75f, .88f, .36f} * L), cov);
                }
        };
        for (size_t k = 0; k < w.stones.size(); k++) stone(w.stones[k].p, w.stones[k].r, int(k) * 31);

        // --- 熾火床と灰 ---
        for (int i = 0; i < W; i++) {
            float h = w.bedH(i + ox), depth = std::min(3.f, h * .8f);
            for (int j = int(-depth); j < h; j++) {
                RGB* q = px(i, j);
                if (!q) continue;
                float cov = clampf(h - j, 0, 1);
                float n = hash2(i * 5 + 1, j * 9 + 2), lump = noise2(i * .55f, j * .8f + 40);
                float L = soft(w.radAt({i + .5f - cx, std::max(1.f, float(j))}));
                float af = clampf(w.ash[i + ox] / (h + .01f) + (h - j < 1.3f ? .15f : 0), 0, 1);
                RGB c = mix(RGB{.022f, .019f, .018f}, RGB{.33f, .31f, .29f} * (.7f + .5f * n), af);
                c = c * (RGB{.08f, .1f, .15f} + RGB{1.2f, .56f, .2f} * L);
                float br = .65f + .6f * noise2(w.time * .9f + i * .3f, j * .7f + 9);
                float cf = clampf(w.coal[i + ox] / (h + .01f), 0, 1);
                c += ember(w.bedT[i + ox] * (.80f + .32f * lump)) * (br * cf * (.5f + .9f * n) * 1.5f);
                if (thermal) c = thermalMap(w.bedT[i + ox]);
                *q = mix(*q, c, cov);
            }
        }
        // --- 薪 (2x2 スーパーサンプル) ---
        std::fill(cover.begin(), cover.end(), 0.f);
        for (const Log& g : w.logs) {
            float r = std::sqrt(float(g.L * g.L + g.N * g.N)) + 2;
            int x0 = std::max(0, int(g.pos.x + cx - r)), x1 = std::min(W - 1, int(g.pos.x + cx + r));
            int j0 = std::max(-GP, int(g.pos.y - r)), j1 = std::min(SH - 1, int(g.pos.y + r));
            for (int j = j0; j <= j1; j++)
                for (int i = x0; i <= x1; i++) {
                    RGB acc;
                    int n = 0;
                    float glow = -1;
                    for (int s = 0; s < 4; s++) {
                        V2 p{i + .25f + .5f * (s & 1) - cx, j + .25f + .5f * (s >> 1)};
                        V2 q = g.toCell(p);
                        int a = int(std::floor(q.x)), b = int(std::floor(q.y));
                        if (!g.alive(a, b)) continue;
                        n++;
                        if (thermal) { acc += thermalMap(g.at(a, b).T); continue; }
                        V2 nr{0, 0};
                        float mid = (g.lo[a] + g.hi[a]) * .5f, hw = std::max(.5f, (g.hi[a] - g.lo[a]) * .5f);
                        nr.y = clampf((q.y - mid) / hw, -1, 1);
                        V2 wn = g.rot(nr);
                        if (glow < 0) {
                            float g0 = w.radAt(p), g1 = w.radAt(p + wn * 4.f);
                            glow = (g0 * .25f + g1 * .5f) * .8f;
                            glow = 1.5f * glow / (glow + 1.5f);
                        }
                        // 縁(とくに下側)を暗く落として、隣の薪との境目を出す
                        float d = std::min(g.hi[a] - q.y, q.y - g.lo[a]);
                        float dark = g.stick ? .35f : .72f;
                        float rim = 1 - dark * (wn.y < 0 ? 1.f : .6f) * (1 - smooth(.1f, 1.5f, d));
                        float tint = .82f + .36f * hash2(g.seed, 5);
                        acc += woodColor(w, g, a, b, glow * (.55f + .45f * std::fabs(nr.y)), wn) * (rim * tint);
                    }
                    if (!n) continue;
                    if (RGB* q = px(i, j)) {
                        *q = *q * (1 - n * .25f) + acc * .25f;
                        float& cv = cover[(PH - GP - 1 - j) * W + i];
                        cv = std::min(1.f, cv + n * .25f);
                    }
                }
        }
        // --- 炎と煙 ---
        for (int j = 0; j < SH; j++)
            for (int i = 0; i < W; i++) {
                int k = f.id(i + ox, j), o = (PH - GP - 1 - j) * W + i;
                RGB& c = buf[o];
                float T = f.T[k];
                if (thermal) { c = c * std::max(cover[o], .25f) + thermalMap(T) * (1 - .85f * cover[o]); continue; }
                float front = 1 - .5f * cover[o];
                float L = w.radAt({i + .5f - cx, j + .5f});
                float white = f.K[k] + .55f * f.F[k] * (1 - smooth(200, 500, T));
                float dark = f.S[k] * (1 - .8f * smooth(350, 700, T));
                float dens = (white * 1.0f + dark * .85f) * front;
                if (dens > .003f) {
                    float a = 1 - std::exp(-dens);
                    float m = white / (white + dark + 1e-4f);
                    RGB alb = mix(RGB{.20f, .18f, .17f}, RGB{.78f, .78f, .76f}, m);
                    c = c * (1 - a) + alb * (RGB{.135f, .150f, .190f} + RGB{1.0f, .50f, .20f} * std::min(L * .55f, 1.2f)) * a;
                }
                if (T > 380) {
                    // 薄い所は赤橙、厚く熱い芯ほど黄白
                    float s = 1 - std::exp(-(f.S[k] * 1.15f + f.B[k] * .06f));
                    float h = s * smooth(380, 1080, T) * 1.55f;
                    c += RGB{2.6f * h, 1.55f * h * h, .50f * h * h * h * h} * front;
                    float blue = f.B[k] * std::max(0.f, 1 - f.S[k] * 4) * smooth(380, 600, T);
                    c += RGB{.015f, .06f, .26f} * (std::min(blue, 3.f) * front * .5f);
                }
                c += RGB{.080f, .030f, .0085f} * (3.f * L / (L + 3.f));  // にじみ
            }
        // --- 粒子 ---
        for (auto& q : w.parts) {
            int i = int(std::floor(q.p.x + cx)), j = int(std::floor(q.p.y));
            RGB* c = px(i, j);
            if (!c) continue;
            switch (q.kind) {
            case PK::Spark: *c += bb(q.T + 40) * 1.1f; break;
            case PK::Coal: *c = RGB{.02f, .018f, .017f} + ember(q.T) * 1.5f; break;
            case PK::Ash: *c = mix(*c, RGB{.3f, .29f, .28f} * (.12f + std::min(1.f, w.radAt(q.p))), .6f); break;
            case PK::Water: *c = mix(*c, {.18f, .32f, .55f}, .6f); break;
            }
        }
        // --- 手前の石 ---
        for (int k = 0; k < 7; k++) {
            float t = (k - 3) / 3.f, r = (2.3f + 1.1f * hash2(k, 77)) * w.scale;
            stone({t * R0 * .92f, -GP * (.80f - .45f * t * t)}, r, 100 + k * 17);
        }
    }
    // 画面座標系への半透明描き込み(カーソル等)
    void blend(int x, int y, RGB c, float a) {
        if (x >= 0 && y >= 0 && x < W && y < PH) buf[y * W + x] = mix(buf[y * W + x], c, a);
    }
    void finish() {
        for (size_t k = 0; k < buf.size(); k++) {
            auto q = [&](float v) { return uint32_t(tone[int(clampf(v, 0, 8) * 512.f)]); };
            out[k] = q(buf[k].r) << 16 | q(buf[k].g) << 8 | q(buf[k].b);
        }
    }
};
