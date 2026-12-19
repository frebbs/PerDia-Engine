# The screens round the game, and the HUD

Part of the guide to making a game on PerDia Engine: [the contents](../MAKING_A_GAME.md). For every kind of game. The menus, the screens and the HUD. (The map and the radar are in [3D recipes](07-3d-recipes.md); the large HUD, a
bar for a share and the inventory row in [the shared helpers](03-rules-and-lists.md).)

**Which HUD to use.** The engine has two ways to put words and numbers over a game, and a game may use both.
- **An arcade game** (a fixed shooter, a side view, anything in the neon look) uses `ui/hud.h` and the vector font,
  as the example games do: `hud_text` at one of nine anchors, `hud_bar`, the radar, the minimap, the inventory row.
  They are drawn in the scene, so they bloom with the world. The first half of this chapter is about them.
- **A world, a viewer or a 3D game** whose picture should not be covered by neon text uses the interface's PIECES
  (`ui/ui.h`) in the clean style: panels with rows of readouts, bars, key prompts, and things to act on with the
  pointer, the keys or a pad (buttons, switches, sliders, steppers, choices, lists). They are drawn in the interface's layer,
  after the bloom, in a real font, sharp at the window's own pixels. From "The layers of a frame" down, this
  chapter is about them.
- **Both in one game** is fine: a bloomed score in the corner from `hud_text` and a clean options panel made of
  pieces draw in the same frame. Each piece of drawing goes to the layer in force when it is called, and the pieces
  put the layer back when they are done. The pieces also take the neon style (`ui_style_neon`: the vector font, in
  the scene), for an arcade game that wants panels and sliders in its own look.

The screens round a game (title, launch, pause, settings, accessibility, controls, how to play, high scores,
achievements, name entry) are the engine's and are not made of either. Each is drawn from a TABLE OF PARTS a game may
change: where every part is, how its words are drawn, what lies behind, and parts of the game's own ("A screen as a
table of parts" below). Their colours come from a theme, the title's rows from a table of rows, and their words from
the game's lists: the hooks below.

**The HUD somewhere else.** `hud_text(r, anchor, margin_x, margin_y, line, text, size, colour)` with one of nine anchors. Keep the
anchors as whole numbers in the tuning file (`hud_score_anchor = 6`) and the HUD moves without a change to the code.

**The menus' backdrop of drifting lights.** `render/backdrop_lights.h` draws rising motes, blinking fireflies and falling
spores, all from the clock. A game's `backdrop_draw` fills a `BackdropLights` style (start from
`backdrop_lights_default()`, set its counts, colours and numbers, from `tune.*` to keep them tunable) and calls
`backdrop_lights_draw`: `halls/game/backdrop.c` is the whole of it. A game with a light of its own calls
`backdrop_lights_motes`, `_spores` and `_fireflies` and draws its own between them, at `backdrop_lights_time(tick, alpha)`.

