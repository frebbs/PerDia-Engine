/* =============================================================================
 * ui/speech.h: a line of words over something, for a moment
 *
 * What a character says ("LOCKED. I NEED A KEY"), or the name of the thing
 * under the mouse ("CHEST"). Two parts:
 *
 *   label_draw   words on a dark plate, centred over a point of the SCREEN,
 *                kept inside the screen's edges. For a name under the mouse.
 *   Speech       one line that stays up for a number of seconds and fades
 *                at the end: speech_say sets it, speech_update counts it
 *                down each tick, speech_draw shows it over a point.
 *
 * The words are COPIED into the Speech (a fixed array of characters), so
 * the caller's string need not outlive the call. Use the vector font's
 * characters: printable ASCII (render/vecfont.h).
 *
 * Points are in screen units: for something in the world, pass
 * camera_to_screen of its place and draw after camera_end.
 *
 * A Speech is a plain struct owned by the game (a field of its World), so
 * speech_say and speech_update can run in the World's rules and the
 * drawing reads it afterwards. Used by rooms (what the player says, the
 * name under the mouse) and orbit (the radio).
 *
 * Example (from rooms/game/world.c and world_draw.c):
 *     speech_say(&w->said, "LOCKED. FIND THE KEY", tune.speech_time);
 *     speech_update(&w->said, dt);
 *     speech_draw(&w->said, r, camera_to_screen(&w->camera, w->player.pos), 26.0f, words);
 * ============================================================================= */
#pragma once

#include <stdbool.h>
#include "render/renderer.h"

/* The size of Speech.text, the final '\0' included: at most 79 characters show. */
enum { SPEECH_TEXT_MAX = 80 };

/* One line being said and how long it still shows. A zeroed Speech says
 * nothing; there is no init. */
typedef struct Speech {
    char  text[SPEECH_TEXT_MAX];   /* the line, always ending in '\0' */
    float time_left;               /* seconds it still shows; 0 = nothing said */
} Speech;

/* Says 'text' for 'seconds' (replacing anything still showing). 'text' is
 * copied, so it is only borrowed for the call; NULL or "" says nothing. A
 * line too long for the array is cut short. */
void speech_say(Speech *s, const char *text, float seconds);

/* Counts the line down; call once a tick. */
void speech_update(Speech *s, float dt);

/* True while a line is showing. */
bool speech_active(const Speech *s);

/* Draws the line on a plate (label_draw) with the top of its letters
 * 2.5 * 'size' above screen point 'over' (a character's head); it fades out
 * over its last 0.3 seconds. Nothing is drawn when nothing is being said. */
void speech_draw(const Speech *s, Renderer *r, Vec2 over, float size, Color color);

/* Draws 'text' (borrowed, only read) on a dark plate, centred on 'at.x'
 * with the top of its letters at 'at.y', moved as needed to keep the plate
 * on the screen. The plate's darkness follows color.a. */
void label_draw(Renderer *r, const char *text, Vec2 at, float size, Color color);
