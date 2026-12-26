#pragma once
// 端末: raw モード・マウス・差分描画
#include <cerrno>
#include <csignal>
#include <cstdlib>
#include <poll.h>
#include <string>
#include <sys/ioctl.h>
#include <termios.h>
#include <unistd.h>
#include "swar.hpp"

struct Event {
    enum { Key, Mouse } type;
    int key = 0;      // 文字、または 1000 台の特殊キー
    int b = 0, x = 0, y = 0;
    bool press = false, motion = false;
};
enum { KEY_UP = 1000, KEY_DOWN, KEY_RIGHT, KEY_LEFT };

struct Term {
    static inline termios old{};
    static inline bool active = false;
    static inline volatile sig_atomic_t quit = 0;
    int cols = 80, rows = 24;
    std::string buf, in;
    std::vector<uint64_t> prev;
    size_t bytes = 0;

    static void raw(const char* s, size_t n) {
        while (n) {
            ssize_t k = ::write(1, s, n);
            if (k < 0) {
                if (errno == EINTR && !quit) continue;
                if (errno == EAGAIN) { pollfd p{1, POLLOUT, 0}; ::poll(&p, 1, 100); if (!quit) continue; }
                return;
            }
            s += k; n -= size_t(k);
        }
    }
    static void restore() {
        if (!active) return;
        active = false;
        static const char s[] = "\x1b[?2026l\x1b[?1006l\x1b[?1003l\x1b[?1002l\x1b[?1000l\x1b[0m\x1b[?7h\x1b[?25h\x1b[?1049l";
        ssize_t r = ::write(1, s, sizeof s - 1);
        (void)r;
        tcsetattr(0, TCSAFLUSH, &old);
    }
    bool start() {
        if (!isatty(0) || !isatty(1) || tcgetattr(0, &old)) return false;
        termios t = old;
        cfmakeraw(&t);
        t.c_cc[VMIN] = 0; t.c_cc[VTIME] = 0;
        tcsetattr(0, TCSAFLUSH, &t);
        active = true;
        std::atexit(restore);
        struct sigaction sa{};
        sa.sa_handler = [](int) { quit = 1; };
        for (int s : {SIGINT, SIGTERM, SIGHUP}) sigaction(s, &sa, nullptr);
        signal(SIGPIPE, SIG_IGN);
        std::string s = "\x1b[?1049h\x1b[?25l\x1b[?7l\x1b[2J\x1b[?1000h\x1b[?1002h\x1b[?1003h\x1b[?1006h";
        raw(s.data(), s.size());
        return true;
    }
    bool size() {  // 変化したら true
        winsize w{};
        if (ioctl(1, TIOCGWINSZ, &w) || !w.ws_col || !w.ws_row) return false;
        if (std::min<int>(w.ws_col, 1000) == cols && std::min<int>(w.ws_row, 500) == rows) return false;
        cols = std::min<int>(w.ws_col, 1000); rows = std::min<int>(w.ws_row, 500);
        return true;
    }
    void invalidate() { prev.assign(prev.size(), ~0ull); }

    // 上下 2 ピクセルを ▀ 1 文字に。前フレームとの差が小さいセルは送らない
    void frame(const uint32_t* px, int w, int h) {
        int R = h / 2;
        if (prev.size() != size_t(w) * R) { prev.assign(size_t(w) * R, ~0ull); buf += "\x1b[0m\x1b[2J"; }
        uint32_t fg = ~0u, bg = ~0u;
        for (int y = 0; y < R; y++) {
            int cur = -2;
            const uint32_t *a = px + size_t(2 * y) * w, *b = a + w;
            uint64_t* pv = &prev[size_t(y) * w];
            for (int x = 0; x < w; x++) {
                uint64_t c = uint64_t(a[x]) << 32 | b[x];
                if (!swar::anyDiffOver(c, pv[x], 3)) continue;  // 6 チャンネルを一括判定
                pv[x] = c;
                char tmp[80], *o = tmp;
                if (cur != x) {
                    *o++ = '\x1b'; *o++ = '[';
                    o += std::to_string(y + 1).copy(o, 6);
                    *o++ = ';';
                    o += std::to_string(x + 1).copy(o, 6);
                    *o++ = 'H';
                }
                auto sgr = [&](char k, uint32_t v) {
                    std::memcpy(o, "\x1b[38;2;", 7);
                    o[2] = k; o += 7;
                    o = swar::putDec(o, v >> 16 & 255);
                    o = swar::putDec(o, v >> 8 & 255);
                    o = swar::putDec(o, v & 255);
                    o[-1] = 'm';
                };
                if (bg != b[x]) { sgr('4', b[x]); bg = b[x]; }
                if (a[x] == b[x]) *o++ = ' ';
                else {
                    if (fg != a[x]) { sgr('3', a[x]); fg = a[x]; }
                    std::memcpy(o, "\u2580", 3);
                    o += 3;
                }
                buf.append(tmp, size_t(o - tmp));
                cur = x + 1;
            }
        }
    }
    void flush() {
        if (buf.empty()) return;
        std::string s = "\x1b[?2026h" + buf + "\x1b[0m\x1b[?2026l";
        bytes = s.size();
        raw(s.data(), s.size());
        buf.clear();
    }