**The performance overlay, and lines of your own** (engine 0.32, `ui/perf_overlay.h`). F12 in every build (or SETTINGS:
PERFORMANCE; `PERDIA_PERF=1` for a snapshot run) shows a panel over everything: fps, the average and p99 frame over the
last second, the CPU's own time, the swapchain and pacer waits, the cap and how it is kept, the depth pass's vertices,
instances and lights, and a graph of the last 240 frames with 16.7 ms and the cap marked; `PERDIA_PERF_LOG=1` writes the
summary to the log once a second. SDL3's GPU API has no timestamp queries, so the GPU's own time is shown only with
`PERDIA_PERF_GPU=1`: each frame then waits for its GPU work right after submitting it (a fence), so CPU and GPU no longer
overlap and the fps is lower than in play; without it the swapchain wait is the hint. It costs about 0.013 ms of CPU a frame while shown and nothing hidden. To add numbers
of your own (live walkers, cars on the roads), name a function in `game/game_info.h`:
```c
#define GAME_PERF_LINES my_perf_lines   /* int my_perf_lines(const World *w, char lines[][PERF_LINE_LEN], int max); */
```
It writes up to `max` lines (about 46 characters fit; the font's characters only) and returns how many; it is called
twice a second while the overlay shows, never otherwise. F12 cannot be bound to an action.

**The launch screen's lines under a craft** (`states/launch_lines.h`). Under the chosen craft's name and its line about
it, the launch screen prints lines of numbers. Without a hook it is the engine's one line of shot stats (`SPEED 100%   SHOT
SPEED 100%   SHOTS 1`, from `ShipDef`'s `speed`, `shot_speed`, `extra_shots` and `tune.player_shots`). A game without
shots, or with other numbers, names its own function in `game/game_info.h`:
```c
#include "states/launch_lines.h"   /* LAUNCH_LINE_LEN */
int my_launch_lines(int ship, char lines[][LAUNCH_LINE_LEN], int max);
#define GAME_LAUNCH_LINES my_launch_lines
```
It writes up to `max` lines (`LAUNCH_LINES_MAX`, 4) for craft `ship` and returns how many; 0 shows none. Its `ShipDef`
then needs no speed or shot numbers. The word for a craft on every screen is `GAME_WORD_CRAFT` (`core/words.h`). The
lines are built by a pure function, `launch_lines_for`, so a test can read exactly what the screen will print; the
labs' LAUNCH LINES lab shows a hook's lines, the default and none side by side.

**Words on screen.** The vector font (`render/font.h`, its glyphs in `render/vecfont.h`) draws every printable ASCII
character, upper and lower case and every sign, in three faces: the DISPLAY face, the engine's look with every glyph one
width (`font_draw_text`: the HUD, the menus, titles); the READING face, finer and proportional, for longer text
(`font_draw_face_text(r, VECFONT_READING, ...)`); and the ROUND face (`VECFONT_ROUND`), proportional with true curves
(a bowl is an arc drawn as short chords), open counters and a two-storey 'a', for worlds and longer interface text. It
costs more strokes a glyph than the other two (about 7 on average), so a screen full of it draws more lines. Every
`font_draw_face_*`, measuring and wrapping call takes any of the three. The engine's screens write their words in
capitals; a game's tests check the words it puts on screen with `vecfont_drawable` (no control characters, nothing
past ASCII: an accented letter is drawn as '?'). The VECFONT lab shows the three faces, the wrapping below and a page
of styled text. The engine has a second kind of font beside the vector one, a real typeface: "A real font" below.

**Styled words: weight, slant, a gradient, a shadow** (`render/font.h`). `font_draw_text` and `font_draw_face_text`
draw one look: one colour, the face's own weight, upright. A `FontStyle` says the rest, in any of the three faces:
`weight` (a multiple of the face's own stroke), `slant` (0.2 is italic), `color_low` (a gradient from the capitals'
top to the baseline), `shadow` and `shadow_offset` (a copy drawn first, for words over a bright picture), `glow`
(above 1 it blooms in the scene), `spacing` (extra room after each glyph, in grid units) and `round` (strokes with
round ends, so bold curves and corners join smoothly: for the round face and for big or bold text). Start from
`font_style(face, colour)`, which draws exactly what `font_draw_face_text` draws, and set only what is wanted: a
zeroed field is the plain choice. `font_draw_styled` takes the same place, size and alignment as the plain calls,
`font_draw_styled_span` draws one line of a `vecfont_wrap`, and `font_styled_width` measures with the style's spacing.
<!-- from: labs/game/lab_vecfont.c -->
```c
    FontStyle st = font_style(face, color);
    const bool all = row == STYLE_ROWS - 1;   /* the last row: everything at once */
    if (row == 1 || all) st.weight = 1.8f;
    if (all) st.round = true;   /* round ends: the big titles' bold curves and corners join smoothly */
    if (row == 2) st.weight = 0.6f;
    if (row == 3 || all) st.slant = 0.2f;
    if (row == 4 || all) st.color_low = WARM;
    if (row == 5 || all) st.shadow = SHADE;
    ...
            font_draw_styled(r, SAMPLE, vec2(left, STYLE_TOP + STYLE_ROW * (float)row), sample, FONT_ALIGN_LEFT, &st);
```

**A real font: Inter, sharp at any size** (`render/sdffont.h`). Beside the vector font the engine carries Inter, a
typeface made for screens (SIL Open Font License), in two weights: `SDFFONT_REGULAR` and `SDFFONT_SEMIBOLD`. The build
bakes each into an atlas of distances to the glyphs' outlines, compiled into the program, so one atlas draws sharp
text from a 12-unit label to a 96-unit title, at 1080p and at 4K, and no font file is opened while the game runs.
`sdffont_draw(r, face, text, pos, size, align, flags, colour)` draws with the renderer's own copy of the font, made
the first time it is asked for (about 3.5 MB of texture, once): a game that only uses the vector font never pays for
it. `pos`, `size` (the capitals' height) and `align` mean what they mean to `font_draw_text`, so a call can swap one
font for the other and keep its place. Text is UTF-8: ASCII and Latin-1 (accented letters, the pound, yen and degree
signs) are drawn, anything else as '?'. Pairs of letters are kerned. `SDFFONT_TABULAR` in `flags` gives every digit
the same width, so a number that changes every tick keeps its digits in their columns. `sdffont_text_width`,
`sdffont_line_metrics` and `sdffont_wrap` (the rules of `vecfont_wrap`) measure with no GPU, so a World or a test can.
It draws in the scene (bright text blooms like anything else) and in the interface's layer (it does not). The lab's
snippet draws through an `SdfFont` of its own (`sdffont_draw_text`, for code that keeps one); with `sdffont_draw`
the second argument goes. The SDF FONT lab shows both weights at seven sizes beside the vector font, and the atlas.
<!-- from: labs/game/lab_sdffont.c -->
```c
    sdffont_draw_text(r, f, SDFFONT_SEMIBOLD, "Tabular", vec2(NUMBER_X, NUMBER_Y), LABEL_SIZE, FONT_ALIGN_LEFT, 0, DIM);
    sdffont_draw_text(r, f, SDFFONT_REGULAR, number, vec2(NUMBER_X, NUMBER_Y + NUMBER_STEP), NUMBER_SIZE,
                      FONT_ALIGN_LEFT, SDFFONT_TABULAR, TEXT);
```

**The screens' colours: a theme** (`ui/theme.h`, engine 0.28). The title, the menus, the launch, settings, controls,
achievements, high-score, name-entry, pause and how-to-play screens, the DEMO label and the achievement toast take their
colours from one `UiTheme`, by role: `heading` (the logo, the headings, the toast's frame), `subtitle`, `hint`,
`item` and `selected` (a menu's rows), `value`, `bar_off`, `text`, `row`, `empty`, `best`, `warning`, `done`,
`locked`, `letter`, `slot` and `panel`. The defaults are the engine's magenta and cyan. For a game's own look, name a
function in `game/game_info.h` and change only the roles it wants:
```c
/* game/game_info.h */
#define GAME_UI_THEME my_ui_theme
struct UiTheme;
void my_ui_theme(struct UiTheme *theme);

/* game/menus.c */
#include "ui/theme.h"
void my_ui_theme(UiTheme *theme)
{
    theme->heading  = (Color){ 1.0f, 0.55f, 0.15f, 1.0f };   /* amber headings and logo */
    theme->selected = (Color){ 1.0f, 0.8f, 0.3f, 1.0f };
}
```
The engine fills the theme with the defaults and calls the function once, before the first screen is drawn.
`ui_theme()` gives the theme in use to a game's own screens too (its backdrop, its HUD), so they match. The theme
recolours a role on every screen at once; one part of one screen is given another role, a colour of its own, another
face or another place in its screen's table ("A screen as a table of parts" below), whose parts name their colours
by these roles, so a default table follows the theme. The band under each row of HOW TO PLAY is a role too
(`row_panel`): a theme in other colours gives it one to suit.

**The screens' words, rows and kind** (`core/words.h`, `core/project.h`, `states/screen_tables.h`). What the engine's
screens SAY is the game's as well, in `game/game_info.h`, with no function:

| The game wants | It defines |
|---|---|
| another word for anything a screen prints (a heading, a row, a value, a key hint, LOCKED) | that word's `GAME_WORD_*` (`core/words.h` lists every one with its default: `GAME_WORD_HEAD_PAUSE`, `GAME_WORD_ROW_RESUME`, `GAME_WORD_SET_GLOW`, `GAME_WORD_HINT_SETTINGS` ...) |
| one of the ENGINE's stats off the stats page (no score, no lives, no combos) | its label as nothing: `#define GAME_WORD_STAT_BEST_COMBO ""` (the rule a game's own stats have in `game/stats.def`; the stat is still counted and saved) |
| no GRAPHICS, BACKGROUND, GLOW or CRT EFFECT row on the settings screen (no art files to switch to, no arcade tube) | `GAME_SETTINGS_NO_GRAPHICS`, `GAME_SETTINGS_NO_BACKGROUND`, `GAME_SETTINGS_NO_BLOOM`, `GAME_SETTINGS_NO_CRT` (as `GAME_ACCESS_NO_*` on the accessibility screen; the setting behind a row left out stays at its default) |
| a front end for a game played through: PLAY and QUIT TO TITLE, the achievements, no score tables, name entry or demo | `#define GAME_KIND_CAMPAIGN 1` (the third kind beside a world, the default, and `GAME_KIND_GAME`) |
| another word before the version in the title's corner | `GAME_WORD_VERSION` |

The rows are switches and not a table handed to a hook, on purpose: a row's setting, its saved line and what applies
it are the engine's, so a game says which rows mean nothing to it and the engine keeps the rest working. A row is
never hidden by itself (GRAPHICS when no picture happened to load): the menu a player learns would change with the
files on the disk.

**Text wrapped in a box** (dialogue, notes, a page of help). `vecfont_wrap` splits a text into lines at most a width
wide (at spaces; at a '\n'; inside a word only when the word alone is too wide), into an array of `VecFontSpan` the
caller owns, and returns how many lines the WHOLE text needs, so a box that holds fewer can page on. Each span is drawn
with `font_draw_face_span`; `vecfont_line_height` is the step from one line to the next. All of `render/vecfont.h` is
pure, so a World can measure text (does this line fit the speech box?) and tests run it headless.
```c
VecFontSpan lines[8];                                   /* the box holds 8 lines; the spans point into 'text' */
const int need = vecfont_wrap(VECFONT_READING, text, 26.0f, box_w, lines, 8);
const float step = vecfont_line_height(VECFONT_READING, 26.0f);
for (int i = 0; i < SDL_min(need, 8); i++) {
    font_draw_face_span(r, VECFONT_READING, text + lines[i].start, lines[i].length,
                        vec2(box_x, box_y + step * (float)i), 26.0f, FONT_ALIGN_LEFT, TEXT);
}
/* need > 8: more than the box holds; the next page is the text from lines[7].start + lines[7].length on */
```

**A dialogue box over the scene** (`ui/dialogue.h`). It plays a scene of a `Script` (`systems/script.h`) for the
player: the speaker's name in their colour, the line typed out a few characters at a time and paged by `vecfont_wrap`
at the box's width, the options of a choice with a marker, a blinking "go on" marker. A `Dialogue` is plain data in
the World (its flags with it); its rules are pure, so tests play scenes headless. Fill a `DialogueConfig` from
`dialogue_config_default()` and put in what is the game's: its speakers (`DialogueSpeaker`: the script's actor name,
`"son_*"` for a prefix, the name shown, a colour), its events (`on_line`, `on_blip`, `on_choice_moved`,
`on_choice_made`; `EVT_COUNT` for none) and its `sound` verb (the verb's place in its verb array: the first argument
names one of the game's events, which the box pushes). Sizes and pace may come from the game's tuning.
```c
DialogueConfig cfg = dialogue_config_default();
cfg.speakers = SPEAKERS;  cfg.speaker_count = SPEAKER_COUNT;
cfg.on_blip = EVT_TYPE_BLIP;  cfg.sound_verb = VERB_SOUND;

dialogue_reset(&w->dlg);                                 /* a new game */
dialogue_play(&w->dlg, &script, (const char *[]){ "1.1", "1.2" }, 2);   /* scenes in a row */

DialogueInput di = { .go_on = input_pressed(in, ACTION_USE), .move = up_down_pressed, .done = goal_done,
                     .point = dialogue_option_at(&w->dlg, &cfg, vec2(in->mouse_x, in->mouse_y)) };
dialogue_update(&w->dlg, &script, &cfg, &di, dt, &w->events);   /* then carry out w->dlg.run.cmds[] */

dialogue_draw(&w->dlg, &script, &cfg, r, time);          /* after the HUD, in screen units */
```
"Go on" shows a page still typing at once, then turns the page, then moves the script on. `auto_advance` (the
config's, a player's setting, or the Dialogue's own, a demo's) turns a typed page by itself after its reading time;
a choice always waits. A game's test checks its lines fit: `vecfont_wrap(VECFONT_READING, text, cfg.text_size,
cfg.box_width, NULL, 0) <= DIALOGUE_MAX_SPANS`. The DIALOGUE lab plays a scene in the box.

**A front end for a story: your own title menu** (`ui/front_menu.h`). The title's rows are a table, a `FrontMenu` of
`{ words, value, action }`; out of the box it is the arcade one (PLAY to the launch screen, HOW TO PLAY, HIGH SCORES,
ACHIEVEMENTS, SETTINGS, QUIT, and a game over asking for initials). A story game names its own rows and its answer to
them in `game/game_info.h`, and switches off what it has no use for:
```c
/* game/game_info.h */
#define GAME_FRONT_NO_LAUNCH   /* a choice starts play at once: no mode, difficulty or craft to pick */
#define GAME_FRONT_NO_DEMO     /* an idle title stays on the title */
#define GAME_DEV_NO_WAVES      /* Debug cheats: no F6 / F10 (clear, skip a wave), no world_cheat_skip_wave / _clear_wave to write */
#define GAME_DEV_NO_IMMORTAL   /* Debug cheats: no F9, no world_cheat_set_immortal to write */
/* (no GAME_SCORE_RUN: no HIGH SCORES row, no hi-score line, no name entry after a game) */
#include "ui/front_menu.h"   /* FrontMenu, FrontFlags, FrontRoute: plain types, no engine state */
struct GameSetup;
void story_front_menu(FrontMenu *menu, const FrontFlags *flags);
FrontRoute story_front_chosen(int action, struct GameSetup *setup);
#define GAME_FRONT_MENU   story_front_menu
#define GAME_FRONT_CHOSEN story_front_chosen

