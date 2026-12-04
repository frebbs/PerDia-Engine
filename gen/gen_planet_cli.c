/* =============================================================================
 * gen/gen_planet_cli.c: perdia_gen's "planet" command line (see gen_planet.h)
 *
 * The ARGUMENTS (read and checked, every mistake named), the usage with its
 * table of levels, and the command's main, which hands the options to the
 * export (gen/gen_planet.c) and prints its one line. Kept apart from the
 * export so another host (the viewer) calls the export with no command line.
 * ============================================================================= */

#include "gen_planet.h"

#include <SDL3/SDL.h>
#include "core/jobs.h"            /* JOBS_WORKERS_MAX */
#include "render3d/planet3d.h"    /* PLANET3_GRID, PLANET3_GRID_INDICES */

/* ---- The arguments --------------------------------------------------------------------- */

/* A whole number 'text', all of it, 0 to 2^64 - 1: false for anything
 * else (a sign, a space, a letter, a number too big). Read digit by digit,
 * so a number too big is caught before it wraps round. */
static bool read_u64(const char *text, Uint64 *out)
{
    if (text == NULL || text[0] == '\0') return false;
    Uint64 v = 0;
    for (const char *c = text; *c != '\0'; c++) {
        if (*c < '0' || *c > '9') return false;
        const Uint64 digit = (Uint64)(*c - '0');
        if (v > (SDL_MAX_UINT64 - digit) / 10u) return false;   /* v * 10 + digit would pass 2^64 - 1 */
        v = v * 10u + digit;
    }
    *out = v;
    return true;
}

static bool read_int(const char *text, int lo, int hi, int *out)
{
    Uint64 v;
    if (!read_u64(text, &v) || v < (Uint64)lo || v > (Uint64)hi) return false;
    *out = (int)v;
    return true;
}

static bool read_metres(const char *text, double *out)
{
    if (text == NULL || text[0] == '\0') return false;
    char *end = NULL;
    *out = SDL_strtod(text, &end);
    return end != text && *end == '\0' && *out == *out && *out < 1e12;   /* *out == *out: not a NaN */
}

/* Reads 'argv' into 'o'. False (the reason printed) for any mistake. */
static bool read_args(int argc, char **argv, GenPlanetOptions *o)
{
    *o = (GenPlanetOptions){ .seed = 0, .level = GEN_PLANET_LEVEL, .radius = GEN_PLANET_RADIUS, .relief = GEN_PLANET_RELIEF,
                             .workers = GEN_PLANET_WORKERS, .color = true, .out = NULL };
    bool seed = false;
    for (int a = 0; a < argc; a++) {
        const char *k = argv[a], *v = a + 1 < argc ? argv[a + 1] : NULL;
        bool ok = true, takes = true;
        if (SDL_strcmp(k, "--seed") == 0) {
            ok = seed = read_u64(v, &o->seed);
        } else if (SDL_strcmp(k, "--out") == 0) {
            o->out = v;
            ok = v != NULL && v[0] != '\0';
        } else if (SDL_strcmp(k, "--level") == 0) {
            ok = read_int(v, 0, GEN_PLANET_LEVEL_MAX, &o->level);
        } else if (SDL_strcmp(k, "--radius") == 0) {
            ok = read_metres(v, &o->radius) && o->radius >= 1.0;
        } else if (SDL_strcmp(k, "--relief") == 0) {
            ok = read_metres(v, &o->relief) && o->relief >= 0.0;
        } else if (SDL_strcmp(k, "--workers") == 0) {
            ok = read_int(v, 0, JOBS_WORKERS_MAX, &o->workers);
        } else if (SDL_strcmp(k, "--no-color") == 0) {
            o->color = false;
            takes = false;
        } else {
            fprintf(stderr, "perdia_gen planet: unknown argument '%s'\n", k);
            return false;
        }
        if (!ok) {
            fprintf(stderr, "perdia_gen planet: %s needs a valid value (got '%s'; see perdia_gen planet --help)\n", k,
                    v != NULL ? v : "nothing");
            return false;
        }
        if (takes) a++;
    }
    if (!seed || o->out == NULL) {
        fprintf(stderr, "perdia_gen planet: --seed and --out are needed (see perdia_gen planet --help)\n");
        return false;
    }
    if (o->relief >= o->radius * 0.5) {
        fprintf(stderr, "perdia_gen planet: --relief must be less than half of --radius\n");
        return false;
    }
    return true;
}

/* ---- The usage and the command ----------------------------------------------------------- */

void gen_planet_usage(FILE *to)
{
    fprintf(to, "perdia_gen planet --seed N --out FILE.glb [--level L] [--radius R] [--relief H] [--workers W] [--no-color]\n"
                "  A whole planet from a seed, written as one glTF 2.0 binary mesh (open it in Blender: File > Import > glTF 2.0).\n"
                "  --seed N      any whole number 0..18446744073709551615: the same seed, the same file, on every machine\n"
                "  --out FILE    the file to write (replaced whole, or left as it was on a failure)\n"
                "  --level L     0..%d, default %d: 6 x 4^L patches of %d x %d quads, all of one size\n"
                "  --radius R    metres to the sea, default %g\n"
                "  --relief H    metres from the sea to the highest ground, default %g (less than half the radius)\n"
                "  --workers W   0..%d threads building patches, default %d (the file is the same whatever W)\n"
                "  --no-color    no vertex colours (smaller: 24 bytes a vertex instead of 28)\n"
                "  level  patches   triangles     bytes (with colour)\n",
            GEN_PLANET_LEVEL_MAX, GEN_PLANET_LEVEL, PLANET3_GRID, PLANET3_GRID, GEN_PLANET_RADIUS, GEN_PLANET_RELIEF, JOBS_WORKERS_MAX,
            GEN_PLANET_WORKERS);
    for (int l = 0; l <= GEN_PLANET_LEVEL_MAX; l++) {
        const Uint64 bytes = gen_planet_file_bytes(l, true);
        const unsigned patches = (unsigned)gen_planet_patches(l);
        const unsigned long long tris = (unsigned long long)patches * (PLANET3_GRID_INDICES / 3);
        if (bytes > 0) {
            fprintf(to, "  %5d  %7u  %10llu  %12llu\n", l, patches, tris, (unsigned long long)bytes);
        } else {
            fprintf(to, "  %5d  %7u  %10llu  refused: past glTF's 4 GiB\n", l, patches, tris);
        }
    }
}


int gen_planet_main(int argc, char **argv)
{
    for (int a = 0; a < argc; a++) {
        if (SDL_strcmp(argv[a], "--help") == 0 || SDL_strcmp(argv[a], "-h") == 0) {
            gen_planet_usage(stdout);
            return 0;
        }
    }
    GenPlanetOptions o;
    if (!read_args(argc, argv, &o)) return 2;
    if (gen_planet_file_bytes(o.level, o.color) == 0) {
        fprintf(stderr, "perdia_gen planet: level %d makes a file past 4 GiB, the most a glTF binary file can hold\n", o.level);
        return 2;
    }
    char summary[512];   /* the export's one line; SDL_snprintf never writes past it */
    if (!gen_planet_export(&o, summary, (int)sizeof summary)) {
        fprintf(stderr, "perdia_gen planet: %s\n", summary);
        return 1;
    }
    printf("perdia_gen planet: %s\n", summary);
    return 0;
}
