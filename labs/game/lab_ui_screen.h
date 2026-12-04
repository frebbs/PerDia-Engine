/* =============================================================================
 * game/lab_ui_screen.h: the UI SCREEN lab: pins on a world, a screen over
 * it, backdrops, and styles read from text
 *
 * What it shows, all on the interface's pieces (ui/ui.h):
 *   PINS (ui_pin_button). A few bodies circle in 3D while the camera
 *     swings from side to side. Each carries a label pinned to it through
 *     a UiView (render/uiview.h): its name and how far it is. A body that
 *     leaves the picture, or passes behind the camera, becomes an arrow at
 *     the edge. Point at a pin and click, or walk the focus to it and
 *     confirm: the body is PICKED and the readout shows it.
 *   A SCREEN (ui/ui_screen.h). ALT opens an overlay of three pages:
 *     OPTIONS (real controls: they change the scene behind), LOOK (the
 *     interface's style, and what lies behind the screen) and HELP (key
 *     prompts and a wrapped paragraph). ALT again, BACKSPACE or pad B shuts it.
 *   BACKDROPS (ui/ui_backdrop.h). The LOOK page steps through them: the live
 *     world under a dark veil, or a picture made in code that hides it (a
 *     gradient, stars, a grid to the horizon, a nebula).
 *   STYLES FROM TEXT (ui_style_parse). The four looks on the LOOK page are
 *     text files baked into the program (labs/game.cmake): the engine's
 *     neon.style, clean.style and round.style (the vector font's round
 *     face), and the labs' own dusk.style.
 *
 * Everything works with the pointer, with the keys, and with a gamepad
 * alone (the d-pad, A and B).
 *
 * The state's rules are lab_hello.h's: fixed size, no pointer it owns
 * (the Ui's renderer pointer is NULL between passes), zeroed before start.
 * ============================================================================= */
#pragma once

#include <stdbool.h>
#include <SDL3/SDL_stdinc.h>
#include "input/input.h"
#include "render/renderer.h"
#include "states/play_back.h"
#include "ui/ui.h"
#include "ui/ui_screen.h"
#include "game/lab.h"
#include "game/lab_tick.h"

enum { LAB_UI_SCREEN_BODIES = 5 };   /* the most bodies that circle */

typedef struct LabUiScreen {
    Ui       ui;        /* the interface's own state: the focus, the pointer, the style in use */
    UiScreen screen;    /* the overlay: open or not, its page, its fade */
    int      style;     /* which look: 0 neon, 1 clean, 2 dusk, 3 round (the LOOK page's list) */
    int      style_set; /* the look the Ui was last given (it is parsed again when 'style' differs) */
    int      style_errors;   /* how many times a style's text was refused (0: the files are sound) */
    int      backdrop;  /* what lies behind the screen: 0 the live world dimmed, 1.. a picture (lab_ui_screen.c) */
    bool     orbits;    /* OPTIONS: the bodies' paths are drawn */
    bool     arrows;    /* OPTIONS: a pin out of the picture is an arrow at the edge */
    float    speed;     /* OPTIONS: how fast the bodies circle, 0..2 */
    int      bodies;    /* OPTIONS: how many, 1..LAB_UI_SCREEN_BODIES */
    int      picked;    /* the body chosen by its pin, or -1 */
    int      picks;     /* how many times a pin was chosen (the tests read it) */
    int      opens;     /* how many times the screen was opened */
    float    orbit, prev_orbit;   /* the bodies' common angle, radians (prev_: last tick's, for smooth drawing) */
    float    swing, prev_swing;   /* the camera's clock, seconds: it looks left and right as this runs */
} LabUiScreen;

/* Who gets BACK now (the labs' World passes this on: game/world.c): the
 * lab while its screen is open, so Backspace and pad B shut it. */
GameBack lab_ui_screen_answer(const LabUiScreen *s);

/* This lab's entry in the table (made by its LAB_DEFINE, game/lab.h): the World compares with it to know the lab is open. */
extern const LabDef lab_def_ui_screen;