/* game/front.c */
#include "ui/front_menu.h"
enum { STORY_NEW = FRONT_ACTION_GAME, STORY_CONTINUE, STORY_LOAD, STORY_CHAPTERS };
void story_front_menu(FrontMenu *menu, const FrontFlags *flags)
{
    (void)flags;
    front_menu_clear(menu);   /* handed the arcade rows: keep, add to or clear them */
    if (story_has_save()) front_menu_add(menu, "CONTINUE", story_save_label(), STORY_CONTINUE);
    front_menu_add(menu, "NEW GAME", "", STORY_NEW);
    front_menu_add(menu, "LOAD", "", STORY_LOAD);
#ifndef NDEBUG
    front_menu_add(menu, "CHAPTERS", "DEBUG", STORY_CHAPTERS);
#endif
    front_menu_add(menu, "SETTINGS", "", FRONT_ACTION_SETTINGS);   /* the engine's own screens stay one row away */
    front_menu_add(menu, "QUIT", "", FRONT_ACTION_QUIT);
}
FrontRoute story_front_chosen(int action, GameSetup *setup)
{
    if (action == STORY_LOAD && !story_has_save()) return FRONT_ROUTE_NONE;   /* the "denied" sound */
    setup->opening = action;   /* a field of the game's own GameSetup: the World opens on it */
    return FRONT_ROUTE_PLAY;
}
```

`front_menu_insert(menu, index, words, value, action)` puts a row at `index` (0: the top) and moves the rest down, with the limits of `front_menu_add`: a game that fills the menu in one place and decides on a CONTINUE row in another needs no copy.

The title calls the menu hook each time it opens (so CONTINUE appears once there is a save) and the chosen hook for a
row whose action is the game's own, handing it the `GameSetup` PLAY would start with (`app_game_setup`: the settings'
mode, difficulty and craft, a fresh seed, the game's own fields zero). The answer goes through `front_route`, a pure
function held to the flags (a game's LAUNCH with no launch screen is PLAY, its SCORES with no tables nothing). A screen
of the game's own, a load list or a chapter list, is not an engine state: the route is PLAY, and the World opens on
that screen from its setup, draws it and starts the story from it. A game naming none of these has the arcade front end
unchanged. **A question before going on** (a NEW GAME that would lose a save): the game's action answers
`FRONT_ROUTE_ASK` and `GAME_FRONT_ASK(action, question)` fills a `FrontQuestion` with `front_question_set(question,
"NEW GAME", "START A NEW GAME?", "THE SAVED LEVEL IS LOST", STORY_NEW_SURE)`: the heading, the question, the line
under it and the game's own action YES takes (`STORY_NEW_SURE`, not a row: `GAME_FRONT_CHOSEN` answers it `FRONT_ROUTE_PLAY`
or `FRONT_ROUTE_SLOTS`). The screen is the save slots' own panel and keys, NO chosen to start with; NO, BACK and Esc
return to the title in one press. Without the hook, or with a question whose line is empty, the choice is denied. The STORY FRONT END lab (`PERDIA_LAB=story_frontend`) walks a story's table through the same routing.

**A screen as a table of parts** (`ui/screen_layout.h`, `ui/title_layout.h`, `states/screen_tables.h`). Every screen
round a game is drawn from a `ScreenLayout`: a list of `ScreenPart`s in DRAWING ORDER, each one thing on the screen
(the backdrop, a veil or a panel over it, the heading, the rule under it, a line of words, the menu, the hint), with
a place, a size, an alignment and the way its words are drawn. The engine makes each screen's default table (the
screen as every game has had it) when the screen opens and hands it to the game's hook, which moves, restyles,
removes and adds parts. A game naming no hook has every screen as it was, vertex for vertex. Two optional hooks,
named in `game/game_info.h` (a third, `GAME_SCREEN_ROW_DRAW`, draws a menu's rows, and a fourth, `GAME_SCREEN_TICK`,
plays a screen's own sounds: below); that header is included
everywhere, so it only names the types:
```c
struct Renderer;       /* only named here: a pointer needs no more than the type's name, */
struct Art;            /* and this header is included everywhere and pulls in nothing */
struct ScreenLayout;
struct ScreenBox;
void orbit_screen_layout(int screen, struct ScreenLayout *layout);
void orbit_screen_draw(struct Renderer *r, const struct Art *art, int screen, int part_id, const struct ScreenBox *box, float time);
#define GAME_SCREEN_LAYOUT orbit_screen_layout
#define GAME_SCREEN_DRAW   orbit_screen_draw
```
`GAME_SCREEN_LAYOUT(screen, layout)` is called each time a screen opens, for EVERY screen, and the table it is handed
is already FILLED with that screen's default. So the hook looks at `screen` (a `ScreenId`: `SCREEN_TITLE`,
`SCREEN_LAUNCH`, `SCREEN_PAUSE`, `SCREEN_SETTINGS`, `SCREEN_ACCESS`, `SCREEN_CONTROLS`, `SCREEN_HOWTO`,
`SCREEN_HISCORES`, `SCREEN_ACHIEVEMENTS`, `SCREEN_NAME_ENTRY`) before it changes anything, and leaves the screens it
does not name alone. A hook that moved "the menu" without looking would move it on every screen that has one. PerDia
Orbit changes three:
```c
void orbit_screen_layout(int screen, ScreenLayout *layout)
{
    /* The hook is asked for every screen: the ones not named keep the engine's table. */
    switch (screen) {
    case SCREEN_TITLE:    title_layout(layout); break;
    case SCREEN_PAUSE:    pause_layout(layout); break;
    case SCREEN_SETTINGS: settings_layout(layout); break;
    default:              break;
    }
}
```
*The title first.* Its default table is, in drawing order: BACKDROP, HEADING (the logo), RULE (the line under it),
SWEEP (the light that crosses it), TEXT (the tagline, id `TITLE_TEXT_TAGLINE`), MENU, TEXT (the hi-score,
`TITLE_TEXT_HISCORE`), HINT. `ui/title_layout.h` has three other layouts to start from, each a function that
REARRANGES a table already made (it moves the parts it finds and leaves the rest, so it also works on a table the
game has changed): `title_layout_left` (logo, tagline and menu down the left third, left-aligned, the rest free for
the game's part or its world), `title_layout_low` (the world first: a small logo top-left, the menu a short column
standing on the bottom-left, hi-score and hint bottom-right) and `title_layout_poster` (the logo large along the
bottom, the menu right-aligned at the right edge). Orbit takes the left one and adds a part of its own:
```c
static void title_layout(ScreenLayout *layout)
{
    title_layout_left(layout);
    ScreenPart fighter = screen_part(SCREEN_PART_GAME, PART_FIGHTER, HUD_CENTRE, vec2(FIGHTER_X, FIGHTER_Y), 0.0f);
    fighter.width = FIGHTER_BOX;
    fighter.height = FIGHTER_BOX;
    screen_layout_add(layout, &fighter);
}
```
*A part the game draws.* A `SCREEN_PART_GAME` part has a box (its place is the box's MIDDLE, its `width` and
`height` the box's size) and an id of the game's own. It is drawn, at its place in the order, by the second hook,
`GAME_SCREEN_DRAW(renderer, art, screen, part_id, box, time)`: `box` is where the layout puts the part (a
`const ScreenBox *`, only read during the call) and `time` the menus' clock in seconds. Orbit draws its fighter's
mesh, turning, from a camera of its own whose picture's middle is the box's:
```c
void orbit_screen_draw(Renderer *r, const Art *art, int screen, int part_id, const ScreenBox *box, float time)
{
    (void)art;   /* the fighter here is its mesh, whatever pictures are loaded */
    if (screen != SCREEN_TITLE || part_id != PART_FIGHTER) return;
    /* A camera of its own whose picture's middle is the box's: above and
     * behind the fighter, as the launch screen's (game/ship.c). */
    const Vec2 mid = vec2(box->x + box->w * 0.5f, box->y + box->h * 0.5f);
    View3 v;
    const float depth = 9.0f;
    view3_init(&v, vec3(0.0f, depth * 0.35f, -depth), 0.0f, 0.35f, 0.6f, vec2((float)GAME_WIDTH, (float)GAME_HEIGHT), mid, 0.5f);
    ...
    mesh3_draw_oriented(r, &v, shapes_fighter(SHIP_BALANCED), vec3(0.0f, 0.0f, 0.0f), scale, &b, &style);
}
```
A GAME part may be added to any screen; without the hook it draws nothing. A game that draws the whole picture
behind a screen itself puts a GAME part FIRST in the table and sets the BACKDROP part's `backdrop` to
`SCREEN_BACKDROP_NONE`.

*A menu in the screen's own style.* The engine keeps a menu's rows: where they are, the keys and the pointer that
choose them, their sounds. Three things let a game restyle how they look on one screen (the MENU ROWS lab,
`PERDIA_LAB=menu_rows`, shows all three):
- **Its own chosen colour and marker.** A MENU part's `look` (a `MenuLook`, `ui/menu.h`) overrides the theme for that
  screen alone: `look.chosen` is the chosen row's colour and its marker's, `look.item` the other rows' (a colour whose
  alpha is 0 means the theme's), and `look.marker` the chosen row's marker (`MENU_MARKER_THEME`, the zero, is the
  theme's selector; `MENU_MARKER_HOLO`, `_CHEVRONS`, `_BAR`, or `MENU_MARKER_NONE` for none at all). The theme's frame
  and row numbers stay the theme's (`GAME_UI_THEME`).
- **Where the rows are, while a GAME part is drawn.** Inside `GAME_SCREEN_DRAW` (and only while a screen is being
  drawn), `screen_menu_rows(rows, max)` fills an array of `MenuRow` with the screen's menu rows: each row's band (as
  the pointer chooses it: `left`, `top`, `width`, `height`), where its label goes (`text_at`, `text_size`,
  `text_align`, `text_width`), its words (`item`) and whether it is `chosen`. A GAME part put before the MENU part in
  the table draws under the rows, so a smear or a glow behind the chosen row is:
  ```c
  MenuRow rows[SCREEN_ROWS_MAX];
  const int n = screen_menu_rows(rows, SCREEN_ROWS_MAX);
  for (int i = 0; i < n; i++) {
      if (rows[i].chosen) smear(r, rows[i].text_at, rows[i].text_width, rows[i].text_size);
  }
  ```
  Outside a draw it answers 0; `screen_layout_rows(layout, content, rows, max)` is the same for a layout and content
  in hand (a lab, a test).
- **The rows' words, drawn by the game.** A third optional hook draws a row's words itself; the engine still draws
  the marks round the rows:
  ```c
  struct MenuRow;
  bool my_screen_row(struct Renderer *r, const struct Art *art, int screen, const struct MenuRow *row, float time);
  #define GAME_SCREEN_ROW_DRAW my_screen_row
  ```
  It is asked for every row a MENU part draws, on every screen, so it looks at `screen` first and returns false for the
  rows it leaves to the engine (the controls screen's key rows and the achievements' list are drawn by those screens
  themselves, in the theme's look: neither the hook nor a part's `look` reaches them); true means it drew the row's label and value (or bar), and the engine draws none.
  `row->color` is the colour the engine would have used (the look's or the theme's); letters set one by one, a
  colour for each row, a scratched line under the chosen one are the game's to draw at `row->text_at`. With
  `look.marker = MENU_MARKER_NONE` the engine then draws nothing of the row but its frame and numbers, if the theme
  has them.
- **Sounds of the screen's own.** A fourth optional hook starts the game's own sounds while a screen is shown (a
  heartbeat in time with a pulse the GAME part draws, a whisper now and then, panned):
  ```c
  struct ScreenSounds;
  void my_screen_tick(int screen, float time, float dt, struct ScreenSounds *sounds);
  #define GAME_SCREEN_TICK my_screen_tick
  ```
  It is called once a TICK (the fixed ticks, not the drawn frames, so a snapshot run hears what a played one does)
  while `screen` is the top one: the title and every screen round it, the pause menu too, never a game or the demo.
  `time` is the same menus' clock `GAME_SCREEN_DRAW` is handed, at this tick, and `dt` the tick's length: the tick ran
  the clock over `(time - dt, time]`, so a sound timed to the picture is started on the tick whose window holds its
  moment, and a schedule worked out from a seed needs no state of its own. The hook adds what to start now with
  `screen_sounds_add(sounds, id, volume, pan)` (an `SfxId` of the game's `game/sfx.def`, 0..1, -1 left .. +1 right; at
  most `SCREEN_SOUNDS_MAX` a tick, false when full); the engine plays each as it plays the menus' own sounds, at the
  settings' volume. A screen left (another opened over it, a game started) is asked nothing more; a sound already
  started plays to its end. `app_screen_tick_hook_set` puts another function in the hook's place, for a test.

*Finding a part.* A shared part (BACKDROP, VEIL, PANEL, HEADING, RULE, SWEEP, MENU, HINT) is found by its kind:
`screen_layout_part(layout, SCREEN_PART_MENU, -1)` gives a pointer INTO the table to change the part in place, or
NULL when the table has none (so a hook checks, and a later engine that drops a part breaks nothing);
`screen_layout_find` gives its index. A TEXT part is found by the id of the line of words it shows, which
`ui/title_layout.h` and `states/screen_tables.h` name for every screen: `screen_layout_part(layout,
SCREEN_PART_TEXT, HISCORES_TEXT_TABLE)`. The pointer is good until the table is next added to, removed from or
reordered. Both examples wrap the finding and the placing in one small function:
```c
static ScreenPart *put(ScreenLayout *l, ScreenPartKind kind, HudAnchor anchor, float x, float y)
{
    ScreenPart *p = screen_layout_part(l, kind, -1);
    if (p == NULL) return NULL;
    p->anchor = anchor;
    p->offset = vec2(x, y);
    p->align = hud_align(anchor);
    return p;
}
```
*What can be changed.*
- Place: `anchor` (one of the nine of `ui/hud.h`) and `offset` from that anchor's point in screen units, x right
  and y down: the top-centre and (0, 470) is the middle of the screen, 470 down; the bottom-left and (80, -110) is
  80 in and 110 up. For words the point is the capitals' top; for a part with a box (GAME, VEIL, PANEL, an own part)
  the box's middle; for the MENU the block's top, middle or bottom, by the anchor's row, so a menu on a middle anchor
  stays centred whatever its number of rows and one on a bottom anchor grows upwards.
- Alignment: `align` (`hud_align(anchor)` suits the anchor): words and the menu's rows start at the point, are
  centred on it or end at it.
- Size: `size` is the capitals' height of a part's words (the MENU's rows': 0 is the standard); `width` is the
  widest the words may be, drawn smaller to fit (0: any), a valued menu row's width, or a box's width; `height` a
  menu row's height or a box's height.
- Words (`part->words`, a `ScreenWords`): `face` (`SCREEN_FACE_DISPLAY`, `_READING`, `_ROUND`, or the real font,
  `_REAL` and `_REAL_BOLD`), `role` (a colour of the theme by role: `SCREEN_ROLE_HEADING`, `_SUBTITLE`, `_HINT`,
  `_ITEM`, `_SELECTED`, `_VALUE`, `_TEXT`, `_WARNING`, `_BEST`, `_LETTER`) or `SCREEN_ROLE_OWN` with a `color` of the
  part's own, `alpha` (above 0: the colour's opacity, a role made fainter), `style` (a `FontStyle`'s weight, slant,
  gradient, shadow, glow and spacing, for the vector faces) and `layer` (`RENDER_LAYER_SCENE`, bloomed, the default;
  `RENDER_LAYER_UI`, crisp after the bloom). A TEXT part is given words of its own with `screen_part_set_text`.
- Removing, adding, reordering: `screen_layout_remove(layout, index)`; `screen_part(kind, id, anchor, offset,
  size)` makes a part coloured as that kind is by default, and `screen_layout_add` puts a copy LAST (drawn over the
  rest; -1 and nothing added when the table's `SCREEN_PARTS_MAX`, 16, are in use); `screen_layout_move(layout, from,
  to)` moves a part in the drawing order.

Orbit's pause menu goes down the left column: the VEIL is given a size, so it darkens its box and leaves the frozen
flight in view on the right, the PANEL is taken away, the heading and the menu move:
```c
static void pause_layout(ScreenLayout *layout)
{
    ScreenPart *p = put(layout, SCREEN_PART_VEIL, HUD_MIDDLE_LEFT, PAUSE_VEIL_W * 0.5f, 0.0f);
    if (p != NULL) {
        p->width = PAUSE_VEIL_W;
        p->height = (float)GAME_HEIGHT;
        p->words.color.a = PAUSE_VEIL;
    }
    screen_layout_remove(layout, screen_layout_find(layout, SCREEN_PART_PANEL, -1));   /* (no such part: nothing removed) */
    p = put(layout, SCREEN_PART_HEADING, HUD_TOP_LEFT, COLUMN_X, HEADING_Y);
    if (p != NULL) p->size = HEADING_SIZE;
    /* A middle anchor: the offset names the block's MIDDLE, whatever its rows. */
    p = put(layout, SCREEN_PART_MENU, HUD_MIDDLE_LEFT, COLUMN_X, 40.0f);
    if (p != NULL) p->height = PAUSE_ROW;
}
```
and its settings the same column, the rows keeping the height and size the engine worked out for this game's number
of rows:
```c
static void settings_layout(ScreenLayout *layout)
{
    ScreenPart *p = put(layout, SCREEN_PART_HEADING, HUD_TOP_LEFT, COLUMN_X, HEADING_Y);
    if (p != NULL) p->size = HEADING_SIZE;
    p = put(layout, SCREEN_PART_MENU, HUD_TOP_LEFT, COLUMN_X, SETTINGS_TOP);
    if (p != NULL) p->width = COLUMN_W;
    p = put(layout, SCREEN_PART_HINT, HUD_BOTTOM_LEFT, COLUMN_X, -HINT_UP);
    if (p != NULL) p->size = HINT_SIZE;
}
```
*The menu.* The pointer's boxes follow the MENU part: the engine places the screen's `Menu` from it
(`screen_layout_place_menu`), so rows that are moved, aligned or resized are clicked where they are drawn. A table
has one working menu: the first MENU part. A screen that is worked through its menu (the title, launch, pause,
settings, accessibility, controls) and is left with NO MENU part by the hook gets its default table back, whole: it
could never be left. The other four only read the keys and may be stripped to a backdrop. Menu rows may be in the
real font: a MENU part's `words.face` is its rows' face, any of the five, and its `words.layer` their layer, so a
menu can be Inter, crisp after the bloom:
<!-- from: labs/game/lab_screen_layout.c -->
```c
    p = put(l, SCREEN_PART_MENU, -1, HUD_TOP_LEFT, COLUMN_X, 300.0f);
    if (p != NULL) {
        p->words.face = SCREEN_FACE_REAL;   /* a menu's rows in the real font */
        p->words.layer = RENDER_LAYER_UI;
        p->width = 760.0f;
        p->height = 62.0f;
        p->size = 34.0f;
    }
