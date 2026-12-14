/* compiles the vendored single-file dr_flac decoder (David Reid, public domain or MIT-0; see
 * src/vendor/dr_flac.h and docs/LICENSES note), plain FLAC only, no stdio helpers. */
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-parameter"
#pragma GCC diagnostic ignored "-Wunused-function"
#pragma GCC diagnostic ignored "-Wsign-compare"
#pragma GCC diagnostic ignored "-Wimplicit-fallthrough"
#define DR_FLAC_IMPLEMENTATION
#define DR_FLAC_NO_OGG
#define DR_FLAC_NO_STDIO
#include "vendor/dr_flac.h"
#pragma GCC diagnostic pop
