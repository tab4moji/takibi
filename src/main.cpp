// 焚き火 — マウスで薪をくべる TUI 物理シミュレーション
#include <chrono>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>
#include "lang.hpp"
#include "render.hpp"
#include "term.hpp"

using Clock = std::chrono::steady_clock;
static double since(Clock::time_point t) { return std::chrono::duration<double>(Clock::now() - t).count(); }

enum Tool { T_LOG, T_STICK, T_GREEN, T_GRAB, T_TORCH, T_BLOW, T_WATER, T_COUNT };
struct App {
    World w;
    Renderer r;
    Term t;
    Tool tool = T_GRAB;
    float ang = 0.15f;
    int mx = -1, my = -1;
    bool left = false, right = false;
    bool paused = false, autoFeed = false, help = false;
    int speed = 1;
    float feedWait = 0;
    struct Button { int x0, x1, id; };
    std::vector<Button> buttons;
    std::string barPrev, statPrev;
    double fps = 0;

    void layout() {
        r.resize(t.cols, std::max(8, (t.rows - 2) * 2));
        w.resize(t.cols, r.simH());
        barPrev.clear(); statPrev.clear();
        t.invalidate();
        t.buf += "\x1b[0m\x1b[2J";
    }
    V2 worldMouse() const { return r.toWorld(mx + .5f, my * 2 + 1.f, w); }
    Tool active() const { return right ? T_BLOW : tool; }

    void release() {
        w.held = 0;
        w.heldTurn = false;
    }
    void mouse(const Event& e) {
        bool wheel = e.b & 64;
        V2 before = worldMouse();
        bool had = mx >= 0;
        mx = e.x; my = e.y;
        w.mouse = worldMouse();
        if (e.motion && had) {
            V2 d = (w.mouse - before) * 12.f;
            w.mouseVel = w.mouseVel * .6f + d * .4f;
        }
        if (wheel) {
            if (!e.press) return;
            float d = (e.b & 1) ? -.13f : .13f;
            ang = std::remainder(ang + d, 6.2831853f);
            if (Log* g = w.find(w.held)) {
                w.heldAng = (w.heldTurn ? w.heldAng : g->ang) + d;
                w.heldTurn = true;
            }
            return;
        }
        if (e.motion) return;
        int b = e.b & 3;
        if (e.press) {
            colorHint = false;
            if (e.y >= t.rows - 2) {
                if (e.y == t.rows - 2 && b == 0)
                    for (auto& q : buttons)
                        if (e.x >= q.x0 && e.x < q.x1) { press(q.id); break; }
                return;
            }
            if (b == 0) {
                left = true;
                if (tool == T_GRAB) {
                    w.held = w.pick(w.mouse, 3);
                    if (Log* g = w.find(w.held)) w.heldLocal = g->toCell(w.mouse);
                } else if (tool <= T_GREEN && w.logs.size() < 40) {
                    V2 p = w.mouse;
                    p.y = std::max(p.y, w.groundH(p.x) + 5);
                    Log& g = w.add(Kind(tool), p, ang);
                    w.held = g.id;
                    w.heldLocal = g.com;
                    w.heldAng = ang;
                    w.heldTurn = true;
                }
            } else if (b == 2) right = true;
        } else {
            if (b == 0 || b == 3) { left = false; release(); }
            if (b == 2 || b == 3) right = false;
        }
    }
    void press(int id) {
        if (id < T_COUNT) { tool = Tool(id); left = false; release(); }
        else key(id);
    }
    void key(int k) {
        if (k >= '1' && k < '1' + T_COUNT) { press(k - '1'); return; }
        switch (k) {
        case 'q': case 3: Term::quit = 1; break;
        case ' ': paused = !paused; break;
        case 'a': autoFeed = !autoFeed; feedWait = 2; break;
        case 't': r.thermal = !r.thermal; break;
        case 'r': w.reset(); break;
        case 'h': case '?': help = !help; break;
        case 's': speed = speed == 1 ? 2 : speed == 2 ? 4 : 1; break;
        case KEY_LEFT: w.windSet = std::max(-40.f, w.windSet - 5); break;
        case KEY_RIGHT: w.windSet = std::min(40.f, w.windSet + 5); break;
        }
    }
    void feed(float dt) {
        if (!autoFeed) return;
        feedWait -= dt;
        float fuel = 0;
        for (auto& g : w.logs) for (auto& c : g.c) if (c.alive) fuel += c.vol + 1.5f * c.chr;
        if (feedWait > 0 || fuel > 420 * w.scale * w.scale || w.logs.size() > 24) return;
        bool weak = w.power < 1.2f;
        w.add(weak ? Kind::Stick : Kind::Log, {w.rng.r(-13, 13) * w.scale, w.H * .85f}, w.rng.r(-.5f, .5f));
        feedWait = weak ? 2.5f : 11;
    }
    void step(float dt) {
        if (w.held && !w.find(w.held)) w.held = 0;
        Tool a = active();
        bool on = left || right;
        w.torch = on && a == T_TORCH;
        w.blow = on && a == T_BLOW;
        w.pour = on && a == T_WATER;
        feed(dt);
        w.step(dt);
    }