```
(The lab's `put` also takes the part's id.) A game with a `Menu` of its own, outside these screens, sets the same
through `Menu.x`, `Menu.align` and `Menu.face` (`ui/menu.h`: a `MenuAlign` and a `MenuFace`; all zero is the menu as
it always was, centred in the display face).

*A backdrop in code.* The BACKDROP part draws the game's menu backdrop (`SCREEN_BACKDROP_GAME`, its `backdrop_draw`),
nothing (`SCREEN_BACKDROP_NONE`), or a picture made in code that the part carries itself, a `UiBackdrop` ("What lies
behind a screen" below), drawn at the screen's clock:
<!-- from: labs/game/lab_screen_layout.c -->
```c
static void code_backdrop(ScreenLayout *l, UiBackdrop picture)
{
    ScreenPart *p = screen_layout_part(l, SCREEN_PART_BACKDROP, -1);
    if (p == NULL) return;
    p->backdrop = SCREEN_BACKDROP_CODE;
    p->code = picture;
}
```
The picture is in the part, not the layout, so a table may hold two (a sky first, a `ui_backdrop_dim` veil later in
the order). The pause screen has no BACKDROP part: the frozen game is under it.

*A screen's OWN parts.* What only one screen has is a part of that screen's own kind, named in
`states/screen_tables.h` and found like any other, with a cast: `screen_layout_part(layout,
(ScreenPartKind)HISCORES_PART_TABLE, -1)`.

| Screen | Its default table, in drawing order (the names in code are its own kinds) | Its lines of words |
|---|---|---|
| launch | BACKDROP, HEADING, RULE, MENU, `LAUNCH_PART_CRAFT` (the craft's picture, name and lines), TEXT, TEXT, TEXT, HINT | `LAUNCH_TEXT_DEV`, `_HISCORE`, `_ABOUT` |
| pause | VEIL, PANEL, HEADING, MENU | none |
| settings | BACKDROP, HEADING, MENU, HINT | none |
| accessibility | BACKDROP, HEADING, MENU, TEXT, HINT | `ACCESS_TEXT_INFO` |
| controls | BACKDROP, HEADING, `CONTROLS_PART_HEADS` (the column headings), MENU, `CONTROLS_PART_TABLE` (the key columns), HINT, TEXT, TEXT | `CONTROLS_TEXT_LISTEN`, `_NOTE` |
| how to play | BACKDROP, VEIL, HEADING, `HOWTO_PART_HEAD`, `HOWTO_PART_ROWS` (the how-to rows), `HOWTO_PART_DOTS`, HINT | none |
| high scores | BACKDROP, HEADING, RULE, TEXT, TEXT, `HISCORES_PART_TABLE` (the score table), HINT | `HISCORES_TEXT_TABLE`, `_DATE` |
| achievements | BACKDROP, HEADING, TEXT, `ACHIEVEMENTS_PART_LIST` (the achievements list), `ACHIEVEMENTS_PART_STATS`, HINT | `ACHIEVEMENTS_TEXT_SUB` |
| name entry | BACKDROP, HEADING, TEXT, TEXT, TEXT, `NAME_ENTRY_PART_LETTERS` (the letters), HINT | `NAME_ENTRY_TEXT_RANK`, `_SCORE`, `_PROMPT` |

An own part is drawn by its screen INSIDE THE PART'S BOX. Move it (anchor, offset) and it is drawn there; change its
`width` and `height` and its drawing is made smaller or larger to fit, by one scale both ways, so it keeps its shape
(`screen_fit_begin`); remove it and it is not drawn. The controls screen's two are the exception: the headings and
the key columns stand in the MENU's rows, so their y is the menu's wherever a game puts it, and a part's own box
gives only the columns' left edge and width (its height is not read). The SCREEN LAYOUT lab moves the high scores'
heading to the left over stars, makes the table smaller on the right, and puts a PANEL of its own under it in the
drawing order:
<!-- from: labs/game/lab_screen_layout.c -->
```c
static void own_hiscores(ScreenLayout *l)
{
    code_backdrop(l, ui_backdrop_stars(11u));
    put(l, SCREEN_PART_HEADING, -1, HUD_TOP_LEFT, COLUMN_X, 120.0f);
    put(l, SCREEN_PART_RULE, -1, HUD_TOP_LEFT, COLUMN_X, 226.0f);
    ScreenPart *name = put(l, SCREEN_PART_TEXT, HISCORES_TEXT_TABLE, HUD_TOP_LEFT, COLUMN_X, 270.0f);
    if (name != NULL) name->width = 640.0f;   /* the room it has beside the table: drawn smaller to fit */
    ScreenPart *table = put(l, HISCORES_PART_TABLE, -1, HUD_MIDDLE_RIGHT, -480.0f, 20.0f);
    if (table == NULL) return;
    table->width *= 0.7f;    /* its drawing is scaled to fit and keeps its shape */
    table->height *= 0.7f;
    ScreenPart panel = screen_part(SCREEN_PART_PANEL, 0, HUD_MIDDLE_RIGHT, vec2(-480.0f, 20.0f), 0.0f);
    panel.width = table->width + 80.0f;
    panel.height = table->height + 80.0f;
    panel.pad = 0.85f;
    const int at = screen_layout_add(l, &panel);   /* added last; then moved in the order to just under the table */
    if (at >= 0) screen_layout_move(l, at, screen_layout_find(l, (ScreenPartKind)HISCORES_PART_TABLE, -1));
}
```
A VEIL is a flat rectangle in its words' colour, over the whole screen or, with a size, over its box; a PANEL is dark
glass with a neon frame, `pad` its opacity. What the hooks do not change: what a screen's rows and words ARE (the
title's rows are `GAME_FRONT_MENU`'s above, the colours `GAME_UI_THEME`'s, the nouns the game's lists'), and how a
screen answers its keys. Two labs show it without a game: TITLE LAYOUT (`PERDIA_LAB=title_layout`: the title's four
layouts, three ways of drawing the words, a GAME part, a code backdrop) and SCREEN LAYOUT (`PERDIA_LAB=screen_layout`:
pause, settings, high scores, name entry and launch, each as the default table and as a changed one). In a Debug
build `PERDIA_SCENE=pause`, `access` and `name` open those screens of a game directly ([testing](08-testing.md)).

**The layers of a frame** (`render/layer.h`). A frame is drawn in three steps: the SCENE (the 2D batch and the 3D
passes, into the HDR picture), the post-effects (bloom, tone mapping, the CRT filter), then the INTERFACE, over the
finished picture at the window's own pixels. What is drawn in the interface is not bloomed or graded, and stays sharp
when the scene is drawn smaller than the window (RENDER 1080P under a 4K window). It is drawn with the same calls as
anything else: `renderer_set_layer(r, RENDER_LAYER_UI)` sends the drawing calls that FOLLOW to the interface's layer
and returns the layer that was in force, to put back. A game that never calls it draws as before: everything is in
the scene, and an arcade HUD blooms as it did. There is a second interface layer, `RENDER_LAYER_SHOW`, for a HUD made
for a recording ("Recording with and without the interface" below). Within a layer things are drawn in the order of
the calls; the layers are drawn scene, UI, SHOW whatever the order. A change of layer starts a new draw call, so draw
a layer's things together. Lines smooth themselves there (the interface has no MSAA): `renderer_line`, the vector
font and `neon_line` get a one-pixel rim, and `neon_line` is drawn at its true colour, since nothing blooms. The
slanted sides of a filled triangle or polygon are not smoothed in an interface layer. `renderer_round_rect` (a
rectangle with round corners) and `renderer_capsule` (a line with round ends) work in every layer. The LAYERS lab
draws one panel in the scene and one in the interface over a bright ring:
<!-- from: labs/game/lab_layers.c -->
```c
    const RenderLayer before = renderer_set_layer(r, s->in_scene ? RENDER_LAYER_SCENE : RENDER_LAYER_UI);
    if (s->in_scene) draw_panel(r, RIGHT_X, "IN THE SCENE TOO", "FIRE: BACK TO", "THE INTERFACE'S LAYER");
    else             draw_panel(r, RIGHT_X, "THE INTERFACE", "AFTER THE BLOOM", "FIRE: INTO THE SCENE");

    /* The SHOW layer: what a recording may take in place of the working interface. */
    renderer_set_layer(r, RENDER_LAYER_SHOW);
    font_draw_text(r, "THE SHOW LAYER: A CAPTION FOR A RECORDING", vec2((float)GAME_WIDTH * 0.5f, CAPTION_Y), TEXT_SIZE,
                   FONT_ALIGN_CENTER, CAPTION);
    renderer_set_layer(r, before);
