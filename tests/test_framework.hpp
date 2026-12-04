#pragma once
// Minimal, dependency-free test harness.
#include <chrono>
#include <cmath>
#include <cstdio>
#include <iostream>
#include <string>

namespace okaytest {
inline int g_failures = 0;
inline int g_checks   = 0;

// Every printed line reaches the log even when the test is killed (a timeout). With stdout not a terminal (a pipe or the
// file the test runners write to), the C library keeps it in a buffer of a few KB until exit, so a test that hangs and is
// killed left nothing at all (install_verify and launcher_versions on Windows). Set once, before main, for every test that
// includes this header: line-buffered here; unbuffered on Windows, whose C runtime treats _IOLBF as full buffering.
// std::cout writes through stdout (sync_with_stdio is on), and std::cerr is unbuffered already.
inline const bool g_stdoutUnbuffered = [] {
#if defined(_WIN32)
    return std::setvbuf(stdout, nullptr, _IONBF, 0) == 0;
#else
    return std::setvbuf(stdout, nullptr, _IOLBF, BUFSIZ) == 0;
#endif
}();

// When the test program started, for TEST_STEP's times.
inline const std::chrono::steady_clock::time_point g_start = std::chrono::steady_clock::now();
}

#define CHECK(cond)                                                          \
    do {                                                                     \
        ++::okaytest::g_checks;                                              \
        if (!(cond)) {                                                       \
            ++::okaytest::g_failures;                                        \
            std::cerr << "  FAIL: " << #cond << "  (" << __FILE__ << ':'     \
                      << __LINE__ << ")\n";                                  \
        }                                                                    \
    } while (0)

#define CHECK_NEAR(a, b, eps)                                                \
    do {                                                                     \
        ++::okaytest::g_checks;                                              \
        double _d = std::fabs(double(a) - double(b));                        \
        if (_d > (eps)) {                                                    \
            ++::okaytest::g_failures;                                        \
            std::cerr << "  FAIL: |" << #a << " - " << #b << "| = " << _d    \
                      << " > " << (eps) << "  (" << __FILE__ << ':'          \
                      << __LINE__ << ")\n";                                  \
        }                                                                    \
    } while (0)

#define RUN_SUITE(name)  std::cout << "[suite] " << name << "\n"

// A progress line at the start of a section of a long test, with the seconds since the program started, flushed at once:
// when a test hangs and is killed, the last step line in its log says where it stopped and how long the steps before took.
#define TEST_STEP(name)                                                      \
    do {                                                                     \
        std::cout << "[step] " << (name) << "  ("                            \
                  << std::chrono::duration<double>(                          \
                         std::chrono::steady_clock::now() -                  \
                         ::okaytest::g_start).count()                        \
                  << " s)" << std::endl;                                     \
    } while (0)

#define TEST_MAIN_RESULT()                                                   \
    do {                                                                     \
        std::cout << ::okaytest::g_checks << " checks, "                     \
                  << ::okaytest::g_failures << " failures\n";                \
        return ::okaytest::g_failures == 0 ? 0 : 1;                          \
    } while (0)
