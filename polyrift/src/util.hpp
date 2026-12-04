// Small shared helpers: vector math, RNG, binary writer/reader, JSON escaping.
#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <random>
#include <string>
#include <vector>

constexpr float PI = 3.14159265f;
constexpr float TAU = 6.28318531f;

struct Vec2 {
    float x = 0, y = 0;
    Vec2() = default;
    Vec2(float x_, float y_) : x(x_), y(y_) {}
    Vec2 operator+(Vec2 o) const { return {x + o.x, y + o.y}; }
    Vec2 operator-(Vec2 o) const { return {x - o.x, y - o.y}; }
    Vec2 operator*(float s) const { return {x * s, y * s}; }
    Vec2& operator+=(Vec2 o) { x += o.x; y += o.y; return *this; }
    Vec2& operator-=(Vec2 o) { x -= o.x; y -= o.y; return *this; }
    Vec2& operator*=(float s) { x *= s; y *= s; return *this; }
    float len2() const { return x * x + y * y; }
    float len() const { return std::sqrt(len2()); }
    Vec2 norm() const {
        float l = len();
        return l > 1e-5f ? Vec2{x / l, y / l} : Vec2{};
    }
    float angle() const { return std::atan2(y, x); }
};

inline Vec2 fromAngle(float a, float r = 1) { return {std::cos(a) * r, std::sin(a) * r}; }
inline float wrapAngle(float a) {
    while (a > PI) a -= TAU;
    while (a < -PI) a += TAU;
    return a;
}
inline float clampf(float v, float lo, float hi) { return v < lo ? lo : (v > hi ? hi : v); }

struct Rng {
    std::mt19937 gen;
    explicit Rng(uint32_t seed) : gen(seed) {}
    float uni() { return (gen() >> 8) * (1.0f / 16777216.0f); }       // [0,1)
    float range(float a, float b) { return a + (b - a) * uni(); }
    int irange(int a, int b) { return a + int(gen() % uint32_t(b - a + 1)); } // inclusive
    bool chance(float p) { return uni() < p; }
};

// Little-endian binary writer used for the world-update packets.
class ByteWriter {
public:
    std::string buf;
    void u8(uint32_t v) { buf.push_back(char(v & 0xff)); }
    void u16(uint32_t v) { u8(v); u8(v >> 8); }
    void u32(uint32_t v) { u8(v); u8(v >> 8); u8(v >> 16); u8(v >> 24); }
    void f32(float f) {
        uint32_t v;
        std::memcpy(&v, &f, 4);
        u32(v);
    }
    void str8(const std::string& s) {
        size_t n = std::min<size_t>(s.size(), 255);
        u8(uint32_t(n));
        buf.append(s.data(), n);
    }
    // A whole number in as few bytes as it needs: seven bits a byte, the top bit says "more follows".
    void var(uint32_t v) {
        while (v >= 0x80) { u8(v | 0x80); v >>= 7; }
        u8(v);
    }
    void setU16(size_t at, uint32_t v) {
        buf[at] = char(v & 0xff);
        buf[at + 1] = char((v >> 8) & 0xff);
    }
};

class ByteReader {
public:
    ByteReader(const uint8_t* p, size_t n) : p_(p), n_(n) {}
    bool ok = true;
    size_t left() const { return n_ - pos_; }
    uint32_t u8() {
        if (pos_ + 1 > n_) { ok = false; return 0; }
        return p_[pos_++];
    }
    uint32_t u16() { uint32_t a = u8(); return a | (u8() << 8); }
    uint32_t u32() { uint32_t a = u16(); return a | (u16() << 16); }
    float f32() {
        uint32_t v = u32();
        float f;
        std::memcpy(&f, &v, 4);
        return f;
    }
    uint32_t var() {  // the counterpart of ByteWriter::var
        uint32_t v = 0;
        for (int shift = 0; shift < 35; shift += 7) {
            const uint32_t b = u8();
            v |= (b & 0x7f) << shift;
            if (!(b & 0x80)) return v;
        }
        ok = false;
        return 0;
    }
    std::string str8() {  // the counterpart of ByteWriter::str8
        const size_t n = u8();
        if (pos_ + n > n_) { ok = false; return ""; }
        std::string s(reinterpret_cast<const char*>(p_ + pos_), n);
        pos_ += n;
        return s;
    }
    std::string rest() {
        std::string s(reinterpret_cast<const char*>(p_ + pos_), n_ - pos_);
        pos_ = n_;
        return s;
    }

private:
    const uint8_t* p_;
    size_t n_, pos_ = 0;
};