```

**A HUD from the pieces** (`ui/ui.h`). A piece is a function call: it finds its place in the panel that is open,
draws itself, and returns what the person did to it this tick. No tree of widgets is kept and nothing is allocated;
what lasts from tick to tick is one fixed struct, a `Ui`, in the World (`ui_init(&w->ui, &style)` at the start, with
`ui_style_clean()` or `ui_style_neon()`). A panel hangs from one of the nine anchors of `ui/hud.h`
(`ui_panel_begin(ui, anchor, margin_x, margin_y, width, title)` ... `ui_panel_end(ui)`), in the 1920 x 1080
picture's units, and is as tall as what was put in it; the pieces stack downward as rows, and `ui_row(ui, n)` puts
the next `n` side by side. Reading pieces: `ui_heading`, `ui_label`, `ui_note` (small words in a colour of the style
named by its role: `UI_ROLE_DIM` for a note, `UI_ROLE_WARN` for a warning), `ui_value` (a label and a right-aligned
value), `ui_bar` (a share, with a warning colour below a mark), `ui_prompt` (a key in a box and what it does) and
`ui_prompt_action` (the same, the key named from the bindings: "Key names that follow the bindings" below),
`ui_paragraph` (wrapped text), `ui_gap`, and `ui_text_at` (one line at an anchor, no panel, in a colour by role).
Acting pieces, each returning true on the tick the person did the thing: `ui_button`, `ui_toggle` (a `bool`),
`ui_slider` (a `float` on a track), `ui_stepper` (an `int` with an arrow either side), `ui_choice` (one of a few,
side by side on one row: a click on a segment, or left and right with the focus on the row) and `ui_list` (one row
chosen, a row an item). Write the whole interface ONCE, as functions that take the `Ui` and the game's state. A
panel of reading pieces takes the state as `const`:
<!-- from: labs/game/lab_ui.c -->
```c
static void read_panel(Ui *ui, const LabUi *s)
{
    char text[48];   /* snprintf never writes past 'sizeof text' bytes */
    ui_panel_begin(ui, HUD_MIDDLE_LEFT, MARGIN, 0.0f, READ_WIDTH, "PIECES TO READ");
    ui_label(ui, "A ROW OF WORDS, FITTED TO ITS PANEL");
    ...
    snprintf(text, sizeof text, "%d", s->set.pings);
    ui_value(ui, "PINGS", text);
    ...
    ui_bar(ui, "FUEL", s->fuel, FUEL_LOW);
    if (s->fuel < FUEL_LOW) ui_note(ui, "FUEL LOW", UI_ROLE_WARN);
    ui_gap(ui, 10.0f);
    ui_row(ui, 2);
    ui_prompt(ui, "UP DOWN", "FOCUS");   /* fixed keys: their names are typed */
    ui_prompt(ui, "LEFT RIGHT", "CHANGE");
    ...
    ui_panel_end(ui);
}
```
An acting piece is handed a POINTER to the value it shows. Gather what the acting pieces may change in one small
struct of the game's (the lab's `LabUiSet`: its `pings`, `assist`, `thrust`, `crew`, `view` and `target`), and have
the function of pieces read the state as `const` and change only the copy of that struct it is handed:
<!-- from: labs/game/lab_ui.c -->
```c
static bool lab_ui_pieces(Ui *ui, const LabUi *s, LabUiSet *set)
{
    read_panel(ui, s);

    bool changed = false;
    ui_panel_begin(ui, HUD_MIDDLE_RIGHT, MARGIN, 0.0f, ACT_WIDTH, "PIECES TO ACT ON");
    if (ui_button(ui, "PING")) {
        set->pings++;
        changed = true;
    }
    changed |= ui_toggle(ui, "ASSIST", &set->assist);
    changed |= ui_slider(ui, "THRUST", &set->thrust, 0.0f, 1.0f, 0.05f);
    changed |= ui_stepper(ui, "CREW", &set->crew, 1, 9);
    int view = (int)set->view;   /* an enum's value in an int the piece can point at */
    if (ui_choice(ui, "VIEW", VIEWS, LAB_UI_VIEWS, &view)) {
        set->view = (LabUiView)view;
        changed = true;
    }
    ui_heading(ui, "TARGET");
    changed |= ui_list(ui, TARGETS, TARGET_COUNT, &set->target);
    ui_panel_end(ui);
    return changed;
}
```
(An enum is chosen through an `int` on the stack, since an `int *` may not point at an enum: `ui_choice` and
`ui_list` both take one.) Call the function in TWO PASSES, because input belongs to a tick and a picture to a
frame. **The tick's pass** is in the update, with this tick's input and no renderer: the pieces are laid out and act (they
return true and write through the pointers they are handed), and nothing is drawn. A game fills the `UiInput` from
its actions with `ui_input_from_actions`, the way the engine's menus read them: the arrows, the d-pad or the left
stick walk the focus and change the piece in focus, Enter or pad A confirms, Backspace or pad B is back, the mouse
points, clicks, drags a slider and turns it with the wheel. The pieces change a copy of the struct, and the update
keeps it:
<!-- from: labs/game/lab_ui.c -->
```c
    UiInput in;
    ui_input_from_actions(&in, t->in);
    LabUiSet set = s->set;   /* the tick's pass: the pieces change a copy, the update keeps it */
    ui_begin(&s->ui, NULL, &in, t->dt);
    const bool changed = lab_ui_pieces(&s->ui, s, &set);
    ui_end(&s->ui);
    if (set.pings != s->set.pings) lab_emit(t, EVT_LAB_PING, set.pings, (float)GAME_WIDTH - MARGIN - ACT_WIDTH * 0.5f);
    s->set = set;
