/* =============================================================================
 * game/dev.c: the labs' scene variables: PERDIA_LAB in Debug builds (the
 * engine's GAME_DEV_SCENE hook, named in game/game_info.h) and
 * PERDIA_LAB_GROUP for the attract demo
 *
 *   PERDIA_LAB=<name>   opens that lab (its name: the file lab_<name>.c: hello...)
 *                       and PINS it: the demo stays on it. With the bot and
 *                       a snapshot it shows one lab:
 *       PERDIA_SCENE=bot PERDIA_LAB=hello PERDIA_SNAP=/tmp/shot PERDIA_SNAP_AT=2,6 ./perdia_labs
 *   PERDIA_LAB=group:<g>  opens the group's first lab and keeps NEXT LAB,
 *                       PREVIOUS LAB (Tab, Page keys) and the demo inside that group
 *   PERDIA_LAB=list     opens the lab list over the first lab (in a window)
 *   perdia_labs --labs  prints the labs and exits, headless: one line each,
 *                       name TAB group TAB title: the names PERDIA_LAB takes
 *   PERDIA_LAB_GROUP=<g>  limits the attract demo to one group (labs_demo_group)
 * An unknown name prints the names there are. The engine calls the hook
 * only when PERDIA_SCENE is set, before (stage 0) and after (stage 1) its own
 * variables; the labs act at stage 1, once the World has been started.
 * ============================================================================= */
#include "game/world.h"

#include <stdio.h>   /* printf */
#include <SDL3/SDL.h>

/* Says which groups there are (after a name that is none). */
static void log_groups(void)
{
    for (int g = 0; g < lab_group_count(); g++) SDL_Log("  %s", lab_group_name(g));
}

int labs_headless_main(int argc, char **argv)
{
    (void)argc;
    (void)argv;   /* only the word that chose this tool: nothing after it */
    for (int i = 0; i < lab_count(); i++) {
        const LabDef *def = lab_def(i);
        printf("%s\t%s\t%s\n", def->name, def->group, def->title);
    }
    return 0;
}

int labs_demo_group(void)
{
    const char *name = SDL_getenv("PERDIA_LAB_GROUP");   /* borrowed: owned by the environment */
    if (name == NULL || name[0] == '\0') return LAB_NONE;
    const int group = lab_group_find(name);
    if (group == LAB_NONE) {
        SDL_Log("PERDIA_LAB_GROUP=%s: no such group. The groups:", name);
        log_groups();
    }
    return group;
}

void labs_dev_scene(World *w, int stage)
{
    if (stage != 1) return;
    const char *name = SDL_getenv("PERDIA_LAB");   /* borrowed: owned by the environment */
    if (name == NULL) return;
    if (SDL_strcmp(name, "list") == 0) {
        w->list_open = true;
        w->list_cursor = lab_list_row_of(w->lab);
        w->lab_pinned = true;   /* the demo leaves the list open */
        return;
    }
    if (SDL_strncmp(name, "group:", 6) == 0) {
        const int group = lab_group_find(name + 6);
        if (group == LAB_NONE) {
            SDL_Log("PERDIA_LAB=%s: no such group. The groups:", name);
            log_groups();
            return;
        }
        world_pin_group(w, group);
        return;
    }
    const LabId id = lab_find(name);
    if (id == LAB_NONE) {
        SDL_Log("PERDIA_LAB=%s: no such lab. The labs:", name);
        for (int i = 0; i < lab_count(); i++) SDL_Log("  %s (%s)", lab_def(i)->name, lab_def(i)->group);
        return;
    }
    world_open_lab(w, id);
    w->lab_pinned = true;
}