    void cursor() {
        if (mx < 0 || my >= t.rows - 2) return;
        int x = mx, y = my * 2;
        RGB c{1.1f, .9f, .55f};
        if (tool <= T_GREEN && !w.held && !right) {  // 置く前の薪の影
            float L = (tool == T_STICK ? 12 : 19) * w.scale;
            for (float s = -L; s <= L; s += .7f) r.blend(int(std::floor(x + .5f + std::cos(ang) * s)), int(std::floor(y + 1 - std::sin(ang) * s)), c, .30f);
        }
        if (active() == T_BLOW) c = {.4f, .8f, 1.4f};
        if (active() == T_WATER) c = {.2f, .5f, 1.6f};
        if (active() == T_TORCH) c = {2.f, .7f, .1f};
        for (int d : {-2, 2}) { r.blend(x + d, y, c, .55f); r.blend(x, y + d, c, .55f); }
    }

    static std::string rgb(int k, int R, int G, int B) {
        char s[40];
        snprintf(s, sizeof s, "\x1b[%d;2;%d;%d;%dm", k, R, G, B);
        return s;
    }
    void bar() {
        // 幅に収まるまで段階的に縮める: 0 全部 → 1 すき間なし → 2 右側は説明と終了だけ文字を残す
        // → 3 右側はキーだけ → 4 道具も番号だけ
        struct Item { std::string key, label; int id; bool on, toolb; };
        std::vector<Item> items;
        for (int i = 0; i < T_COUNT; i++) items.push_back({std::to_string(i + 1), tr->tools[i], i, tool == i, true});
        const char* K = "asthrq";
        const bool on[] = {autoFeed, speed > 1, r.thermal, help, false, false};
        for (int i = 0; i < 6; i++) items.push_back({std::string(1, K[i]), tr->extras[i] + (i == 1 ? std::to_string(speed) : ""), K[i], on[i], false});
        auto text = [](const Item& q, int lv) {
            bool shortened = q.toolb ? lv >= 4 && !q.on : lv >= 3 || (lv == 2 && q.id != 'h' && q.id != 'q');
            return shortened ? q.key : q.key + " " + q.label;
        };
        int lv = 0;
        for (; lv < 4; lv++) {
            int sum = lv ? 0 : int(items.size()) - 1;
            for (auto& q : items) sum += dispWidth(text(q, lv)) + 2;
            if (sum <= t.cols) break;
        }
        buttons.clear();
        std::string s = rgb(48, 24, 18, 15);
        int x = 0;
        for (auto& q : items) {
            std::string label = text(q, lv);
            int n = dispWidth(label) + 2;
            if (x + n > t.cols) break;
            s += q.on ? rgb(48, 214, 108, 32) + rgb(38, 25, 12, 5) + "\x1b[1m" : rgb(48, 46, 34, 28) + (q.toolb ? rgb(38, 235, 200, 160) : rgb(38, 165, 145, 130));
            s += " " + label + " \x1b[22m" + rgb(48, 24, 18, 15);
            buttons.push_back({x, x + n, q.id});
            x += n;
            if (!lv && x < t.cols) { s += " "; x++; }
        }
        s += std::string(size_t(std::max(0, t.cols - x)), ' ');
        if (s != barPrev) {
            barPrev = s;
            t.buf += "\x1b[" + std::to_string(t.rows - 1) + ";1H" + s + "\x1b[0m";
        }
    }
    void status() {
        char b[400];
        std::string s;
        const Log* g = nullptr;
        if (mx >= 0 && my < t.rows - 2) g = w.find(w.held ? w.held : w.pick(w.mouse));
        if (g) {
            V2 q = g->toCell(w.mouse);
            int i = std::clamp(int(std::floor(q.x)), g->first, g->last), j = std::clamp(int(std::floor(q.y)), 0, g->N - 1);
            if (!g->alive(i, j)) for (int d = 0; d < g->N; d++) if (g->alive(i, d)) { j = d; break; }
            float vol = 0, chr = 0, wat = 0;
            for (auto& c : g->c) if (c.alive) { vol += c.vol; chr += c.chr; wat += c.water; }
            const char* st = g->pyro > .004f ? tr->states[0] : chr > vol * .5f ? tr->states[1] : wat > .05f * vol && g->alive(i, j) && g->at(i, j).T > 60 ? tr->states[2] : tr->states[3];
            float T = g->alive(i, j) ? g->at(i, j).T : 0;
            snprintf(b, sizeof b, " %s%s  %s %4.0f°C  %s %3.0f%%  %s %3.0f%%  %s %3.0f%%  %s", tr->species[g->sp], g->stick ? tr->branch : "", tr->here, T, tr->left,
                     std::min(100.f, 100 * (vol + chr) / g->m0), tr->charred, 100 * chr / (vol + chr + .001f), tr->moisture, 100 * wat / (vol + chr + .001f), st);
            s = b;
        } else if (colorHint && w.time < 15) {
            s = std::string(" ") + tr->hint;
        } else {
            const char* arrow = w.windSet > 0 ? "→" : w.windSet < 0 ? "←" : "";
            snprintf(b, sizeof b, " %s %4.1f  %s %2zu  %s %s%.0f  %2.0ffps%s%s | %s", tr->fire, w.power, tr->logs, w.logs.size(), tr->wind, arrow, std::fabs(w.windSet), fps, paused ? "  " : "", paused ? tr->paused : "",
                     right ? tr->toolHelp[T_BLOW] : tr->toolHelp[tool]);
            s = b;
        }
        s = rgb(48, 14, 11, 10) + rgb(38, 200, 180, 160) + fitWidth(s, t.cols - 1) + " ";
        if (s != statPrev) {
            statPrev = s;
            t.buf += "\x1b[" + std::to_string(t.rows) + ";1H" + s + "\x1b[0m";
        }
    }
    bool colorHint = false;
    bool helpShown = false;
    void helpBox() {
        if (!help) {
            if (helpShown) { helpShown = false; t.invalidate(); }
            return;
        }
        helpShown = true;
        int kw = 0;
        for (const char* k : {tr->kL, tr->kR, tr->kW, tr->kH}) kw = std::max(kw, dispWidth(k));
        auto row = [&](const char* k, const char* d) { return " " + fitWidth(k, kw) + "  " + d; };
        const std::string sp = " ";
        const std::string L[] = {
            sp + tr->title, "", row(tr->kL, tr->dL), row(tr->kR, tr->dR), row(tr->kW, tr->dW), row(tr->kH, tr->dH),
            sp + tr->l5, sp + tr->l6, "", sp + tr->tip1, sp + tr->tip2,
        };
        int n = int(std::size(L)), bw = 0, y0 = 2;
        for (auto& l : L) bw = std::max(bw, dispWidth(l) + 2);
        bw = std::min(bw, t.cols - 2);
        for (int i = 0; i < n && y0 + i < t.rows - 2; i++)
            t.buf += "\x1b[" + std::to_string(y0 + i) + ";3H" + rgb(48, 30, 22, 18) + (i ? rgb(38, 225, 205, 180) : rgb(38, 255, 170, 80)) + fitWidth(L[i], bw - 1);
        t.buf += "\x1b[0m";
    }
    void draw() {
        if (t.rows < 6) return;  // 小さすぎる間は描かない
        r.render(w);
        cursor();
        r.finish();
        t.frame(r.out.data(), r.W, r.PH / 2 * 2);
        helpBox();
        bar();
        status();
        t.flush();
    }
    int run() {
        if (!t.start()) { fprintf(stderr, "takibi: %s\n", tr->notty); return 1; }
        if (getenv("TMUX")) colorHint = system("tmux info 2>/dev/null | grep -Eq ' (RGB|Tc): .flag. true'") != 0;
        t.size();
        layout();
        w.reset();
        std::vector<Event> ev;
        const double FT = 1 / 30.0;
        auto next = Clock::now();
        while (!Term::quit) {
            auto t0 = Clock::now();
            if (t.size()) layout();
            if (!paused) for (int i = 0; i < speed; i++) step(1 / 30.f);
            draw();
            next += std::chrono::duration_cast<Clock::duration>(std::chrono::duration<double>(FT));
            if (next < Clock::now()) next = Clock::now();
            do {
                ev.clear();
                double left_ = std::chrono::duration<double>(next - Clock::now()).count();
                t.read(ev, std::max(0, int(left_ * 1000)));
                for (auto& e : ev) e.type == Event::Mouse ? mouse(e) : key(e.key);
            } while (!Term::quit && Clock::now() < next);
            fps = fps * .9 + .1 / std::max(1e-4, since(t0));
        }
        return 0;
    }
};