```
Then **the frame's pass**, in the draw, with the renderer and no input: the same pieces draw, with the focus and the
pointer as the last tick left them, and every acting piece returns false. `world_draw` is handed the World as
`const`, so the pass runs on two locals that are thrown away: a copy of the `Ui` (a plain value) and a copy of the
struct for the pieces to point at:
<!-- from: labs/game/lab_ui.c -->
```c
    Ui ui = s->ui;           /* the frame's pass ('s' is const): both copies are thrown away */
    LabUiSet set = s->set;
    const Uint32 before = renderer_mark(r);
    ui_begin(&ui, r, NULL, 0.0f);
    (void)lab_ui_pieces(&ui, s, &set);
    ...
    ui_end(&ui);
```
**The contract for values the draw must not write** (`ui/ui.h`, "STATE THE DRAW MUST NOT WRITE"). An acting piece
READS its value through the pointer in both passes. It WRITES it only in a tick's pass, and only on the tick the
person changed it, which is the tick it returns true. A frame's pass never writes through any piece's pointer. So a
draw needs no kept copy of anything and no cast from `const`: a local for each piece to point at is enough, and a
value that lives elsewhere in a World gets a local of its own, applied by the update when the piece returns true.
(`ui_stepper` follows it too: a number outside its range that nobody stepped is shown as it is, not clamped.) So each
tick's input is acted on exactly once, whatever the frame rate, and every result is applied in the update, in tick
order: a replay plays the interface the same.

`ui_begin` sets the renderer's layer from the style (the scene for `ui_style_neon`, the interface's layer for
`ui_style_clean`) and `ui_end` puts back the one it found. The keys keep the last word, as in the engine's menus:
after a key is used the pointer points at nothing until it has moved 24 units, so a nudged mouse does not take the
focus. `ui_wants_pointer(ui)` is true when, in the last tick's pass, the pointer was over a panel or held a piece:
the game then does not also treat the click as one on its world. Two acting pieces with the same label in one pass
need `ui_set_salt(ui, row)` before them. A panel's height is remembered from the pass before under its title (an
untitled panel: its anchor and margins), so a panel that comes and goes does not move a later panel's pointer boxes;
two panels with the same title need a salt as well. With the player's larger-HUD setting the words, rows and panels
are drawn `style.large_scale` times bigger; a tick's pass, which sees no renderer, is told with `ui_set_access`.

**Shown but not live: a readout** (`ui_set_enabled`). A HUD that stays on the screen while the game takes no
interface input (a craft in flight, the pointer captured for mouse-look) is switched to a readout with
`ui_set_enabled(ui, false)`: from the next pass on nothing is hot or in focus, no focus mark is drawn, and the acting
pieces are drawn as their values (a switch as a quiet mark, a slider and a stepper as their number, a choice as its
chosen words, a list as its chosen row) in the same rows, so nothing jumps. They return false, and `ui_wants_pointer`
and `ui_wants_keys` are false. `ui_set_enabled(ui, true)` brings back the focus the `Ui` had, with the pointer
parked. The same function of pieces serves both; `ui_enabled(ui)` says which it is:
<!-- from: labs/game/lab_ui.c -->
```c
    /* Live, or a readout: shown, with nothing hot, in focus or to press. */
    if (input_pressed(t->in, ACTION_MOVE_LEFT)) ui_set_enabled(&s->ui, !ui_enabled(&s->ui));
