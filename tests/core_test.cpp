#include "reck2/core/version.hpp"
#include "test.hpp"

int main() {
    reck2::test::Suite suite;

    // Placeholder: shows that the library links and CTest runs the tests.
    suite.run("version is major.minor.patch", [](reck2::test::Suite& t) {
        const std::string_view v = reck2::core::version();
        RECK2_CHECK(t, v == "0.0.0");
    });

    return suite.finish();
}
