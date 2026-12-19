#pragma once

// Minimal test support. A test file is a plain executable:
//
//   int main() {
//       reck2::test::Suite suite;
//       suite.run("what the case shows", [](reck2::test::Suite& t) {
//           RECK2_CHECK(t, 1 + 1 == 2);
//       });
//       return suite.finish();
//   }
//
// CTest runs it; a non-zero exit code is a failure.

#include <cstdio>

namespace reck2::test {

class Suite {
public:
    // Runs one case. Failed checks are printed and counted; the case goes on.
    // The name is printed and flushed first, so a crash still shows which case
    // it was and what failed before it.
    template <typename Fn>
    void run(const char* name, Fn&& fn) {
        std::printf("[ run] %s\n", name);
        std::fflush(stdout);
        const int before = failures_;
        fn(*this);
        ++cases_;
        std::printf("[%s] %s\n", failures_ == before ? "pass" : "FAIL", name);
        std::fflush(stdout);
    }

    // Returns ok, so a case can stop after a failed precondition:
    //   if (!RECK2_CHECK(t, value.has_value())) return;
    bool check(bool ok, const char* expr, const char* file, int line) {
        if (!ok) {
            ++failures_;
            std::printf("  %s:%d: check failed: %s\n", file, line, expr);
            std::fflush(stdout);
        }
        return ok;
    }

    // Exit code for main: 0 only if every check passed and at least one case ran.
    int finish() const {
        std::printf("%d case(s), %d failed check(s)\n", cases_, failures_);
        return failures_ == 0 && cases_ > 0 ? 0 : 1;
    }

private:
    int cases_ = 0;
    int failures_ = 0;
};

}  // namespace reck2::test

#define RECK2_CHECK(suite, expr) (suite).check(static_cast<bool>(expr), #expr, __FILE__, __LINE__)
