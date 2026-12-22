// arm64_x87 N [SEED] [FILE]    compares every variant with the model on FILE and on N random inputs of each of four kinds
//                              for each formula and precision, then times them. N = 0: time only.
// FILE: records of 80 bytes, little endian: the formula (0 follow, 1 orbit) as a 32-bit integer, then the 19 floats.
#define _CRT_SECURE_NO_WARNINGS
#include "doubles.hpp"
#include "integers.hpp"
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>
#if defined(__APPLE__)
#include <pthread/qos.h>
#endif
#if defined(_MSC_VER)
#define NOINLINE __declspec(noinline)
#else
#define NOINLINE __attribute__((noinline))
#endif
using std::uint32_t; using std::uint64_t;
using Fast = bool (*)(const float *, float *);
using Full = void (*)(const float *, float *);

#if WITH_IVP
void ivp_precision(int bits);
void ivp_follow(const float *in, float *out);
void ivp_orbit(const float *in, float *out);
x87_float80_t ivp_op(bool root, x87_float80_t a);
#endif
#if WITH_MASM
extern "C" void x87_follow_kernel(const float *in, float *out, unsigned short control);
extern "C" void x87_orbit_kernel(const float *in, float *out, unsigned short control);
template <int K, int P> NOINLINE void unit(const float *in, float *out) {
    (K ? x87_orbit_kernel : x87_follow_kernel)(in, out, P == 64 ? 0x037f : 0x007f);
}
#endif

template <int K, int P> NOINLINE void model(const float *in, float *out) {
    K ? orbit_model(LibX87(P), in, out) : follow_model(LibX87(P), in, out);
}
template <int K, int P> bool integers(const float *in, float *out) {
    Integers<P> x;
    K ? orbit_model<Integers<P> &>(x, in, out) : follow_model<Integers<P> &>(x, in, out);
    return !x.bad;
}
// What a program would call: the fast way, and the model where that one gives up.
template <int K, int P, Fast fast> NOINLINE void with_model(const float *in, float *out) {
    if (!fast(in, out)) [[unlikely]] model<K, P>(in, out);
}

struct Variant { const char *name; Full run; Fast fast; bool plain; };   // plain: writes the unchecked result too
template <int K, int P> std::vector<Variant> variants() {
    std::vector<Variant> v;
#if WITH_IVP
    v.push_back({"model, IVP", K ? ivp_orbit : ivp_follow, nullptr, false});
#endif
    v.push_back({"model, libx87", model<K, P>, nullptr, false});
#if WITH_MASM
    v.push_back({"x87 instructions", unit<K, P>, nullptr, false});
#endif
    v.push_back({"integers", with_model<K, P, integers<K, P>>, integers<K, P>, false});
    if constexpr (P == 64) {
        v.push_back({"double, cert.h", with_model<K, P, K ? orbit_cert : follow_cert>, K ? orbit_cert : follow_cert, false});
        v.push_back({"double, interval", with_model<K, P, K ? orbit_interval : follow_interval>, K ? orbit_interval : follow_interval, true});
    } else
        v.push_back({"float", with_model<K, P, K ? orbit_float : follow_float>, K ? orbit_float : follow_float, true});
    return v;
}

static uint64_t state;
static uint64_t bits() {   // splitmix64
    uint64_t z = state += 0x9e3779b97f4a7c15;
    z = (z ^ z >> 30) * 0xbf58476d1ce4e5b9;
    z = (z ^ z >> 27) * 0x94d049bb133111eb;
    return z ^ z >> 31;
}
static float raw(uint64_t b) { return std::bit_cast<float>(uint32_t(b)); }
static float range(float lo, float hi) { return lo + (hi - lo) * float(bits() >> 40) * 0x1p-24f; }
static float number(int e) { return std::ldexp(float(1 + (bits() >> 41) * 0x1p-23), e) * (bits() & 1 ? 1 : -1); }   // 24 random bits
static float power(int e) { return std::ldexp(bits() & 1 ? 1.0f : -1.0f, e); }
static int upto(int n) { return int(bits() % unsigned(n)); }