```
The UI lab (`PERDIA_LAB=ui`) is the snippets above: every piece, ALT swaps the two styles, MOVE LEFT makes it a
readout and live again, the prompts name the keys as they are bound, and the line at the bottom counts the pieces
and their vertices.

**A style of your own, in code or as a text file** (`ui/ui.h`: `UiStyle`). How the interface looks is apart from
where things are: a `UiStyle` holds the face of the words (`UI_FACE_VECTOR_DISPLAY`, `_VECTOR_READING`,
`_VECTOR_ROUND`, `_REAL`, `_REAL_BOLD`), three text sizes, the colours by role (`text`, `dim`, `heading`, `value`,
`accent`, `warn`, `panel`, `panel_edge`, `focus`, `bar_fill`, `bar_back`), a panel's opacity, padding, corner radius
and edge, and `in_scene` (true: drawn in the scene, bloomed; false: in the interface's layer). Words a game places
itself take their colour BY ROLE, not as a colour: `ui_note(ui, text, UI_ROLE_WARN)` and `ui_text_at(ui, anchor,
margin_x, margin_y, text, UI_ROLE_DIM)` name one of `UI_ROLE_TEXT`, `_DIM`, `_HEADING`, `_VALUE`, `_ACCENT` and
`_WARN`, and the style says what that colour is, so the words follow a change of style. In code, copy
`ui_style_clean()` or `ui_style_neon()`, change fields and hand it to `ui_init` or `ui_set_style`. As text, a style
is lines of `name = value`, one for each field, named as the field is; `base = clean` (or `neon`) as the first line
starts from that look, and fields not named keep their value. One of the labs' looks is such a file:
<!-- from: labs/data/dusk.style -->
```
base          = clean

face          = real_bold
text          = #f3e9dc
dim           = #a8947f
heading       = #ffd9a0
value         = #ffc46b
accent        = #ff9a3c
...
panel_edge    = #c79a6b59         # the last two digits are the alpha
...
panel_opacity = 0.86
panel_radius  = 4
text_heading  = 23
```
`ui_style_parse(&style, text, error, sizeof error)` changes the style as the text says; a refused line (an unknown
name, a value out of range, a name given twice) leaves the style exactly as it was and names its line in `error`
(`"line 7: unknown name 'colour'"`). A game bakes the file into its program, so it ships no loose file: a pair in
`PERDIA_GAME_BAKE_TEXT` in `game.cmake` (`data/dusk.style lab_style_dusk`), `#include "baked/lab_style_dusk.h"`, and
<!-- from: labs/game/lab_ui_screen.c -->
```c
    UiStyle style = ui_style_neon();
    if (!ui_style_parse(&style, STYLE_TEXTS[index], NULL, 0)) s->style_errors++;   /* refused: the neon look stays */
    ui_set_style(&s->ui, &style);
```
A style file is not copied beside a game by the build: baking is the way a game carries one. The engine ships three
looks written the same way in `assets/styles/`, to copy from: `neon.style` and `clean.style` (what `ui_style_neon()`
and `ui_style_clean()` return, byte for byte) and `round.style`, which has no function of its own. The round look is
the vector font's ROUND face (`face = vector_round`: true curves, proportional, made for longer text) on dark round
panels in the interface's layer: lines only, like the arcade look, but crisp and calm enough to read a page of.
<!-- from: assets/styles/round.style -->
```
base          = clean            # every field not named below is the clean look's

face          = vector_round     # vector_display | vector_reading | vector_round | real | real_bold

text_body     = 18               # the capitals' height of ordinary words
...
panel_opacity = 0.8              # 0..1: how much of the world a panel hides
panel_radius  = 8                # round corners, no line round the panel
```
`ui_style_write` gives any style back as text that parses to the same bytes. (`ui_style_load` reads a file at a path while the program runs: for
a host or a tool.)

**Labels pinned to the world, and picking from the HUD** (`ui/ui.h`: `ui_pin`, `ui_pin_button`; `render/uiview.h`). A
pin is a small mark where a point of the world is on the screen, with a name and an optional second line (a distance,
a state) on a small panel beside it. When the point is behind the camera or outside the picture, an arrow at the
picture's edge points the way to it (`ui_set_pin_arrows(ui, false)`: such a pin is left out instead).
`ui_pin_button` is the same as an acting piece: it can be pointed at and clicked, or reached by the focus and
confirmed, and returns true on the tick it is chosen, which is how a thing of the world is picked from the HUD. The
pin asks where its point is through a `UiView`, one small struct the game fills once a frame from whichever renderer
drew the world, so the interface never asks which is in use:

| The world is drawn by | Fill the view with | Header |
|---|---|---|
| the 2D batch through a `Camera` | `ui_view_from_camera(&camera, alpha)` | `render/uiview2d.h` |
| the eye-view's line | `ui_view_from_eyeview(&eye, &strip)` | `render/uiview2d.h` |
| a `View3` or `View3R` (projected 3D) | `ui_view_from_view3(&v)`, `ui_view_from_view3r(&v)` | `render3d/uiview3d.h` |
| the lit pass | `ui_view_from_depth3(&scene)` | `render3d/uiview_lit.h` |
| numbers of the game's own | `ui_view_perspective`, `ui_view_ortho`, `ui_view_flat`, `ui_view_strip` | `render/uiview.h` |

A world drawn relative to an origin in doubles uses the `_at` forms (`ui_view_from_view3r_at(&v, origin)`,
`ui_view_from_depth3_at(&scene, origin)`): points are given as `DVec3`, so a label stays on its thing a billion
metres out. A world kept in floats widens a point with `dvec3_from_vec3`. Without a pin, `ui_view_project(&view,
point, &screen, &ahead)` says where a point is on the screen, `ui_view_ray(&view, screen)` what ray of the world lies
under a place on it, and `ui_view_pick_nearest` (or `_nearest3` for floats) which of a list of points is under the
pointer. The UI SCREEN lab pins five bodies; shut, its pins can be chosen:
<!-- from: labs/game/lab_ui_screen.c -->
```c
    for (int i = 0; i < s->bodies; i++) {
        const DVec3 at = body_at(i, s->orbit);
        char far[24];   /* snprintf never writes past 'sizeof far' bytes */
        snprintf(far, sizeof far, "%.1f M", dvec3_distance(at, view->eye));
        if (open) {
            ui_pin(ui, view, at, NAMES[i], far);
        } else if (ui_pin_button(ui, view, at, NAMES[i], far)) {
            s->picked = i;
            s->picks++;
        }
    }
```
In the frame's pass, fill the view at the frame's `alpha` (the world between two ticks), so a pin sits on its thing;
the lab moves its copy of the state there first. Two pins with the same words need a salt. **Pins make room**: a
pin's label is moved clear of the labels of the pins called before it in the same pass and of the panels closed
before it (an arrow's label slides along its edge; a label in the picture moves up or down, with a thin line back to
its mark). The first pin called keeps its place, so call the one that matters most first, and open the panels the
pins must keep clear of before the pins. The marks and arrows themselves stay where the world puts them, and a
label that finds no free place within a few boxes stays where it was.