// Read the UTF-8 character that starts at s[i]: returns how many bytes it takes (1 to 4) and puts
// its code point in cp, or returns 0 when the bytes there are not well-formed UTF-8. That is
// stricter than "a lead byte followed by continuation bytes": an overlong form (C0 80, E0 80 80),
// a surrogate (ED A0 80) and anything past U+10FFFF are refused as well. It has to be: a browser
// closes its WebSocket the moment a text frame holds any of them, so one such name or chat line
// sent on to the arena would disconnect every player in it.
inline size_t utf8Next(const std::string& s, size_t i, uint32_t& cp) {
    const unsigned char c = (unsigned char)s[i];
    size_t n;
    uint32_t least;  // the smallest code point that needs this many bytes
    if (c < 0x80) { cp = c; return 1; }
    else if (c >= 0xC2 && c <= 0xDF) { n = 2; cp = c & 0x1fu; least = 0x80; }
    else if (c >= 0xE0 && c <= 0xEF) { n = 3; cp = c & 0x0fu; least = 0x800; }
    else if (c >= 0xF0 && c <= 0xF4) { n = 4; cp = c & 0x07u; least = 0x10000; }
    else return 0;  // a continuation byte on its own, or a byte no UTF-8 text contains
    if (i + n > s.size()) return 0;
    for (size_t k = 1; k < n; k++) {
        const unsigned char x = (unsigned char)s[i + k];
        if ((x >> 6) != 2) return 0;
        cp = (cp << 6) | (x & 0x3fu);
    }
    if (cp < least || cp > 0x10ffff || (cp >= 0xd800 && cp <= 0xdfff)) return 0;
    return n;
}

// Text on its way into a JSON message. Quotes and backslashes are escaped and control characters
// become spaces. A byte that is not well-formed UTF-8 becomes '?': names and chat are cleaned
// when they arrive (below), and this is the second lock on the same door, because one bad byte in
// a text frame costs everyone who receives it their connection.
inline std::string jsonEscape(const std::string& s) {
    std::string o;
    o.reserve(s.size() + 2);
    for (size_t i = 0; i < s.size();) {
        uint32_t cp = 0;
        const size_t n = utf8Next(s, i, cp);
        if (n == 0) { o += '?'; i++; continue; }
        if (n > 1) o.append(s, i, n);
        else if (cp == '"') o += "\\\"";
        else if (cp == '\\') o += "\\\\";
        else if (cp < 0x20) o += ' ';
        else o.push_back(char(cp));
        i += n;
    }
    return o;
}

// Trim a player-supplied name to a safe, valid UTF-8 string of limited length.
inline std::string sanitizeName(const std::string& in, size_t maxChars = 18) {
    std::string out;
    size_t i = 0, chars = 0;
    while (i < in.size() && chars < maxChars) {
        uint32_t cp = 0;
        const size_t n = utf8Next(in, i, cp);
        if (n == 0) break;  // not UTF-8 from here on: the name ends at the last good character
        if (n == 1 && cp < 0x20) { i++; continue; }
        out.append(in, i, n);
        i += n;
        chars++;
    }
    size_t a = out.find_first_not_of(' ');
    if (a == std::string::npos) return "";
    size_t b = out.find_last_not_of(' ');
    return out.substr(a, b - a + 1);
}

// One line of chat: well-formed UTF-8 (see utf8Next) of limited length, without control characters, without the
// invisible and text-direction characters that can hide or scramble a line, and with runs of
// spaces squeezed to one.
inline std::string sanitizeChat(const std::string& in, size_t maxChars = 80) {
    std::string out;
    size_t i = 0, chars = 0;
    bool space = true;  // (so leading spaces are dropped)
    while (i < in.size() && chars < maxChars) {
        uint32_t cp = 0;
        const size_t n = utf8Next(in, i, cp);
        if (n == 0) break;  // not UTF-8 from here on: the line ends at the last good character
        const bool control = cp < 0x20 || (cp >= 0x7f && cp < 0xa0);
        const bool hidden = (cp >= 0x200b && cp <= 0x200f) || (cp >= 0x202a && cp <= 0x202e) || (cp >= 0x2060 && cp <= 0x2069) ||
                            cp == 0xfeff || cp == 0x00ad;
        const bool blank = cp == ' ' || cp == 0xa0 || cp == 0x3000 || control;  // a control character counts as a space
        if (hidden || (blank && space)) { i += n; continue; }
        if (blank) out.push_back(' ');
        else out.append(in, i, n);
        space = blank;
        i += n;
        chars++;
    }
    while (!out.empty() && out.back() == ' ') out.pop_back();
    return out;
}