static void ordinary(int k, float *in) {   // the game's ranges
    if (!k) {
        in[0] = range(0.1f, 40);
        for (int j = 0; j < 3; ++j) {
            in[1 + j] = range(0, 20);
            in[4 + j] = range(0, 1);
            in[7 + j] = range(-5, 5);
            in[10 + j] = range(-2000, 2000);
            in[13 + j] = range(-60, 60);
            in[16 + j] = range(-2, 2);
        }
        return;
    }
    float s = 0, t = 0, q[4];
    for (int j = 0; j < 3; ++j) in[j] = range(-1, 1), s += in[j] * in[j];
    for (int j = 0; j < 3; ++j) in[j] *= 2 / std::sqrt(s);
    for (float &v : q) v = range(-1, 1), t += v * v;
    for (float &v : q) v /= std::sqrt(t);
    const float x = q[0], y = q[1], z = q[2], w = q[3];
    const float m[16] = {1 - 2 * (y * y + z * z), 2 * (x * y + z * w), 2 * (x * z - y * w), 0,
                         2 * (x * y - z * w), 1 - 2 * (x * x + z * z), 2 * (y * z + x * w), 0,
                         2 * (x * z + y * w), 2 * (y * z - x * w), 1 - 2 * (x * x + y * y), 0,
                         0, 0, 0, 1};
    std::memcpy(in + 3, m, 64);
}
static const uint32_t Special[] = {
    0, 0x80000000, 1, 0x80000001, 0x007fffff, 0x807fffff, 0x00800000, 0x80800000, 0x3f800000, 0xbf800000,
    0x40000000, 0xc0000000, 0x7f7fffff, 0xff7fffff, 0x7f800000, 0xff800000, 0x7fc00000, 0xffc00000, 0x7f800001, 0xff800001,
    0x7fbfffff, 0x7fffffff, 0xffffffff, 0x3f7fffff, 0x33800000, 0x5f000000, 0x20000000, 0x1f800000};
static void mixed(int, float *in) {   // each number special, near 1, a moderate exponent, finite with any exponent, or a tiny one
    for (int j = 0; j < 19; ++j) {
        const uint64_t b = bits(), sign = b & 0x80000000;
        switch (bits() % 8) {
        case 0: in[j] = raw(Special[b % (sizeof Special / 4 - (b >> 40) % 8)]); break;
        case 1: in[j] = raw((b & 0x807fffff) | 0x3f800000); break;
        case 2: in[j] = raw((b & 0x7fffff) | sign | (1 + (b >> 32) % 254) << 23); break;
        case 3: in[j] = raw((b & 0x7fffff) | sign | (1 + (b >> 32) % 60) << 23); break;
        case 4: in[j] = raw(b & 0x807fffff & ~(b >> 32 & 0x7fffff)); break;
        default: in[j] = raw((b & 0x7fffff) | sign | (112 + (b >> 32) % 32) << 23);
        }
    }
}
static void halfway(int k, float *in) {   // built so that a rounding to 24 or 64 bits is a tie, or a hair away from one
    const bool low = !upto(4);   // a quarter of them at the bottom of the float range, denormal results included
    if (k) {   // the matrix copies, or adds a power of two that is half a unit; the lengths' squares are far apart
        for (int j = 0; j < 19; ++j) in[j] = 0;
        const int a = upto(3), g = upto(36), e = low ? -62 : 0;
        for (int j = 0; j < 3; ++j) {
            in[j] = upto(3) ? number(e - upto(2) * g) : power(e - g);
            in[3 + 4 * j + (j + a) % 3] = upto(2) ? 1.0f : number(0);
        }
        if (!upto(8)) {   // length 2, or as good as
            for (int j = 0; j < 3; ++j) {
                in[j] = j == a ? power(1) : upto(2) ? 0 : power(-upto(149));
                in[3 + 4 * j + (j + a) % 3] = 1;
            }
        } else if (upto(2)) {
            const int r = upto(3), c = upto(3), q = (r + 1) % 3;
            in[3 + 4 * r + c] = 1;
            in[q] = power(std::ilogb(in[r]) - 24 + upto(2));
            in[3 + 4 * q + c] = upto(4) ? 1.0f : 1.0f + 0x1p-23f;
        }
        return;
    }
    // 0.001f is 8589935 * 2^-33: 3 times it is a 25-bit number, a tie
    in[0] = upto(2) ? std::ldexp(3.0f, upto(8) - 4) : number(upto(5));
    const float c = in[0] * Milli;
    const int shift = low ? 60 : 0;
    for (int j = 0; j < 3; ++j) {
        const int e = (low ? -135 : 0) + upto(12), half = (e > -126 ? e : -126) - 24;
        // the stored force near a power of two, or itself a tie; the target, where the sum ends; delta * damping, half a
        // unit of it or one; and a hair more, down to far below 64 bits
        in[1 + j] = std::ldexp(upto(3) ? power(upto(5) - 2) / c : power(upto(20) - 10), -shift);
        in[10 + j] = upto(4) ? number(e) : power(e);
        const int g = upto(12) - 6 - shift;
        in[16 + j] = power(g);
        in[4 + j] = power(half - g + upto(2));
        const int p = half - upto(70) + shift;
        in[13 + j] = upto(8) ? number(p) : 0;
        in[7 + j] = upto(3) ? 0 : upto(2) ? power(p - 20 - upto(50)) : in[13 + j];
    }
}

