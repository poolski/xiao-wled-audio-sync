#pragma once
#include <cmath>
#include <cstdio>

inline int g_failures = 0;
inline int g_checks = 0;

#define CHECK(cond)                                                              \
  do {                                                                           \
    ++g_checks;                                                                  \
    if (!(cond)) {                                                               \
      ++g_failures;                                                              \
      std::printf("%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, #cond);       \
    }                                                                            \
  } while (0)

#define CHECK_NEAR(a, b, tol)                                                    \
  do {                                                                           \
    ++g_checks;                                                                  \
    double va_ = (a), vb_ = (b);                                                 \
    if (!(std::fabs(va_ - vb_) <= (tol))) {                                      \
      ++g_failures;                                                              \
      std::printf("%s:%d: CHECK_NEAR failed: %s = %g, %s = %g, tol %g\n",        \
                  __FILE__, __LINE__, #a, va_, #b, vb_, (double)(tol));          \
    }                                                                            \
  } while (0)

#define TEST_MAIN(...)                                                           \
  int main() {                                                                   \
    __VA_ARGS__                                                                  \
    std::printf("%s: %d checks, %d failures\n", __FILE__, g_checks, g_failures); \
    return g_failures ? 1 : 0;                                                   \
  }