// ---- 開発用: 端末なしで動かして PPM を書き出す / 速度を測る ----
static void writePPM(const std::string& path, const Renderer& r) {
    FILE* f = fopen(path.c_str(), "wb");
    if (!f) return;
    fprintf(f, "P6\n%d %d\n255\n", r.W, r.PH);
    for (uint32_t c : r.out) { unsigned char q[3] = {uint8_t(c >> 16), uint8_t(c >> 8), uint8_t(c)}; fwrite(q, 1, 3, f); }
    fclose(f);
}
static int shot(int cols, int rows, float secs, float every, const std::string& prefix, bool autoFeed, bool thermal, uint32_t seed) {
    App a;
    a.w.rng.s = seed;
    a.t.cols = cols; a.t.rows = rows;
    a.layout();
    a.w.reset();
    a.autoFeed = autoFeed;
    a.r.thermal = thermal;
    int n = int(secs * 30), ev = std::max(1, int(every * 30));
    for (int i = 1; i <= n; i++) {
        a.step(1 / 30.f);
        if (i % ev) continue;
        a.r.render(a.w);
        a.r.finish();
        char p[300];
        snprintf(p, sizeof p, "%s%04d.ppm", prefix.c_str(), int(a.w.time + .5f));
        writePPM(p, a.r);
        float vol = 0, chr = 0, mt = 0, coal = 0, bt = 0, rad = 0, gt = 0;
        for (auto& g : a.w.logs) for (auto& c : g.c) if (c.alive) { vol += c.vol; chr += c.chr; mt = std::max(mt, c.T); }
        for (float c : a.w.coal) coal += c;
        for (float c : a.w.bedT) bt = std::max(bt, c);
        for (float c : a.w.rad) rad = std::max(rad, c);
        for (float c : a.w.fl.T) gt = std::max(gt, c);
        printf("t=%5.0f logs=%2zu vol=%6.1f chr=%5.1f woodT=%5.0f gasT=%5.0f coal=%5.1f bedT=%5.0f rad=%5.2f power=%5.2f\n", a.w.time, a.w.logs.size(), vol, chr, mt, gt, coal, bt, rad, a.w.power);
    }
    return 0;
}
static int bench(int cols, int rows) {
    App a;
    a.t.cols = cols; a.t.rows = rows;
    a.layout();
    a.w.reset();
    for (int i = 0; i < 300; i++) a.step(1 / 30.f);
    Fluid& f = a.w.fl;
    printf("流体 %dx%d\n", f.W, f.H);
    auto ms = [](int n, auto fn) {
        double best = 1e9;
        for (int k = 0; k < 7; k++) { auto t = Clock::now(); for (int i = 0; i < n; i++) fn(); best = std::min(best, since(t) / n * 1e3); }
        return best;
    };
    const Fluid base = f;
    double ar = ms(20, [&] { f.advectRef(1 / 30.f); });
    f = base;
    double as = ms(20, [&] { f.advectSwar(1 / 30.f); });
    f = base;
    double ap = ms(20, [&] { f.advect(1 / 30.f); });
    f = base;
    double pr = ms(5, [&] { f.sorRef(1.75f, 26); });
    f = base;
    double pp = ms(5, [&] { f.sor(1.75f, 26); });
    printf("移流    float %.3f ms | 64bit SWAR %.3f ms (%.2f 倍) | 採用版 %.3f ms (%.2f 倍)\n", ar, as, ar / as, ap, ar / ap);
    printf("圧力    float %.3f ms | 赤黒分離 %.3f ms (%.2f 倍)\n", pr, pp, pr / pp);
    // 参照実装との一致
    auto err = [&](const std::vector<float>& p, const std::vector<float>& q) { float m = 0; for (size_t i = 0; i < p.size(); i++) m = std::max(m, std::fabs(p[i] - q[i])); return m; };
    f = base; f.advectRef(1 / 30.f); Fluid x = f;
    auto cmp = [&](const char* n) { printf("%s の最大誤差  u %.3f  v %.3f px/s  T %.2f ℃  F %.4f  O %.4f  S %.4f  K %.4f\n", n, err(x.u, f.u), err(x.v, f.v), err(x.T, f.T), err(x.F, f.F), err(x.O, f.O), err(x.S, f.S), err(x.K, f.K)); };
    f = base; f.advectSwar(1 / 30.f); cmp("SWAR  ");
    f = base; f.advect(1 / 30.f); cmp("採用版");
    f = base; f.joinP(); f.sorRef(1.75f, 26); x = f;
    f = base; f.sor(1.75f, 26); f.joinP();
    for (int i = 0; i < f.W; i++) for (int j = 0; j < f.ground[i]; j++) f.p[f.id(i, j)] = x.p[f.id(i, j)];
    printf("圧力の最大誤差  %.6f (最大値 %.3f)\n", err(x.p, f.p), err(x.p, std::vector<float>(x.p.size())));
    // SWAR の色差判定を素朴な実装と突き合わせる
    Rng rng;
    int bad = 0;
    for (int i = 0; i < 2000000; i++) {
        uint64_t p = uint64_t(rng.next()) << 32 | rng.next(), q = p;
        for (int k = 0; k < 8; k++) {
            int v = std::clamp(int(p >> (8 * k) & 255) + (rng.i(0, 20) ? rng.i(-3, 3) : rng.i(-255, 255)), 0, 255);
            q = (q & ~(255ull << (8 * k))) | uint64_t(v) << (8 * k);
        }
        bool d = false;
        for (int k = 0; k < 8; k++) d |= std::abs(int(p >> (8 * k) & 255) - int(q >> (8 * k) & 255)) > 3;
        bad += d != (swar::anyDiffOver(p, q, 3) != 0);
    }
    printf("色差判定の不一致 %d / 2000000\n", bad);
    f = base;
    double st = ms(20, [&] { a.step(1 / 30.f); });
    double rn = ms(10, [&] { a.r.render(a.w); a.r.finish(); });
    size_t bytes = 0; int fr = 0;
    double en = 0;
    for (int i = 0; i < 90; i++) {
        a.step(1 / 30.f); a.r.render(a.w); a.r.finish();
        auto t = Clock::now();
        a.t.buf.clear();
        a.t.frame(a.r.out.data(), a.r.W, a.r.PH / 2 * 2);
        if (i) { en += since(t) * 1e3; bytes += a.t.buf.size(); fr++; }
    }
    printf("1 フレーム: 計算 %.2f ms + 描画 %.2f ms + 差分出力 %.2f ms (%.0f KB)\n", st, rn, en / fr, bytes / 1024.0 / fr);
    return 0;
}

