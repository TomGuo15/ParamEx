#pragma once
#include <cstdio>
#include <cstdlib>
#define PX_STRING2(x) #x
#define PX_STRING(x) PX_STRING2(x)
[[noreturn]] inline void testFailure(const char* detail) {
    std::fprintf(stderr,"FAIL %s\n",detail);
    std::exit(EXIT_FAILURE);
}
#define CHECK(expr) do { if (!(expr)) testFailure(__FILE__ "(" PX_STRING(__LINE__) ") " #expr); } while (false)
