/* =============================================================================
 * tools/sfx_dump.c: write the game's own synth sounds to WAV files, to listen
 *
 *     cmake --build build --target perdia_sfx_dump
 *     ./build/perdia_sfx_dump review/sounds
 *
 * Renders every sound of the built-in synth (audio/sfx.h) exactly as the game
 * makes them (sfx_generate), and writes <folder>/<name>.wav: 48 kHz, mono,
 * 16-bit. The folder must exist.
 * ============================================================================= */

#include <stdio.h>
#include <SDL3/SDL.h>
#include "audio/sfx.h"

/* A WAV file is a small header ("RIFF", "fmt ", "data" chunks) and then the
 * samples. Numbers in it are little-endian; SDL_Swap*LE makes that so on any
 * machine. */
static bool write_wav(const char *path, const float *samples, int count, int rate)
{
    SDL_IOStream *f = SDL_IOFromFile(path, "wb");
    if (f == NULL) return false;
    const Uint32 data_bytes = (Uint32)count * 2u;
    bool ok = SDL_WriteIO(f, "RIFF", 4) == 4 && SDL_WriteU32LE(f, 36u + data_bytes) && SDL_WriteIO(f, "WAVEfmt ", 8) == 8 &&
              SDL_WriteU32LE(f, 16) && SDL_WriteU16LE(f, 1) && SDL_WriteU16LE(f, 1) &&          /* PCM, mono */
              SDL_WriteU32LE(f, (Uint32)rate) && SDL_WriteU32LE(f, (Uint32)rate * 2u) &&     /* bytes per second */
              SDL_WriteU16LE(f, 2) && SDL_WriteU16LE(f, 16) &&                               /* block size, bits */
              SDL_WriteIO(f, "data", 4) == 4 && SDL_WriteU32LE(f, data_bytes);
    for (int i = 0; ok && i < count; i++) {
        float s = SDL_clamp(samples[i], -1.0f, 1.0f);
        ok = SDL_WriteS16LE(f, (Sint16)(s * 32767.0f));
    }
    SDL_CloseIO(f);
    return ok;
}

int main(int argc, char **argv)
{
    if (argc < 2) {
        fprintf(stderr, "usage: %s <folder>\n", argv[0]);
        return 1;
    }
    const int rate = 48000;
    int written = 0;
    for (int id = 0; id < SFX_COUNT; id++) {
        float *samples = NULL;   /* OWNED once generated: freed below */
        int count = 0;
        if (!sfx_generate((SfxId)id, rate, &samples, &count)) continue;
        char path[1024];
        SDL_snprintf(path, sizeof path, "%s/%s.wav", argv[1], sfx_name((SfxId)id));
        if (write_wav(path, samples, count, rate)) written++;
        SDL_free(samples);
    }
    printf("%d sounds written to %s\n", written, argv[1]);
    return written > 0 ? 0 : 1;
}