struct Tally { uint64_t number, payload, refused, guess; };
static bool nan(uint32_t b) { return (b & 0x7fffffff) > 0x7f800000; }
static void show(const char *name, const float *in, const uint32_t *want, const uint32_t *got) {
    std::printf("  DIFFERENT %s:", name);
    for (int j = 0; j < 19; ++j) std::printf(" %08x", std::bit_cast<uint32_t>(in[j]));
    std::printf("\n    want %08x %08x %08x got %08x %08x %08x\n", want[0], want[1], want[2], got[0], got[1], got[2]);
}

template <int K, int P> void compare(uint64_t n, const std::vector<float> &file, uint64_t seed) {
    const auto all = variants<K, P>();
    void (*const make[])(int, float *) = {nullptr, ordinary, [](int, float *in) { for (int j = 0; j < 19; ++j) in[j] = raw(bits()); }, mixed, halfway};
    const char *const kind[] = {"recorded", "ordinary", "any bits", "mixed", "halfway"};
#if WITH_IVP
    ivp_precision(P);
#endif
    for (int g = 0; g < 5; ++g) {
        const uint64_t count = g ? n : file.size() / 19;
        std::vector<Tally> tally(all.size());
        Hits hits{}; uint64_t nans = 0, zero = 0, tiny = 0, infinite = 0, two = 0;
        state = seed * 1000003 + g;
        for (uint64_t i = 0; i < count; ++i) {
            float in[19]; if (g) make[g](K, in); else std::memcpy(in, &file[i * 19], sizeof in);
            uint32_t want[3]; all[0].run(in, reinterpret_cast<float *>(want));
            bool any_nan = false;
            for (uint32_t w : want) {
                const uint32_t m = w & 0x7fffffff;
                nans += nan(w); any_nan |= nan(w); zero += !m; tiny += m && m < 0x800000; infinite += m == 0x7f800000;
            }
            { Integers<P, true> x; x.hits = &hits; float o[3], q[3];
              K ? orbit_model<Integers<P, true> &>(x, in, o) : follow_model<Integers<P, true> &>(x, in, o);
              if (K) {
                  rotate(in, q);
                  two += !std::memcmp(q, o, 12) && double(q[0]) * q[0] + double(q[1]) * q[1] + double(q[2]) * q[2] == 4;
              } }
            for (size_t v = 1; v < all.size(); ++v) {
                uint32_t got[3]; all[v].run(in, reinterpret_cast<float *>(got));
                bool number = false, payload = false;
                for (int k = 0; k < 3; ++k) if (got[k] != want[k]) (nan(got[k]) && nan(want[k]) ? payload : number) = true;
                if (number && tally[v].number < 3) show(all[v].name, in, want, got);
                tally[v].number += number; tally[v].payload += payload && !number;
                if (float o[3]; all[v].fast && !all[v].fast(in, o)) { ++tally[v].refused; tally[v].guess += !any_nan && std::memcmp(o, want, 12); }
            }
        }
        std::printf("%s %d bits, %-8s %11llu inputs | results: NaN %llu zero %llu denormal %llu infinite %llu length 2 %llu",
                    K ? "orbit " : "follow", P, kind[g], (unsigned long long)count, (unsigned long long)nans, (unsigned long long)zero,
                    (unsigned long long)tiny, (unsigned long long)infinite, (unsigned long long)two);
        std::printf(" | ties: 24 bits %llu, 64 bits %llu, float store %llu, denormal store %llu\n",
                    hits.tie24, hits.tie64, hits.store_tie, hits.tiny_store);
        for (size_t v = 1; v < all.size(); ++v) {
            std::printf("    %-17s differ %llu, only a NaN's bits %llu", all[v].name, (unsigned long long)tally[v].number, (unsigned long long)tally[v].payload);
            if (all[v].fast) std::printf(" | left to the model %llu", (unsigned long long)tally[v].refused);
            if (all[v].plain) std::printf(", where the unchecked number is wrong %llu", (unsigned long long)tally[v].guess);
            std::puts("");
        }
    }
}

