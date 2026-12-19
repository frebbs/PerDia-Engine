/* =============================================================================
 * systems/cgltf_impl.c: compiles the cgltf library, and nothing else
 *
 * cgltf (src/third_party/cgltf.h, version 1.15, MIT licence: see
 * THIRD-PARTY-NOTICES.md) reads glTF 2.0 files: the JSON, the buffers and
 * the accessors. Like stb_vorbis (audio/stb_vorbis_impl.c) it is a
 * single-file library: defining CGLTF_IMPLEMENTATION before including it
 * compiles its code into this file. It has a file of its own so the
 * project's warnings and static analysis (the tidy target) skip vendored
 * code that is not changed here; systems/gltf_read.c sees only the
 * declarations. It never opens a file itself: gltf_read.c hands it SDL's
 * file reading and SDL's allocator (cgltf_options.file and .memory).
 * ============================================================================= */

#define CGLTF_IMPLEMENTATION
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wconversion"
#pragma GCC diagnostic ignored "-Wsign-conversion"
#pragma GCC diagnostic ignored "-Wshadow"
#pragma GCC diagnostic ignored "-Wmissing-prototypes"
#pragma GCC diagnostic ignored "-Wunused-function"
#pragma GCC diagnostic ignored "-Wunused-parameter"
#pragma GCC diagnostic ignored "-Wpedantic"
#pragma GCC diagnostic ignored "-Wimplicit-fallthrough"
#pragma GCC diagnostic ignored "-Wfloat-conversion"
#pragma GCC diagnostic ignored "-Wdouble-promotion"
#ifndef __clang__   /* GCC-only warnings: clang would warn that it doesn't know them */
#pragma GCC diagnostic ignored "-Wmaybe-uninitialized"
#pragma GCC diagnostic ignored "-Wstringop-truncation"
#endif
#pragma GCC diagnostic ignored "-Wstrict-prototypes"
#include "third_party/cgltf.h"   /* NOLINT(bugprone-suspicious-include): this file exists to build the library */
#pragma GCC diagnostic pop
