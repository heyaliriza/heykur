#pragma once

#include <iostream>

inline int g_checks = 0;
inline int g_failures = 0;

#define CHECK(cond)                                                                 \
    do {                                                                            \
        ++g_checks;                                                                 \
        if (!(cond)) {                                                              \
            ++g_failures;                                                           \
            std::cerr << __FILE__ << ":" << __LINE__ << ": HATA: " << #cond << "\n"; \
        }                                                                           \
    } while (0)