// The root and 1 / m alone, half of the operands built to lie next to a halfway case.
template <int P> void primitives(uint64_t n) {
#if WITH_IVP
    ivp_precision(P);
#endif
    Hits hits{}; Integers<P, true> x; x.hits = &hits; uint64_t bad = 0; state = 77;
    for (uint64_t i = 0; i < n; ++i) for (int root = 0; root < 2; ++root) {
        uint64_t s = bits() | uint64_t{1} << 63; int e = upto(200) - 100;
        if (i & 1) {   // q + 1/2 for a P-bit q: its square, or its reciprocal, cut to 64 bits, and up to one unit away
            const uint64_t q = P == 64 ? s : (s >> 40 << 40) | uint64_t{1} << 39, half = P == 64;
            auto p = x87_fast_mul64(q, q); if (half) { p.lo += q; p.hi += p.lo < q; }
            uint64_t r;
            s = root ? (p.hi >> 63 ? p.hi : p.hi << 1 | p.lo >> 63) : x87_fast_div128(uint64_t{1} << 62, 0, q | uint64_t{1} << 63, &r);
            if (root) e = 2 * upto(50) + int(p.hi >> 63);
            s += uint64_t(upto(3) - 1); if (!(s >> 63)) s = root ? uint64_t{1} << 63 : s << 1;
        }
        const x87_float80_t a = x87_from_bits(uint16_t(e + 0x3fff), s);
        const auto r = root ? x.sqrt({s, e, 0}) : x.div({uint64_t{1} << 63, 0, 0}, {s, e, 0});
#if WITH_IVP
        const x87_float80_t w = ivp_op(root, a);
#else
        const x87_ctx_t c = LibX87(P).c;
        const x87_float80_t w = root ? x87_sqrt_slow(c, a) : x87_div_slow(c, x87_from_f32(1), a);
#endif
        bad += w.sig != r.s || w.se != uint16_t(r.e + 0x3fff);
    }
    std::printf("root and 1 / m alone, %d bits: %llu of each, differ %llu, ties %llu\n",
                P, (unsigned long long)n, (unsigned long long)bad, hits.tie24 + hits.tie64);
}

static volatile uint32_t Nothing = 0;   // the compiler cannot know that it is 0

template <int K, int P> void time_all(const std::vector<float> &file, uint64_t seed) {
    const auto all = variants<K, P>();
#if WITH_IVP
    ivp_precision(P);
#endif
    constexpr int Block = 4096, Repeat = 41;
    std::vector<float> in(Block * 19); state = seed;
    const size_t have = file.size() / 19;   // drawn from the whole file
    for (size_t i = 0; i < Block; ++i) {
        if (have) std::memcpy(&in[i * 19], &file[bits() % have * 19], 76); else ordinary(K, &in[i * 19]);
    }
    std::vector<double> t[2][8];
    float sink = 0;
    const uint32_t nothing = Nothing;
    for (int r = 0; r < Repeat; ++r) for (size_t v = 0; v < all.size(); ++v) for (int chained = 0; chained < 2; ++chained) {
        float out[3]{};
        const auto a = std::chrono::steady_clock::now();
        for (int i = 0; i < Block * 4; ++i) {
            const float *at = &in[i % Block * 19];
            if (chained) {   // where the input lies depends on all of the last result
                uint32_t o[3]; std::memcpy(o, out, sizeof o);
                at += (o[0] ^ o[1] ^ o[2]) & nothing;
            } else
                sink += out[0];
            all[v].run(at, out);
        }
        t[chained][v].push_back(std::chrono::duration<double, std::nano>(std::chrono::steady_clock::now() - a).count() / (Block * 4));
        sink += out[1];
    }
    std::printf("%s %d bits, ns a call, median (least)%s\n", K ? "orbit " : "follow", P, file.empty() ? ", made-up inputs" : ", recorded inputs");
    for (size_t v = 0; v < all.size(); ++v) {
        for (auto &s : t) std::sort(s[v].begin(), s[v].end());
        std::printf("    %-17s one by one %6.1f (%.1f)   chained %6.1f (%.1f)\n",
                    all[v].name, t[0][v][Repeat / 2], t[0][v][0], t[1][v][Repeat / 2], t[1][v][0]);
    }
    if (sink == 12345) std::puts("");
}

int main(int argc, char **argv) {
    if (argc < 2) { std::puts("arm64_x87 N [SEED] [FILE]"); return 2; }
    const uint64_t n = std::strtoull(argv[1], nullptr, 10), seed = argc > 2 ? std::strtoull(argv[2], nullptr, 10) : 1;
    std::vector<float> file[2];
    if (argc > 3) {
        std::FILE *f = std::fopen(argv[3], "rb"); if (!f) { std::puts("no such file"); return 2; }
        uint32_t k; float in[19];
        while (std::fread(&k, 4, 1, f) == 1 && std::fread(in, 4, 19, f) == 19) file[k & 1].insert(file[k & 1].end(), in, in + 19);
        std::fclose(f);
    }
#if defined(__APPLE__)
    pthread_set_qos_class_self_np(QOS_CLASS_USER_INTERACTIVE, 0);   // or it may land on an efficiency core
#endif
    std::printf("reference: %s; long double has %d bits\n", variants<0, 64>()[0].name, LDBL_MANT_DIG);
    if (n) {
        compare<0, 64>(n, file[0], seed); compare<0, 24>(n, file[0], seed); compare<1, 64>(n, file[1], seed); compare<1, 24>(n, file[1], seed);
        primitives<64>(n); primitives<24>(n);
    }
    time_all<0, 64>(file[0], seed); time_all<0, 24>(file[0], seed); time_all<1, 64>(file[1], seed); time_all<1, 24>(file[1], seed);
}
