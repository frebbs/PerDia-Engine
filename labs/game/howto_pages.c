/* =============================================================================
 * game/howto_pages.c: the words of HOW TO PLAY
 *
 * The screen is the engine's (states/howto.c); the pages are the labs'. The
 * words may only use the vector font's characters (printable ASCII: render/vecfont.h); tests/test_labs.c checks.
 * ============================================================================= */

#include "states/howto.h"

static const HowtoPage PAGES[] = {
    { "THE LABS", "ONE SMALL WORLD FOR EACH ENGINE FEATURE", { 0.3f, 0.9f, 1.0f, 1.0f }, 4, {
        /* KEYS rows (HOWTO_KEYS_OF): the keys bound to the action now, after any rebinding. */
        { HOWTO_KEYS_OF(ACTION_NEXT_LAB), { 1, 1, 1, 1 }, { 1.0f, 0.85f, 0.3f, 1.0f }, false, "", "THE NEXT LAB" },
        { HOWTO_KEYS_OF(ACTION_PREV_LAB), { 1, 1, 1, 1 }, { 1.0f, 0.85f, 0.3f, 1.0f }, false, "", "THE LAB BEFORE" },
        { HOWTO_KEYS_OF(ACTION_LAB_LIST), { 1, 1, 1, 1 }, { 1.0f, 0.85f, 0.3f, 1.0f }, false, "", "THE LIST OF LABS: UP DOWN OR POINT AND FIRE" },
        { HOWTO_KEYS_OF(ACTION_MENU), { 1, 1, 1, 1 }, { 1.0f, 0.85f, 0.3f, 1.0f }, false, "", "PAUSE. SETTINGS CHANGES THE KEYS" },
    } },
    { "IN A LAB", "EACH LAB SAYS WHAT ITS KEYS DO", { 1.0f, 0.3f, 0.85f, 1.0f }, 5, {
        { HOWTO_KEYS_OF(ACTION_FIRE), { 1, 1, 1, 1 }, { 1.0f, 0.3f, 0.85f, 1.0f }, false, "", "FIRE: A CLICK TOO" },
        { HOWTO_KEYS_OF(ACTION_ALT), { 1, 1, 1, 1 }, { 1.0f, 0.3f, 0.85f, 1.0f }, false, "", "ALT: A RIGHT CLICK TOO" },
        { ART_COUNT, { 1, 1, 1, 1 }, { 1.0f, 0.3f, 0.85f, 1.0f }, false, "WASD", "MOVE" },
        { ART_COUNT, { 1, 1, 1, 1 }, { 1.0f, 0.3f, 0.85f, 1.0f }, false, "ARROWS", "LOOK" },
        { ART_COUNT, { 1, 1, 1, 1 }, { 1.0f, 0.3f, 0.85f, 1.0f }, false, "POINTER", "SOME LABS FOLLOW IT AND THE WHEEL" },
    } },
};

const HowtoPage *game_howto_pages(int *count)
{
    *count = (int)(sizeof PAGES / sizeof PAGES[0]);   /* bytes of the table / bytes of one page */
    return PAGES;   /* the array's name turns into a pointer to its first page */
}