int main(int argc, char** argv) {
    bool autoFeed = false, thermal = false, sh = false, be = false;
    int cols = 120, rows = 42;
    float secs = 60, every = 10;
    uint32_t seed = uint32_t(Clock::now().time_since_epoch().count()) | 1;
    std::string prefix = "shot";
    for (int i = 1; i < argc; i++) {
        std::string s = argv[i];
        auto num = [&] { return i + 1 < argc ? atof(argv[++i]) : 0.0; };
        if (s == "--auto") autoFeed = true;
        else if (s == "--thermal") thermal = true;
        else if (s == "--lang") {
            const Lang* l = i + 1 < argc ? findLang(argv[++i]) : nullptr;
            if (!l) { fputs(tr->usage, stderr); return 1; }
            tr = l;
        }
        else if (s == "--seed") seed = uint32_t(clampf(float(num()), 1, 4e9f));
        else if (s == "--size") { cols = std::clamp(int(num()), 24, 1000); rows = std::clamp(int(num()), 12, 500); }
        else if (s == "--shot") { sh = true; if (i + 1 < argc) prefix = argv[++i]; }
        else if (s == "--secs") secs = float(num());
        else if (s == "--every") every = float(num());
        else if (s == "--bench") be = true;
        else {
            fputs(tr->usage, stdout);
            return s == "--help" || s == "-h" ? 0 : 1;
        }
    }
    if (be) return bench(cols, rows);
    if (sh) return shot(cols, rows, secs, every, prefix, autoFeed, thermal, seed);
    App a;
    a.w.rng.s = seed;
    a.autoFeed = autoFeed;
    a.r.thermal = thermal;
    return a.run();
}
