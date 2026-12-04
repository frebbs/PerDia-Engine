/* =============================================================================
 * game/howto_pages.c: the words of HOW TO PLAY for PerDia Halls
 *
 * The screen is the engine's (states/howto.c); the pages are the game's. The
 * words use only the vector font's characters (printable ASCII: render/vecfont.h); a test checks.
 * ============================================================================= */
#include "states/howto.h"

#define KEYS { 1.0f, 1.0f, 1.0f, 1.0f }, { 1.0f, 0.85f, 0.3f, 1.0f }, false
#define WHITE { 1.0f, 1.0f, 1.0f, 1.0f }

static const HowtoPage PAGES[] = {
    { "WALKING", "THE MOUSE LOOKS ROUND", { 0.3f, 0.9f, 1.0f, 1.0f }, 5, {
        { ART_COUNT, KEYS, "MOUSE", "LOOK. THE LEFT BUTTON FIRES" },
        { ART_COUNT, KEYS, "W A S D", "WALK AND STEP ASIDE" },
        { ART_COUNT, KEYS, "SPACE", "JUMP. THE RIGHT BUTTON TOO" },
        { ART_COUNT, KEYS, "CTRL OR C", "CROUCH" },
        { ART_COUNT, KEYS, "ARROWS", "LOOK WITHOUT A MOUSE" },
    } },
    { "THE HALLS", "FIND THE KEY. FIND THE WAY OUT", { 1.0f, 0.35f, 0.3f, 1.0f }, 5, {
        { ART_KEY, WHITE, { 1.0f, 0.2f, 0.15f, 1.0f }, true, "THE RED KEY", "IT OPENS THE RED DOOR TO THE COURTYARD" },
        { ART_COUNT, KEYS, "DOORS", "THEY OPEN WHEN YOU COME NEAR. THE WALKERS OPEN THEM TOO" },
        { ART_BARREL, WHITE, { 1.0f, 0.7f, 0.15f, 1.0f }, false, "BARRELS", "SHOOT ONE AND STAND BACK. ONE SETS OFF THE NEXT" },
        { ART_WALKER, WHITE, { 0.6f, 1.0f, 0.5f, 1.0f }, false, "WALKERS", "THEY WANDER UNTIL THEY SEE YOU. THEN THEY COME" },
        { ART_COUNT, KEYS, "THE EXIT", "THE GREEN PAD IN THE COURTYARD" },
    } },
};

const HowtoPage *game_howto_pages(int *count)
{
    *count = (int)(sizeof PAGES / sizeof PAGES[0]);   /* bytes of the table / bytes of one page */
    return PAGES;
}
