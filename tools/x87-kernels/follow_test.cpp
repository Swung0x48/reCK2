// x87_follow (follow.inc) against the same arithmetic on the software model, bit for bit, and the time of each
// (docs/measurements/x87-vendors.md).
//
//     x87_follow_test [random inputs of each kind] [file of recorded inputs: 20 floats each]

#include <reck2/x87/ops.hpp>

#include <algorithm>
#include <chrono>
#include <cinttypes>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iterator>
#include <vector>

#if defined(_MSC_VER)
extern "C" void x87_follow(const float* in, float* out, unsigned short control);
#else
extern "C" __attribute__((ms_abi)) void x87_follow(const float* in, float* out, unsigned short control);
#endif

namespace {

using namespace reck2::x87;
using Bits = std::uint32_t;

// The operations of follow.inc; a memory operand keeps a signalling NaN (arg_f32), fld does not (ld_f32).
void model(x87_prec_t precision, const Bits* in, Bits* out) {
    const x87_ctx_t c = x87_ctx_make(precision, X87_ROUND_NEAREST);
    const F80 time = x87_mul(c, ld_f32(in[0]), arg_f32(in[1]));
    for (int k = 0; k < 3; ++k) {
        const Bits force = st_f32(x87_mul(c, time, arg_f32(in[2 + k])));
        const F80 pull = x87_mul(c, x87_sub(c, ld_f32(in[14 + k]), arg_f32(in[8 + k])), arg_f32(force));
        const F80 damp = x87_mul(c, ld_f32(in[17 + k]), arg_f32(in[5 + k]));
        out[k] = st_f32(x87_add(c, x87_add(c, pull, damp), arg_f32(in[11 + k])));
    }
}
void kernel(const Bits* in, Bits* out, unsigned short control) {
    float a[20];
    float r[3];
    std::memcpy(a, in, sizeof a);
    x87_follow(a, r, control);
    std::memcpy(out, r, sizeof r);
}

struct Rng {
    std::uint64_t s;
    std::uint64_t next() {
        std::uint64_t z = (s += 0x9E3779B97F4A7C15);
        z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9;
        z = (z ^ (z >> 27)) * 0x94D049BB133111EB;
        return z ^ (z >> 31);
    }
    Bits between(double lo, double hi) {
        return std::bit_cast<Bits>(static_cast<float>(lo + (hi - lo) * (static_cast<double>(next() >> 11) / 9007199254740992.0)));
    }
};

template <class F> void time_of(const char* what, F f) {   // a chain: each result feeds the next call
    float start[20] = {3.78787875f, 0.001f, 5, 0.8f, 5, 0.5f, 0.3f, 0.5f, 0, 0, 0, -183.75f, 55.24f, -197.24f, -0.79f, -4.47f, -2.54f, -0.03f, -0.02f, -0.09f};
    Bits in[20];
    std::memcpy(in, start, sizeof in);
    std::vector<double> t;
    for (int r = 0; r < 25; ++r) {
        const auto a = std::chrono::steady_clock::now();
        for (int i = 0; i < 20000; ++i) {
            Bits o[3];
            f(in, o);
            in[17] = std::bit_cast<Bits>(std::bit_cast<float>(o[0]) + 183.7f);
        }
        t.push_back(std::chrono::duration<double, std::nano>(std::chrono::steady_clock::now() - a).count() / 20000);
    }
    std::sort(t.begin(), t.end());
    std::printf("  %s: median %.1f ns a call, least %.1f\n", what, t[12], t[0]);
}

}  // namespace

int main(int argc, char** argv) {
    const std::uint64_t n = argc > 1 ? std::strtoull(argv[1], nullptr, 10) : 1000000;
    std::vector<char> file;
    if (argc > 2) {
        std::ifstream f(argv[2], std::ios::binary);
        file.assign(std::istreambuf_iterator<char>(f), {});
        if (file.empty()) return std::fprintf(stderr, "cannot read the recorded inputs\n"), 2;
    }
    std::uint64_t wrong = 0;
    for (const x87_prec_t precision : {X87_PREC_24, X87_PREC_53, X87_PREC_64}) {
        const unsigned short control = precision == X87_PREC_64 ? 0x037F : precision == X87_PREC_53 ? 0x027F : 0x007F;
        std::uint64_t digest = 0;
        const auto check = [&](const char* kind, std::uint64_t count, auto input) {
            std::uint64_t differ = 0, nan_bits = 0, nans = 0;
            for (std::uint64_t i = 0; i < count; ++i) {
                Bits in[20], a[3], b[3];
                input(i, in);
                model(precision, in, a);
                kernel(in, b, control);
                bool number = false, payload = false;
                for (int k = 0; k < 3; ++k) {
                    const bool nan = (a[k] << 1) > 0xFF000000 && (b[k] << 1) > 0xFF000000;
                    nans += nan;
                    if (a[k] != b[k]) (nan ? payload : number) = true;
                    digest = (digest ^ b[k]) * 0x9FB21C651E98DF25;
                    digest ^= digest >> 32;
                }
                if (number && differ++ == 0) std::printf("  first: model %08x %08x %08x kernel %08x %08x %08x\n", a[0], a[1], a[2], b[0], b[1], b[2]);
                nan_bits += payload;
            }
            wrong += differ + nan_bits;
            std::printf("  %s: %" PRIu64 " inputs, %" PRIu64 " with a differing number, %" PRIu64 " where only a NaN's bits differ (%" PRIu64 " NaN results)\n",
                        kind, count, differ, nan_bits, nans);
        };
        std::printf("precision %d\n", static_cast<int>(precision));
        check("recorded", file.size() / 80, [&](std::uint64_t i, Bits* in) { std::memcpy(in, &file[i * 80], 80); });
        Rng g{20261222};
        check("like the game's", n, [&](std::uint64_t, Bits* in) {
            in[0] = g.between(0.1, 40), in[1] = std::bit_cast<Bits>(0.001f);
            for (int k = 0; k < 3; ++k)
                in[2 + k] = g.between(0, 20), in[5 + k] = g.between(0, 1), in[8 + k] = g.between(-5, 5), in[11 + k] = g.between(-2000, 2000),
                in[14 + k] = g.between(-60, 60), in[17 + k] = g.between(-2, 2);
        });
        check("any bits", n, [&](std::uint64_t, Bits* in) { for (int k = 0; k < 20; ++k) in[k] = static_cast<Bits>(g.next()); });
        std::printf("  digest of the kernel's results %016" PRIx64 "\n", digest);
        time_of("model", [&](const Bits* in, Bits* out) { model(precision, in, out); });
        time_of("x87 instructions", [&](const Bits* in, Bits* out) { kernel(in, out, control); });
    }
    return wrong != 0;
}
