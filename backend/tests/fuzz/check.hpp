#pragma once

#include <cstdio>
#include <cstdlib>

// A broken promise of a parser is a finding like a crash is, it stops the run with its input saved
#define FUZZ_CHECK(condition)                                                                   \
    do                                                                                          \
    {                                                                                           \
        if (!(condition))                                                                       \
        {                                                                                       \
            std::fprintf(stderr, "%s:%d: check failed: %s\n", __FILE__, __LINE__, #condition); \
            std::abort();                                                                       \
        }                                                                                       \
    } while (false)
