/* =============================================================================
 * core/lz4_impl.c: compiles the LZ4 library, and nothing else
 *
 * LZ4 (src/third_party/lz4.c and lz4.h, version 1.11.1 from
 * https://github.com/lz4/lz4, its lib/ folder at the tag v1.11.1, unchanged;
 * BSD 2-clause licence: see THIRD-PARTY-NOTICES.md) packs bytes fast. Like
 * cgltf (systems/cgltf_impl.c) it has a file of its own so the project's
 * warnings and static analysis (the tidy target) skip vendored code that is
 * not changed here; core/compress.c sees only the declarations. LZ4 keeps
 * its working table where the caller says (LZ4_compress_fast_extState): it
 * allocates nothing itself on that path.
 * ============================================================================= */

#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wconversion"
#pragma GCC diagnostic ignored "-Wsign-conversion"
#pragma GCC diagnostic ignored "-Wshadow"
#pragma GCC diagnostic ignored "-Wmissing-prototypes"
#pragma GCC diagnostic ignored "-Wunused-function"
#pragma GCC diagnostic ignored "-Wunused-parameter"
#pragma GCC diagnostic ignored "-Wpedantic"
#pragma GCC diagnostic ignored "-Wimplicit-fallthrough"
#pragma GCC diagnostic ignored "-Wcast-align"
#pragma GCC diagnostic ignored "-Wcast-qual"
#ifndef __clang__   /* GCC-only warnings: clang would warn that it doesn't know them */
#pragma GCC diagnostic ignored "-Wmaybe-uninitialized"
#endif
#pragma GCC diagnostic ignored "-Wstrict-prototypes"
#include "third_party/lz4.c"   /* NOLINT(bugprone-suspicious-include): this file exists to build the library */
#pragma GCC diagnostic pop
