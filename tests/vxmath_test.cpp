// The functions of the original VxMath.dll (docs/spec/vxmath.md), one case per
// function. Every expected value was returned by the original DLL on an Intel
// CPU, not by this library.

#include "reck2/vxmath/vxmath.hpp"

#include "test.hpp"

#include <cstddef>

using namespace reck2::vxmath;
using reck2::x87::Precision;

namespace {

// A rotation with a translation.
constexpr Matrix A{0x3EB851EC, 0x3EF5C28F, 0xBF4CCCCD, 0x00000000,   // 0.36 0.48 -0.8
                   0xBF4CCCCD, 0x3F19999A, 0x00000000, 0x00000000,   // -0.8 0.6 0
                   0x3EF5C28F, 0x3F23D70A, 0x3F19999A, 0x00000000,   // 0.48 0.64 0.6
                   0x42F6CCCD, 0xC262CCCD, 0x410E6666, 0x3F800000};  // 123.4 -56.7 8.9
// Not orthogonal, scaled.
constexpr Matrix B{0xBFE66666, 0x3FF33333, 0xBFF33333, 0x00000000,   // -1.8 1.9 -1.9
                   0x3F800000, 0x3FB33333, 0xBFF33333, 0x00000000,   // 1 1.4 -1.9
                   0x3F99999A, 0xBF000000, 0x3E99999A, 0x00000000,   // 1.2 -0.5 0.3
                   0xC21D3333, 0xC2113333, 0xC1CC0000, 0x3F800000};  // -39.3 -36.3 -25.5

}  // namespace

int main() {
    reck2::test::Suite suite;

    suite.run("multiply_vector", [](reck2::test::Suite& t) {
        RECK2_CHECK(t, multiply_vector(A, {0x410B3333, 0x40D66666, 0xC0733333}) ==
                           (Vector{0x42EEB22D, 0xC24BBE77, 0xBEAE1480}));
    });

    suite.run("multiply: order of the sums, column 3 from a, which NaN wins", [](reck2::test::Suite& t) {
        RECK2_CHECK(t, multiply(A, B) == (Matrix{0xC0451EB8, 0xBF70A3D6, 0x3E999998, 0x00000000,
                                                 0xBFD60418, 0x3DD4FE00, 0xBFF851EC, 0x00000000,
                                                 0x3F79DB23, 0x3EEF9DB3, 0xBF47AE15, 0x00000000,
                                                 0x42FC1AA0, 0xC2E353F8, 0x41C851EC, 0x3F800000}));
        Matrix b = B;
        for (std::size_t k = 0; k < 3; ++k) b[k] |= 0x80000000;
        RECK2_CHECK(t, multiply(A, b)[3] == 0x80000000u);
        Matrix a = A;
        a[0] = 0x7F800001;
        a[4] = 0xFFC00002;
        const Matrix r = multiply(a, B);
        RECK2_CHECK(t, r[0] == 0x7FC00001u && r[4] == 0x7FC00001u && r[8] == 0xFFC00002u && r[12] == 0x7FC00001u);
    });

    suite.run("transform_box", [](reck2::test::Suite& t) {
        const Box box{{0x411E6666, 0x41280000, 0x00000000}, {0x40DCCCCD, 0x406CCCCD, 0xC0E66666}};
        RECK2_CHECK(t, transform_box(box, A) == (Box{{0x42F8020D, 0xC236978F, 0x405851EA},
                                                    {0x42E40E57, 0xC25F1AA1, 0xC055C290}}));
    });

    suite.run("inverse depends on the precision; a singular matrix has none", [](reck2::test::Suite& t) {
        RECK2_CHECK(t, inverse(Precision::P24, B) == (Matrix{0xC02ED877, 0x3FFAB8D2, 0xC09CB384, 0x00000000,
                                                             0xC154C8A4, 0x410F815D, 0xC1DB61B7, 0x00000000,
                                                             0xC133CB46, 0x40E3A10F, 0xC1B644AD, 0x00000000,
                                                             0xC45B2AA0, 0x4411FCBF, 0xC4DD1BF2, 0x3F800000}));
        RECK2_CHECK(t, inverse(Precision::P64, B) == (Matrix{0xC02ED870, 0x3FFAB8C6, 0xC09CB37D, 0x00000000,
                                                             0xC154C89C, 0x410F8158, 0xC1DB61AE, 0x00000000,
                                                             0xC133CB3F, 0x40E3A107, 0xC1B644A5, 0x00000000,
                                                             0xC45B2A97, 0x4411FCB9, 0xC4DD1BE8, 0x3F800000}));
        Matrix singular = B;
        for (std::size_t j = 0; j < 3; ++j) singular[4 + j] = 0;
        RECK2_CHECK(t, !inverse(Precision::P64, singular));
    });

    return suite.finish();
}