**An options and help screen over the world** (`ui/ui_screen.h`). What a game opens over its LIVE world when the
player asks for options or help: a centred panel with a title, tabs across the top (one a page), the chosen page, a
footer of key prompts, and behind it a backdrop or a veil that dims the world. It is built from the pieces and
nothing else, in the same two passes; it is an overlay, not one of the engine's screens round the game. The game
keeps a `UiScreen` (open or not, which page, the fade: no pointers, so it can live in a World that is replayed) and
hands a `UiScreenDesc` with every call. A PAGE is a function of the game's, `void page(Ui *ui, void *ctx)`, that
calls ordinary pieces on the game's own variables: the screen keeps no settings of its own.
<!-- from: labs/game/lab_ui_screen.c -->
```c
static void page_options(Ui *ui, void *ctx)
{
    LabUiScreen *s = ctx;   /* 'void *' turns into any object pointer without a cast in C */
    ui_toggle(ui, "ORBITS", &s->orbits);
    ui_toggle(ui, "EDGE ARROWS", &s->arrows);
    ui_slider(ui, "SPEED", &s->speed, 0.0f, 2.0f, 0.1f);
    ui_stepper(ui, "BODIES", &s->bodies, 1, LAB_UI_SCREEN_BODIES);
    ui_note(ui, "EACH CHANGES THE WORLD BEHIND THIS SCREEN AT ONCE", UI_ROLE_DIM);
}
...
static void page_help(Ui *ui, void *ctx)
{
    (void)ctx;   /* this page changes nothing */
    ui_help(ui, HELP_KEYS, HELP_KEY_COUNT, 2, HELP_TEXT);
}

static const UiScreenPage PAGES[] = { { "OPTIONS", page_options }, { "LOOK", page_look }, { "HELP", page_help } };
```
`ui_help` is a ready-made body for a help page: a table of `UiKeyHelp` (a key and what it does) laid out in columns,
then a wrapped paragraph. The screen is called in every pass, open or not, AFTER the game's own HUD so it is drawn
over it:
<!-- from: labs/game/lab_ui_screen.c -->
```c
    const UiBackdrop behind = lab_backdrop(s->backdrop);
    const UiScreenDesc desc = { .title = "SETTINGS", .pages = PAGES, .page_count = PAGE_COUNT, .prompts = FOOTER,
                                .prompt_count = FOOTER_COUNT, .backdrop = &behind, .min_height = PAGE_HEIGHT };
    ui_screen(&s->screen, ui, &desc, s);
```
`ui_screen_open(&screen, 0)` opens it on a page (below 0: the page it was last on) and `ui_screen_close` shuts it;
both fade. It opens with the focus on its tabs: left and right turn the pages there, down goes into the page, up
comes back; a pad's shoulders or Page Up and Page Down turn the page from anywhere; back shuts it (a page with a level
of its own to leave first calls `ui_take_back`); a click on a tab chooses it. Every piece is reached without a
pointer. **The pages are turned through the Input**: Page Up / Page Down and a pad's LB / RB are two fixed engine
actions, `ACTION_MENU_PAGE_PREV` and `ACTION_MENU_PAGE_NEXT` (`input/input.h`; fixed like the menu directions, not on
the controls screen), and `ui_input_from_actions` reads them into `UiInput.tab` like every other field. So a bot, a
test and a replay turn a page as a player does: they set `in->down[ACTION_MENU_PAGE_NEXT]`. A game may bind the same
keys or buttons to actions of its own; both are then pressed, and the game ignores its own while `ui_wants_keys`
says a screen is open. While it is open the pointer and the keys are its own: the game asks `ui_screen_is_open(&screen)` before it
reads its own controls (or, after the tick's pass, `ui_wants_pointer` and `ui_wants_keys`), and leaves out its HUD's
ACTING pieces, which would share the focus. So that Backspace or pad B reach the screen instead of pausing, the
game's `GAME_WANTS_BACK` hook ([controls](04-controls-and-settings.md)) answers `GAME_BACK_TO_WORLD` while it is
open:
<!-- from: labs/game/lab_ui_screen.c -->
```c
GameBack lab_ui_screen_answer(const LabUiScreen *s)
{
    return ui_screen_is_open(&s->screen) ? GAME_BACK_TO_WORLD : GAME_BACK_PAUSES;
}
```
Every word shown is the game's. A page taller than the picture does not scroll: keep a page to what fits, or split
it in two (at most `UI_SCREEN_MAX_PAGES`, 8). The UI SCREEN lab (`PERDIA_LAB=ui_screen`; ALT opens it) has three pages,
four looks from text (the engine's three and the labs' `dusk.style`) and five things behind it.

**Key names that follow the bindings** (`ui/ui_keys.h`). A key's name typed into the code is right for a key that is
fixed (Enter, Esc, the arrows) and wrong for an action the player may rebind: the prompt would go on saying "T"
after T was given away. The bindings are in the game's `Input`, which the update is handed and the draw never is, so
the names cross in a small plain struct of the game's, a `UiKeyNames` (the texts are inside it: no pointers). In the
update, every tick (a few short copies an action, so a rebinding shows at once):
<!-- from: labs/game/lab_ui.c -->
```c
    ui_key_names_read(&s->keys, t->in);   /* the update: the keys as they are bound now */
```
and in the pieces, in both passes, `ui_prompt_action` where `ui_prompt` with a typed name stood:
<!-- from: labs/game/lab_ui.c -->
```c
    ui_prompt(ui, "UP DOWN", "FOCUS");   /* fixed keys: their names are typed */
    ui_prompt(ui, "LEFT RIGHT", "CHANGE");
    ui_row(ui, 2);
    ui_prompt_action(ui, &s->keys, ACTION_FIRE, "CONFIRM");   /* a player's own keys: named from the bindings */
    ui_prompt_action(ui, &s->keys, ACTION_ALT, "STYLE");
```
The name is the action's first key (its mouse button when it has no key), in capitals as the controls screen shows
it, or "-" when nothing is bound. `ui_key_name(&names, action)` gives the name alone, for a text of several or for a
`UiKeyHelp` table filled each tick; `input_action_keys` and `input_action_buttons` (`input/input.h`) write an
action's keys or pad buttons into a buffer, several joined (a pad's `"A / LT"`), wherever an `Input` is at hand. A World
that is compared byte for byte with a replay made under other bindings keeps its `UiKeyNames` beside the World, not
in it.

**What lies behind a screen: a backdrop in code** (`ui/ui_backdrop.h`). A picture made by a few lines of arithmetic,
still or moving, with no art file; each kind is a pure function of a time, a seed and a few numbers, so the same
moment always looks the same and a backdrop costs no memory. `ui_backdrop_gradient(top, bottom)` fills the picture
from one colour to another; `ui_backdrop_stars(seed)` is a field of stars in three depths, drifting and twinkling;
`ui_backdrop_grid()` a floor of lines running to a glowing horizon; `ui_backdrop_nebula(seed)` large soft glows
wandering, with a few stars; and `ui_backdrop_dim(strength, fade)` no picture, a dark veil over the live world. Each
maker returns a `UiBackdrop` by value: change its colours, `amount`, `speed`, `angle` or `strength`, and either name
it in a screen's description (above) or draw it yourself with `ui_backdrop_draw(r, &backdrop, time)`. The pictures go
into the scene, so bright ones bloom; the veil goes into the interface's layer, under the panels (or into the scene,
with `in_scene`, for an interface drawn there). No kind pushes more than `UI_BACKDROP_MAX_VERTICES` (3072) vertices.
With REDUCE FLASHING the stars do not twinkle. A vector picture, a parallax of the game's own layers or its world on
a slow tour is the game's own drawing: it draws its scene, then a DIM over it. (The menus' drifting lights above,
`render/backdrop_lights.h`, are the arcade screens' backdrop and are separate.)

**Recording with and without the interface** (`core/snap.h`: `PERDIA_SNAP_HUD`). A snapshot or a recording of a game
takes the scene ALONE unless told otherwise: what is drawn in the interface's layers is left out of the saved
frames, while the window goes on showing it. `PERDIA_SNAP_HUD` chooses:

| `PERDIA_SNAP_HUD=` | The saved frames take |
|---|---|
| `none` (the default) | the world alone |
| `ui` | the world and the working interface, as the player sees it |
| `show` | the world and the SHOW layer |
| `all` | both |

`PERDIA_SNAP_SIZE=1280x720` saves the frames at that size, the game drawn with exactly that many pixels as in a window
of that size: the way to judge a screen's small words as a player with a small window sees them (the default is
1920 x 1080; a size that is not 16:9 has bars).

Only the interface's layers can be left out. A HUD drawn in the scene (`ui/hud.h`, the neon style, anything a game
draws without setting a layer) is part of the picture and is always in it, so an arcade game's footage is as it was.
A HUD made for showing (larger, fewer numbers, readable at a clip's size) is a second `Ui` of the game's with
`ui_set_show(&show_ui, true)`: its pieces go to `RENDER_LAYER_SHOW`; nothing makes one from the working HUD. The
window shows both layers. In a shots file for `tools/capture_media.py` the choice is a token of the shot, like any
other variable of the run (`clip flight 4 6 PERDIA_SCENE=bot PERDIA_SNAP_HUD=ui`); the tool has no header line for it, so
a file whose every shot wants the interface says so on every shot. A host that is no game says it once in its
`HostDesc.capture_layers` (`core/host.h`), as `perdia_view` does from its `--capture` switch.
