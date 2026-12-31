#ifndef ENGINE_TESTS_TEST_HARNESS_HPP
#define ENGINE_TESTS_TEST_HARNESS_HPP

#include <cmath>
#include <cstdio>
#include <cstring>

namespace engine::tests {

struct TestContext {
    int checks_run = 0;
    int checks_failed = 0;
    const char* current_test = "";
};

inline void report_failure(
    TestContext& ctx,
    const char* file,
    int line,
    const char* expression,
    const char* detail = nullptr) noexcept {
    ++ctx.checks_failed;
    if (detail != nullptr && detail[0] != '\0') {
        std::fprintf(stderr, "  [FAIL] %s (%s:%d): %s (%s)\n",
                     ctx.current_test, file, line, expression, detail);
    } else {
        std::fprintf(stderr, "  [FAIL] %s (%s:%d): %s\n",
                     ctx.current_test, file, line, expression);
    }
}

using TestFn = void (*)(TestContext& ctx);

struct TestEntry {
    const char* name;
    TestFn fn;
};

} // namespace engine::tests

#define CHECK(ctx, expr)                                                       \
    do {                                                                       \
        ++(ctx).checks_run;                                                    \
        if (!(expr)) {                                                         \
            ::engine::tests::report_failure((ctx), __FILE__, __LINE__, #expr); \
        }                                                                      \
    } while (false)

#define CHECK_EQ(ctx, actual, expected)                                              \
    do {                                                                             \
        ++(ctx).checks_run;                                                          \
        if (!((actual) == (expected))) {                                             \
            ::engine::tests::report_failure(                                         \
                (ctx), __FILE__, __LINE__, #actual " == " #expected, "mismatch");    \
        }                                                                            \
    } while (false)

#define CHECK_STREQ(ctx, actual, expected)                                           \
    do {                                                                             \
        ++(ctx).checks_run;                                                          \
        if (std::strcmp((actual), (expected)) != 0) {                                \
            ::engine::tests::report_failure(                                         \
                (ctx), __FILE__, __LINE__, #actual " == " #expected, (actual));      \
        }                                                                            \
    } while (false)

#define CHECK_NEAR(ctx, actual, expected, tolerance)                                 \
    do {                                                                             \
        ++(ctx).checks_run;                                                          \
        if (std::fabs((actual) - (expected)) > (tolerance)) {                        \
            ::engine::tests::report_failure(                                         \
                (ctx), __FILE__, __LINE__, #actual " ~= " #expected, "out of tol");  \
        }                                                                            \
    } while (false)

#endif // ENGINE_TESTS_TEST_HARNESS_HPP
