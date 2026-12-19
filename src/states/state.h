/* =============================================================================
 * states/state.h: the screen STATE STACK (the thirteen screens: title, play,
 * pause, settings, achievements, controls, accessibility, the demo, launch,
 * name entry, high scores, HOW TO PLAY and the list of save slots; StateId lists them)
 *
 * The game is always on some screen: the title menu, playing, paused, the
 * settings. Each screen is a STATE with three functions:
 *
 *   enter   called when it becomes active (set up its menu, start music)
 *   update  called once per tick while it's on TOP of the stack
 *   draw    called every frame
 *
 * The states sit on a STACK. Pausing PUSHES the pause state on top of play;
 * resuming POPS it off again, and play continues exactly where it was,
 * because nothing about it changed. Only the top state updates, so
 * everything underneath is frozen. An "overlay" state (pause, settings) is
 * drawn ON TOP of the state below it, which stays visible behind it.
 *
 * Each state is a StateDef: a struct of FUNCTION POINTERS. A function
 * pointer holds the address of a function, and calling through it calls that
 * function. The stack code can therefore run any state without knowing
 * which one it is: 'def->update(app, dt)' calls title_update, play_update...
 * depending on what's on top.
 *
 * Engine-only: the App owns the one StateStack (app->states) and the
 * state files in states/ are the engine's; a game supplies no states of its
 * own (it fills HOW TO PLAY's pages through states/howto.h). The pattern:
 * a fixed-size stack of ids with a table of const StateDefs, all static
 * data, nothing allocated.
 *
 * Example (from states/pause.c):
 *     const StateDef STATE_DEF_PAUSE = {
 *         .name = "pause", .overlay = true,
 *         .enter = pause_enter, .update = pause_update, .draw = pause_draw,
 *     };
 *     // in pause_update, on a menu choice:
 *     if (m->selected == ITEM_SETTINGS) state_push(app, STATE_SETTINGS);
 *     else                             state_reset(app, STATE_TITLE);
 *     return;   // the stack has changed
 * ============================================================================= */
#pragma once

#include <stdbool.h>
#include "states/howto.h"   /* HOW TO PLAY's pages and accessors (declared there, defined in howto.c) */

/* Forward declaration (see hud.h): the states take an App pointer, and
 * app.h includes this file, so we can't include app.h here. */
struct App;

/* Every screen, by number: the index into the table of StateDefs. */
typedef enum StateId {
    STATE_TITLE,
    STATE_PLAY,
    STATE_PAUSE,
    STATE_SETTINGS,
    STATE_ACHIEVEMENTS,
    STATE_CONTROLS,       /* M10: key rebinding (from settings) */
    STATE_ACCESS,         /* M10: accessibility options (from settings) */
    STATE_DEMO,           /* attract mode: the scripted player plays (from an idle title) */
    STATE_LAUNCH,         /* choose mode and difficulty (from PLAY on the title) */
    STATE_NAME_ENTRY,     /* M13: type initials for a new high score (over the game-over screen) */
    STATE_HISCORES,       /* M13: the top-10 tables (from the title, or after the name entry) */
    STATE_HOWTO,          /* M13: HOW TO PLAY (from the title) */
    STATE_SLOTS,          /* the list of save slots (from a game's title row answering FRONT_ROUTE_SLOTS) */
    STATE_COUNT           /* how many there are; also "none" (state_top of an empty stack) */
} StateId;

/* One screen's definition: its name, whether it is an overlay and its
 * three functions. Each is a 'const' global in its own .c file. */
typedef struct StateDef {
    const char *name;                               /* for the log */
    bool overlay;                                   /* draw the state below first */
    void (*enter)(struct App *app);                 /* a pointer to a function taking an App * */
    void (*update)(struct App *app, float dt);
    void (*draw)(struct App *app, float alpha);
} StateDef;

/* The deepest the stack can go; a push beyond it is logged and ignored. */
enum { STATE_STACK_MAX = 8 };

/* The stack of screens, the top one active. A plain value inside App. */
typedef struct StateStack {
    StateId items[STATE_STACK_MAX];   /* items[0] is the bottom, items[count-1] the top */
    int     count;
    float   fade;   /* M10: 1 = just switched screens (black), falls to 0 = fully shown */
} StateStack;

/* Each state's definition, in its own .c file. 'extern' says "this exists,
 * defined elsewhere": the linker connects it. */
extern const StateDef STATE_DEF_TITLE;

/* Takes a title action as if its row had been chosen (its route followed,
 * its sound played): for a state that was opened over the title and has
 * been popped, such as the answer YES of a question (states/slots.c). */
void title_do_action(struct App *app, int action);
extern const StateDef STATE_DEF_PLAY;
extern const StateDef STATE_DEF_PAUSE;
extern const StateDef STATE_DEF_SETTINGS;
extern const StateDef STATE_DEF_ACHIEVEMENTS;
extern const StateDef STATE_DEF_CONTROLS;
extern const StateDef STATE_DEF_ACCESS;
extern const StateDef STATE_DEF_LAUNCH;
extern const StateDef STATE_DEF_DEMO;
extern const StateDef STATE_DEF_NAME_ENTRY;
extern const StateDef STATE_DEF_HISCORES;
extern const StateDef STATE_DEF_HOWTO;
extern const StateDef STATE_DEF_SLOTS;

/* HOW TO PLAY's pages and their read-only accessors (howto_page_count,
 * howto_title, ...) are declared in states/howto.h, beside the screen that
 * defines them (states/howto.c); it is included at the top of this file,
 * so a file that includes state.h still sees them. */

/* Stack operations. They call the new top state's 'enter'. Call them from
 * a state's update and return straight after: the stack has changed.
 * A change of FULL screen (not an overlay like pause) fades the new screen
 * in from black (M10 polish): the switch itself is instant, so input never
 * waits on the effect. */
void state_push(struct App *app, StateId id);
void state_pop(struct App *app);            /* the state below is NOT re-entered */
void state_reset(struct App *app, StateId id);  /* clear the stack, then push 'id' */

/* The top state's id, or STATE_COUNT if the stack is empty. */
StateId state_top(const StateStack *stack);

/* What is on screen, worked out from the stack, for a game's hooks
 * (TD-015): GAME_ART_WANTED_ON is handed one every frame. A plain value
 * (no pointers), so it can be copied and kept. 'shown' is the lowest screen
 * drawn this frame: the top one, or the full screen under the overlays on
 * top (PLAY under PAUSE). On an empty stack every id is STATE_COUNT and every
 * flag false. */
typedef struct ScreenView {
    StateId top;              /* the screen that takes the input */
    StateId bottom;           /* the lowest one on the stack (the title, a game, the demo) */
    StateId shown;            /* the lowest one drawn this frame */
    bool game_shown;          /* a game is drawn: 'shown' is PLAY or the DEMO (under the pause menu too) */
    bool game_waiting;        /* a game is on the stack, drawn or covered (paused, under SETTINGS or the name entry): it comes back, so its pictures are wanted again */
    bool backdrop_shown;      /* the menus' backdrop is drawn: 'shown' is any other screen (settings, controls and the name entry too) */
    bool title_loop_shown;    /* the title's picture is drawn: the title, the launch screen, achievements, high scores or HOW TO PLAY ('in_menus' of GAME_ART_WANTED) */
} ScreenView;

/* The ScreenView of 'stack' (only read). A pure function: the same stack
 * gives the same answer, so a test can make stacks by hand. */
ScreenView state_view(const StateStack *stack);

/* Runs the top state's update / draws the visible states (bottom first). */
void state_update(struct App *app, float dt);
void state_draw(struct App *app, float alpha);
