/* =============================================================================
 * core/png_write.h: writing a picture as a PNG file, with no library
 *
 * PNG is the picture format every viewer, browser and image tool opens. A
 * PNG file is an 8-byte signature followed by CHUNKS, each
 *     its length (4 bytes, big-endian), its kind (4 letters), its bytes,
 *     and a CRC-32 of the kind and the bytes (4 bytes, big-endian)
 * This writer makes four kinds: IHDR (the size; 8 bits a channel, RGB),
 * IDAT (the pixels), and IEND (the end). The pixels are rows, each a FILTER
 * byte (0: none) and then R, G, B for each pixel, packed as a ZLIB stream:
 * a 2-byte header, DEFLATE blocks, and an Adler-32 sum of the rows.
 *
 * THE PATTERN: STORED BLOCKS, NO COMPRESSION. Deflate lets a block hold its
 * bytes as they are ("stored": a 5-byte header, then the bytes), so a
 * correct PNG needs no compressor at all. The price is size: a 1920 x 1080
 * frame is about 6.2 MB instead of the 1 to 3 MB zlib would make. Chosen for
 * a debugging aid on purpose: about 150 lines anyone can read, nothing to
 * link, and the bytes are the same on every machine. (SDL 3.4 has
 * SDL_SavePNG, but the engine builds on the SDL3 a Linux distribution ships,
 * which may be older; and this streams straight from the GPU's mapped frame,
 * reordering BGRA to RGB on the way, with no surface copied.)
 *
 * STREAMING: the rows are copied into blocks of PNG_BLOCK bytes on the stack
 * (about 16 KB), and each full block goes out as one IDAT chunk at once, so
 * nothing the size of the picture is ever allocated.
 *
 * The alpha channel is dropped: a frame of the game is opaque, and a GPU's
 * alpha after compositing means nothing to a viewer. A picture whose alpha
 * means something (a leaf's outline in a model's picture) is written with it
 * when asked (PNG_RGBA_ALPHA: colour type 6, four bytes a pixel).
 *
 * Ownership: the pixels and the stream are BORROWED for the call; the file
 * of png_write_file is opened and closed inside it. Pure apart from the
 * writing; any thread may call it (no state of its own). Depends on SDL alone.
 *
 * Example (from src/core/snap.c):
 *     const PngOrder order = SDL_strcmp(renderer_capture_format(r), "bgra") == 0 ? PNG_BGRA : PNG_RGBA;
 *     if (!png_write_file(path, pixels, GAME_WIDTH, GAME_HEIGHT, (size_t)GAME_WIDTH * 4u, order)) {
 *         SDL_Log("Snap: could not write %s in full (%s)", path, SDL_GetError());
 * ============================================================================= */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <SDL3/SDL_iostream.h>
#include <SDL3/SDL_stdinc.h>

/* PNG_BLOCK: the bytes of row data in one stored deflate block (and so one
 * IDAT chunk); at most 65535, which a stored block's 16-bit length allows.
 * PNG_SIZE_MAX: the widest and tallest picture the writer takes. */
enum {
    PNG_BLOCK = 16384,
    PNG_SIZE_MAX = 16384,
};

/* The order of the four bytes of each pixel handed in: the GPU's frame is
 * BGRA on most systems (render/renderer.h, renderer_capture_format). */
typedef enum PngOrder {
    PNG_RGBA,
    PNG_BGRA,
    PNG_RGBA_ALPHA,   /* r, g, b, a, written WITH its alpha (an 8-bit RGBA PNG, colour type 6): a cut-out's
                       * picture (systems/gltf_samples.h); png_file_size does not count its fourth byte */
} PngOrder;

/* Writes a 'width' x 'height' picture to 'out' (borrowed; it is not closed)
 * as an 8-bit RGB PNG. 'pixels' (borrowed) holds 4 bytes a pixel in 'order',
 * the top row first, each row 'stride' bytes after the one before (at least
 * width * 4). True if every byte was written; false on a short write, a
 * NULL stream or pixels, or a size outside 1..PNG_SIZE_MAX. */
bool png_write_io(SDL_IOStream *out, const void *pixels, int width, int height, size_t stride, PngOrder order);

/* png_write_io into the file at 'path' (made or replaced). False when the
 * file cannot be made or written in full; a file left part-written is
 * removed. */
bool png_write_file(const char *path, const void *pixels, int width, int height, size_t stride, PngOrder order);

/* The exact size in bytes of the file png_write_io makes for a picture of
 * this size (0 for a size it refuses). For tests and for a caller checking
 * the disk. */
size_t png_file_size(int width, int height);

/* The CRC-32 PNG's chunks end with (the one zip and zlib use): start with
 * crc 0 and feed the bytes in any number of pieces, handing each call the
 * result of the one before. png_crc32(0, "123456789", 9) is 0xCBF43926. */
Uint32 png_crc32(Uint32 crc, const void *bytes, size_t size);

/* The Adler-32 sum a zlib stream ends with: start with 1, then as
 * png_crc32. png_adler32(1, "Wikipedia", 9) is 0x11E60398. */
Uint32 png_adler32(Uint32 adler, const void *bytes, size_t size);
