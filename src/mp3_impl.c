/* compiles the vendored single-header minimp3 decoder */
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wsign-compare"
#pragma GCC diagnostic ignored "-Wunused-parameter"
#define MINIMP3_IMPLEMENTATION
#include "vendor/minimp3.h"
#pragma GCC diagnostic pop
