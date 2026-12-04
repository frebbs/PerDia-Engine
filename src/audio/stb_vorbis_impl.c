/* =============================================================================
 * audio/stb_vorbis_impl.c: compiles the stb_vorbis library, and nothing else
 *
 * stb_vorbis is a single-file library (see the notes on stb_image in
 * render/texture.c): including the .c file here compiles its code into
 * this file. M15 (review T-02): it has a file of its own so the project's
 * static analysis (the tidy target) can skip vendored code we don't change;
 * music.c only sees the declarations (STB_VORBIS_HEADER_ONLY).
 * STB_VORBIS_NO_STDIO: we load the files with SDL instead.
 * ============================================================================= */

#define STB_VORBIS_NO_STDIO
#define STB_VORBIS_NO_PUSHDATA_API
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wconversion"
#pragma GCC diagnostic ignored "-Wsign-conversion"
#pragma GCC diagnostic ignored "-Wshadow"
#pragma GCC diagnostic ignored "-Wmissing-prototypes"
#pragma GCC diagnostic ignored "-Wunused-function"
#pragma GCC diagnostic ignored "-Wunused-value"
#pragma GCC diagnostic ignored "-Wpedantic"
#pragma GCC diagnostic ignored "-Wimplicit-fallthrough"
#ifndef __clang__   /* a GCC-only warning: clang would warn that it doesn't know it */
#pragma GCC diagnostic ignored "-Wmaybe-uninitialized"
#endif
#pragma GCC diagnostic ignored "-Wstrict-prototypes"
#include "third_party/stb_vorbis.c"   /* NOLINT(bugprone-suspicious-include): this file exists to build the library */
#pragma GCC diagnostic pop