    // 入力を最大 ms ミリ秒待って読む
    void read(std::vector<Event>& ev, int ms) {
        pollfd p{0, POLLIN, 0};
        int r = ::poll(&p, 1, ms);
        if (r > 0) {
            char b[4096];
            ssize_t n = ::read(0, b, sizeof b);
            if (n > 0) in.append(b, size_t(n));
            else if (n == 0 || (p.revents & (POLLHUP | POLLERR | POLLNVAL)) || (errno != EINTR && errno != EAGAIN)) quit = 1;
        }
        size_t i = 0;
        while (i < in.size()) {
            if (in[i] != '\x1b') { ev.push_back({Event::Key, (unsigned char)in[i]}); i++; continue; }
            if (i + 1 >= in.size()) { if (r > 0) break; i++; continue; }  // 単独 ESC
            if (in[i + 1] == ']' || in[i + 1] == 'P') {  // 端末からの応答 (OSC/DCS) は終端まで捨てる
                size_t a = in.find('\a', i), b = in.find("\x1b\\", i + 2);
                if (a == in.npos && b == in.npos) { if (in.size() - i > 4096) { i = in.size(); continue; } break; }
                i = a < b ? a + 1 : b + 2;
                continue;
            }
            if (in[i + 1] != '[' && in[i + 1] != 'O') { i += 2; continue; }  // Alt+文字 は無視
            size_t e = i + 2;
            while (e < in.size() && !(in[e] >= 0x40 && in[e] <= 0x7e)) e++;
            if (e >= in.size()) { if (in.size() - i > 64) { i += 2; continue; } break; }
            if (in[i + 1] == '[' && e == i + 2 && in[e] == 'M') {  // 旧形式のマウス報告は読み飛ばす
                if (e + 3 >= in.size()) break;
                i = e + 4;
                continue;
            }
            if (in[i + 2] == '<') {
                int b = 0, x = 0, y = 0, n = 0;
                if ((in[e] == 'M' || in[e] == 'm') && sscanf(in.c_str() + i + 3, "%d;%d;%d%n", &b, &x, &y, &n) == 3 && i + 3 + size_t(n) == e) {
                    Event v{Event::Mouse};
                    v.b = b; v.x = x - 1; v.y = y - 1;
                    v.press = in[e] == 'M'; v.motion = b & 32;
                    ev.push_back(v);
                }
            } else if (in[e] >= 'A' && in[e] <= 'D') ev.push_back({Event::Key, KEY_UP + in[e] - 'A'});
            i = e + 1;
        }
        in.erase(0, i);
    }
};

// UTF-8 の 1 文字を読み、バイト数と表示幅を返す(漢字・かな・ハングルは 2 桁、他は 1 桁)
struct Glyph { int bytes, width; };
inline Glyph glyph(const std::string& s, size_t i) {
    unsigned char c = s[i];
    int n = c < 0x80 ? 1 : c < 0xe0 ? 2 : c < 0xf0 ? 3 : 4;
    uint32_t u = n == 1 ? c : c & (0xff >> (n + 1));
    for (int k = 1; k < n && i + k < s.size(); k++) u = u << 6 | (s[i + k] & 0x3f);
    bool wide = (u >= 0x1100 && u <= 0x115f) || (u >= 0x2e80 && u <= 0xa4cf) || (u >= 0xac00 && u <= 0xd7a3) ||
                (u >= 0xf900 && u <= 0xfaff) || (u >= 0xfe30 && u <= 0xfe6f) || (u >= 0xff00 && u <= 0xff60) || (u >= 0xffe0 && u <= 0xffe6);
    return {n, wide ? 2 : 1};
}
inline int dispWidth(const std::string& s) {
    int w = 0;
    for (size_t i = 0; i < s.size();) { Glyph g = glyph(s, i); w += g.width; i += g.bytes; }
    return w;
}
inline std::string fitWidth(const std::string& s, int max) {
    int w = 0;
    size_t i = 0;
    while (i < s.size()) {
        Glyph g = glyph(s, i);
        if (w + g.width > max) break;
        w += g.width; i += g.bytes;
    }
    return s.substr(0, i) + std::string(size_t(std::max(0, max - w)), ' ');
}
