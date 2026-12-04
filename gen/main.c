/* =============================================================================
 * gen/main.c: perdia_gen, the headless host: a generator from the command line
 *
 * A HOST (PLAN.md) is a program that uses the engine's generators. This one
 * opens no window and needs no GPU: it runs one generator from a seed and
 * writes what it made to a file another program opens:
 *     perdia_gen planet --seed 1977 --out planet.glb
 *
 * The first word names the generator; the table below holds one row for
 * each (its name, a line of help, its main and its usage), so a second
 * generator (a lathed shape, a city) is one more file and one more row.
 * SDL is started with no subsystem (SDL_Init(0)): no video, no audio, no
 * input; threads and the clock need none.
 *
 * Exit codes: 0 done (or --help), 1 the file could not be written, 2 bad
 * arguments or none (the usage is printed then too).
 * ============================================================================= */

#include <stdio.h>
#include <SDL3/SDL.h>
#include "gen_planet.h"

/* One generator: its command word, a line for the list, its main (given
 * the words after the command) and its usage. */
typedef struct GenCommand {
    const char *name;
    const char *help;
    int (*run)(int argc, char **argv);
    void (*usage)(FILE *to);
} GenCommand;

static const GenCommand COMMANDS[] = {
    { "planet", "a whole planet from a seed, to a glTF binary file", gen_planet_main, gen_planet_usage },
};
enum { COMMAND_COUNT = (int)(sizeof COMMANDS / sizeof COMMANDS[0]) };   /* the array's length, worked out by the compiler */

static void usage(FILE *to)
{
    fprintf(to, "perdia_gen: makes a world's pieces from a seed, with no window, and writes them to files\n"
                "usage: perdia_gen <command> [arguments]   (perdia_gen <command> --help for its own)\n"
                "commands:\n");
    for (int c = 0; c < COMMAND_COUNT; c++) fprintf(to, "  %-10s %s\n", COMMANDS[c].name, COMMANDS[c].help);
    fprintf(to, "\n");
    for (int c = 0; c < COMMAND_COUNT; c++) COMMANDS[c].usage(to);
}

int main(int argc, char *argv[])
{
    if (argc < 2) {   /* nothing asked for: the usage, and a failing code for a script that forgot its words */
        usage(stderr);
        return 2;
    }
    if (SDL_strcmp(argv[1], "--help") == 0 || SDL_strcmp(argv[1], "-h") == 0) {
        usage(stdout);
        return 0;
    }
    const GenCommand *command = NULL;
    for (int c = 0; c < COMMAND_COUNT; c++) {
        if (SDL_strcmp(argv[1], COMMANDS[c].name) == 0) command = &COMMANDS[c];
    }
    if (command == NULL) {
        fprintf(stderr, "perdia_gen: unknown command '%s'\n\n", argv[1]);
        usage(stderr);
        return 2;
    }
    if (!SDL_Init(0)) {   /* no subsystem: the clock and threads only */
        fprintf(stderr, "perdia_gen: SDL could not start: %s\n", SDL_GetError());
        return 1;
    }
    const int code = command->run(argc - 2, argv + 2);   /* the words after the command */
    SDL_Quit();
    return code;
}
