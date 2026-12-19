/* =============================================================================
 * ui/front_menu.c: the title's menu table and its routes (ui/front_menu.h)
 *
 * Pure: plain data in, plain data out. No clock, no file, no drawing and
 * no App, so tests/test_front.c checks every route headless, and the
 * story_frontend lab routes its choices through the same function the
 * title does.
 * ============================================================================= */

#include "ui/front_menu.h"

#include <SDL3/SDL.h>   /* SDL_memset, SDL_strlcpy */
#include "core/words.h"   /* GAME_WORD_ENTER: a world's first row */

void front_question_set(FrontQuestion *q, const char *heading, const char *line, const char *note, int yes_action)
{
    SDL_memset(q, 0, sizeof *q);
    SDL_strlcpy(q->heading, heading != NULL ? heading : "", sizeof q->heading);
    SDL_strlcpy(q->line, line != NULL ? line : "", sizeof q->line);
    SDL_strlcpy(q->note, note != NULL ? note : "", sizeof q->note);
    q->yes_action = yes_action;
}

void front_menu_clear(FrontMenu *m)
{
    /* Every byte zero: count 0, every row's words "" (a first char of '\0').
     * sizeof *m is the size of the whole struct, rows included. */
    SDL_memset(m, 0, sizeof *m);
}

bool front_menu_add(FrontMenu *m, const char *words, const char *value, int action)
{
    if (m->count >= FRONT_MENU_MAX) return false;
    FrontItem *item = &m->items[m->count];   /* a pointer into the menu: changing *item changes the row */
    /* SDL_strlcpy copies at most sizeof - 1 chars and always ends the copy
     * with '\0'. 'sizeof item->words' is the array's size in bytes: it is a
     * real array inside the struct, not a pointer. */
    SDL_strlcpy(item->words, words != NULL ? words : "", sizeof item->words);
    SDL_strlcpy(item->value, value != NULL ? value : "", sizeof item->value);
    item->action = action;
    m->count++;
    return true;
}

bool front_menu_insert(FrontMenu *m, int index, const char *words, const char *value, int action)
{
    if (m->count >= FRONT_MENU_MAX) return false;
    index = SDL_clamp(index, 0, m->count);
    /* Add at the end (the same copying and limits), then rotate the new row
     * up to 'index' by swapping it with its neighbour above, one place at a
     * time: FrontItem is plain data, so '=' copies it whole. */
    if (!front_menu_add(m, words, value, action)) return false;
    for (int i = m->count - 1; i > index; i--) {
        const FrontItem moved = m->items[i];
        m->items[i] = m->items[i - 1];
        m->items[i - 1] = moved;
    }
    return true;
}

void front_menu_default(FrontMenu *m, const FrontFlags *flags)
{
    front_menu_clear(m);
    const FrontFlags none = { 0 };
    if (flags == NULL) flags = &none;   /* the address of a local: valid to the end of this function */
    front_menu_add(m, flags->world ? GAME_WORD_ENTER : GAME_WORD_PLAY, NULL, FRONT_ACTION_PLAY);
    front_menu_add(m, GAME_WORD_ROW_HOWTO, NULL, FRONT_ACTION_HOWTO);
    if (!flags->no_scores) front_menu_add(m, GAME_WORD_ROW_HISCORES, NULL, FRONT_ACTION_SCORES);
    if (!flags->no_achievements) front_menu_add(m, GAME_WORD_ROW_ACHIEVEMENTS, NULL, FRONT_ACTION_ACHIEVEMENTS);
    front_menu_add(m, GAME_WORD_ROW_SETTINGS, NULL, FRONT_ACTION_SETTINGS);
    front_menu_add(m, GAME_WORD_ROW_QUIT, NULL, FRONT_ACTION_QUIT);
}

int front_menu_find(const FrontMenu *m, int action)
{
    for (int i = 0; i < m->count; i++) {
        if (m->items[i].action == action) return i;
    }
    return -1;
}

int front_menu_action(const FrontMenu *m, int row)
{
    return (row >= 0 && row < m->count) ? m->items[row].action : -1;
}

/* Holds a route to the flags: no launch screen means play at once; no
 * tables means nothing; a value that is no route means nothing. */
static FrontRoute allowed(FrontRoute route, const FrontFlags *flags)
{
    if (route < FRONT_ROUTE_NONE || route >= FRONT_ROUTE_COUNT) return FRONT_ROUTE_NONE;
    if (flags == NULL) return route;
    if (route == FRONT_ROUTE_LAUNCH && flags->no_launch) return FRONT_ROUTE_PLAY;
    if (route == FRONT_ROUTE_SCORES && flags->no_scores) return FRONT_ROUTE_NONE;
    if (route == FRONT_ROUTE_ACHIEVEMENTS && flags->no_achievements) return FRONT_ROUTE_NONE;
    return route;
}

FrontRoute front_route(int action, const FrontFlags *flags, FrontRoute game_answer)
{
    if (action >= FRONT_ACTION_GAME) return allowed(game_answer, flags);
    switch (action) {
    case FRONT_ACTION_PLAY:         return allowed(FRONT_ROUTE_LAUNCH, flags);
    case FRONT_ACTION_HOWTO:        return FRONT_ROUTE_HOWTO;
    case FRONT_ACTION_SCORES:       return allowed(FRONT_ROUTE_SCORES, flags);
    case FRONT_ACTION_ACHIEVEMENTS: return allowed(FRONT_ROUTE_ACHIEVEMENTS, flags);
    case FRONT_ACTION_SETTINGS:     return FRONT_ROUTE_SETTINGS;
    case FRONT_ACTION_QUIT:         return FRONT_ROUTE_QUIT;
    default:                        return FRONT_ROUTE_NONE;   /* not an action the engine knows */
    }
}

const char *front_route_name(FrontRoute route)
{
    /* One name a route, by its number ('static const': made once). */
    static const char *const NAMES[FRONT_ROUTE_COUNT] = {
        [FRONT_ROUTE_NONE] = "NOTHING",           [FRONT_ROUTE_PLAY] = "PLAY",
        [FRONT_ROUTE_LAUNCH] = "LAUNCH SCREEN",   [FRONT_ROUTE_HOWTO] = "HOW TO PLAY",
        [FRONT_ROUTE_SCORES] = "HIGH SCORES",     [FRONT_ROUTE_ACHIEVEMENTS] = "ACHIEVEMENTS",
        [FRONT_ROUTE_SETTINGS] = "SETTINGS",      [FRONT_ROUTE_QUIT] = "QUIT",
        [FRONT_ROUTE_SLOTS] = "SLOT LIST",       [FRONT_ROUTE_ASK] = "ASK",
        [FRONT_ROUTE_TITLE] = "TITLE SCREEN",
    };
    return (route >= FRONT_ROUTE_NONE && route < FRONT_ROUTE_COUNT) ? NAMES[route] : "NOTHING";
}
