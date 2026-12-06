/* =============================================================================
 * gen/gen_planet.h: a whole planet from a seed to a .glb file, for any host
 *
 * Two halves: the EXPORT (gen_planet_export, gen/gen_planet.c), which any
 * host calls with a GenPlanetOptions (perdia_gen's "planet" command; the
 * viewer, view/, writes the planet it shows), and the COMMAND LINE
 * (gen_planet_main and gen_planet_usage, gen/gen_planet_cli.c), perdia_gen's.
 *
 * Builds a whole planet at ONE level of the cube sphere (render3d/planet3d.h:
 * 6 x 4^level patches of PLANET3_GRID x PLANET3_GRID quads), its ground from
 * render3d/planet_surface3d.h, and writes it as one glTF mesh (systems/gltf_write.h):
 * positions in the planet's frame, metres, centre at the origin, +y through
 * the north pole. No skirts (every patch is the same level, so edges meet);
 * the edges' vertices are left as duplicates, one copy in each patch.
 *
 * THE JOBS. Patches are built on a job queue (core/jobs.h) in ROUNDS of at
 * most JOBS_MAX: a round's jobs are added, waited for, and their results
 * written in the round's order, which is the patches' fixed order (face,
 * then column i, then row j). Never in the order they finish: so the file
 * is the same bytes whatever the number of workers (0: each job runs inside
 * jobs_add).
 *
 * MEMORY. One round's patches (about 3.4 MB) and one scratch a worker; the
 * file is streamed, never held: a level-6 planet (1.3 GB) needs no more.
 *
 * Example (from view/view_export.c):
 *     const GenPlanetOptions o = { .seed = p->seed, .level = VIEW_EXPORT_LEVEL, .radius = p->radius, .relief = p->relief,
 *                                  .workers = GEN_PLANET_WORKERS, .color = true, .out = v->export_name };
 *     const bool ok = gen_planet_export(&o, line, (int)sizeof line);
 * ============================================================================= */
#pragma once

#include <stdbool.h>
#include <stdio.h>
#include <SDL3/SDL_stdinc.h>

/* The default level and the highest one accepted on the command line
 * (refused later if its file would pass glTF's 4 GiB). */
enum { GEN_PLANET_LEVEL = 4, GEN_PLANET_LEVEL_MAX = 7, GEN_PLANET_WORKERS = 4 };

/* The default planet: a small one (metres to the sea) with exaggerated
 * relief (metres from the sea to the highest ground), so its shape reads at
 * a glance. */
#define GEN_PLANET_RADIUS 1000.0
#define GEN_PLANET_RELIEF 60.0

/* What a run makes (a value). */
typedef struct GenPlanetOptions {
    Uint64      seed;
    int         level;     /* 0..GEN_PLANET_LEVEL_MAX */
    double      radius;    /* metres, to the sea */
    double      relief;    /* metres: the highest ground above the sea */
    int         workers;   /* 0..JOBS_WORKERS_MAX threads */
    bool        color;     /* write COLOR_0 */
    const char *out;       /* BORROWED: the file to write (argv's, or the caller's buffer) */
} GenPlanetOptions;

/* The command: 'argc' and 'argv' are what follows "planet". Prints one
 * summary line on success and returns 0; prints why and returns 2 for bad
 * arguments, 1 when the file cannot be written. */
int gen_planet_main(int argc, char **argv);

/* The command's usage, with the table of levels (triangles and bytes). */
void gen_planet_usage(FILE *to);

/* Builds the planet 'o' describes and writes it to o->out. False (logged)
 * when the file cannot be made or written, or there is no memory. Blocks
 * until done; makes and ends a job queue of o->workers threads of its own. */
bool gen_planet_write(const GenPlanetOptions *o);

/* The export: gen_planet_write, timed, with one line said about it written
 * into 'summary' ('summary_size' bytes, always ended with '\0'): on success
 * "seed N, level L, P patches, V vertices, T triangles, B bytes, S s -> FILE"
 * (perdia_gen prints it after "perdia_gen planet: "), else why not (a level
 * whose file would pass 4 GiB; a file that could not be written). True on
 * success. Blocks: a level-4 planet takes about a second. */
bool gen_planet_export(const GenPlanetOptions *o, char *summary, int summary_size);

/* Patches in a planet of 'level' (6 x 4^level), 0 outside 0..GEN_PLANET_LEVEL_MAX. */
Uint32 gen_planet_patches(int level);

/* Bytes of the file a planet of 'level' makes (with or without colours);
 * 0 for a level outside 0..GEN_PLANET_LEVEL_MAX or a file past 4 GiB. */
Uint64 gen_planet_file_bytes(int level, bool color);
