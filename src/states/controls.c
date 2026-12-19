/* =============================================================================
 * states/controls.c: the controls screen: rebind keys, pad and mouse buttons
 *
 * A DEVICE row (keyboard and mouse / gamepad), then one row per rebindable
 * action, in the order of the GAME's list (game/actions.def) and in its
 * words, then PAUSE. On the keyboard page each row has two key slots and a
 * mouse button slot; on the gamepad page two button slots. Up/down choose
 * the action, left/right the slot, Enter starts listening: the next key (or
 * mouse button, or pad button) pressed is bound there (and taken away from
 * any other action that had it). While listening, Esc cancels and Backspace
 * empties the slot. RESET DEFAULTS puts this page's device back. On the
 * gamepad page B cancels and BACK empties the slot.
 *
 * The menu keys themselves (Enter, Esc, Backspace) can't be bound at all,
 * and the menu's arrows, W, S and the d-pad only to actions the game flags
 * INPUT_ACTION_MOVES, so the menus always work, whatever the player does
 * here; neither can the pad's B, Start or Guide.
 *
 * Changes go straight into app->input (so they work at once) and are copied
 * into the settings and saved when leaving the screen.
 *
 * What it shows is a table of parts (ui/screen_layout.h; the default:
 * controls_layout_default, states/screen_tables.h). The MENU part keeps
 * the rows' places, the selection's chevrons and the pointer's boxes; two
 * parts of this screen's own kinds stand in those rows: the column
 * headings (CONTROLS_PART_HEADS) and the table of actions and slots
 * (CONTROLS_PART_TABLE). The hint, the "press the new key" line and the
 * note are words (a HINT and two TEXT parts).
 * ============================================================================= */

#include "states/state.h"
#include "states/screen_draw.h"     /* what the screens share: the table's opening, the callbacks */
#include "states/screen_tables.h"   /* controls_layout_default, the own kinds and lines */
#include "ui/theme.h"   /* the colours by role (engine 0.28) */

#include <stdio.h>    /* snprintf */
#include "core/app.h"
#include "core/config.h"
#include "core/words.h"     /* every word this screen prints (GAME_WORD_*) */
#include "render/font.h"
#include "render/neon.h"
#include "core/tuning.h"   /* tune.*: the tuned numbers */
#include "ui/screen_layout.h"   /* screen_text: words in the theme's face and layer */

/* The rows: the game's rebindable actions in its list's order, then PAUSE,
 * then two buttons. Worked out from the list once (rows_count == 0 until then). */
static Action rows[ACTION_COUNT];
static int rows_count;

static void build_rows(void)
{
    rows_count = 0;
    for (int a = 0; a < ACTION_GAME_COUNT; a++) {
        if (input_action_rebindable((Action)a) && !(input_action_flags((Action)a) & INPUT_ACTION_HIDDEN)) rows[rows_count++] = (Action)a;
    }
    rows[rows_count++] = ACTION_MENU;
}

/* Row 0 picks the device (keyboard and mouse, or gamepad); the action rows follow. */
enum { ITEM_DEVICE = 0, FIRST_ACTION = 1 };
static int item_reset(void) { return FIRST_ACTION + rows_count; }
static int item_back(void)  { return item_reset() + 1; }
static int item_count(void) { return item_back() + 1; }

/* The slots of a row: two keys and a mouse button on the keyboard page
 * (PAUSE takes no mouse button), two pad buttons on the gamepad page. */
enum { MOUSE_SLOT = INPUT_KEYS_PER_ACTION };
static int slot_count(const App *app, Action action)
{
    return (app->screens.controls.pad || action == ACTION_MENU) ? INPUT_KEYS_PER_ACTION : INPUT_KEYS_PER_ACTION + 1;
}

/* The rows' spacing: the tuned one, or less when the game lists so many
 * actions that they would not fit above the notes at the bottom. */
/* The space under the DEVICE row for the column headings, in rows. */
#define HEADINGS_GAP 0.7f

static float row_height(void)
{
    const float room = tune.controls_note_y - tune.controls_menu_y - tune.controls_note_size * 2.0f;
    return SDL_min(tune.controls_row_height, room / ((float)item_count() + HEADINGS_GAP));
}

/* The action on menu row 'item' (only for FIRST_ACTION .. item_reset()-1). */
static Action row_action(int item)
{
    return rows[item - FIRST_ACTION];
}

static bool is_action_row(int item)
{
    return item >= FIRST_ACTION && item < item_reset();
}

#define HINT_COLOR (ui_theme()->hint)
#define LISTEN     (ui_theme()->warning)
#define SELECTED   (ui_theme()->selected)   /* the selected row's words (as the menus' selected item) */
#define VALUE      (ui_theme()->slot)   /* the selected slot */
#define ITEM       (ui_theme()->value)

void controls_layout_default(ScreenLayout *l)
{
    build_rows();   /* the rows' number decides their spacing */
    screen_layout_clear(l);
    screen_table_add(l, SCREEN_PART_BACKDROP, 0, 0.0f, 0.0f);
    screen_table_add(l, SCREEN_PART_HEADING, 0, tune.controls_heading_y, tune.controls_heading_size)->words.lit = false;
    /* The table is wider than the menu's own rows: the words, then three
     * columns. Its two parts are centred like everything else; their place
     * down the screen is the menu's rows' (their own y and height only
     * give them a box to report).
     * A THEME THAT MARKS THE MENU'S EDGES (a frame round the rows, numbers
     * beside them: ui/theme.h) has the menu as wide as the table, so the
     * frame goes round the table and the numbers stand clear of its words
     * (drawn at the narrower menu's edge they lay over the actions' names).
     * The menu's own rows (DEVICE, BACK) start holo_indent inside the frame,
     * so the table's words do too: its box starts that much further in and
     * is that much narrower, and every row begins in one line. */
    const UiTheme *look = ui_theme();
    const bool edged = look->frame != UI_FRAME_NONE || look->row_numbers;
    const float row = row_height(), top = tune.controls_menu_y;
    const float table = SDL_min((float)GAME_WIDTH - 160.0f, tune.controls_menu_width * 1.45f);
    const float width = edged ? table : tune.controls_menu_width;   /* the menu's */
    const float indent = edged ? tune.holo_indent : 0.0f;           /* the table's words, inside the frame */
    ScreenPart *p = screen_table_add(l, (ScreenPartKind)CONTROLS_PART_HEADS, 0, top + row * 1.2f, 0.0f);
    p->width = table - indent;
    p->height = row * 0.5f;
    p->offset.x = indent * 0.5f;   /* a part's place is its middle: half the indent further right */
    /* Many rows: closer together than the standard, and smaller words, so they never touch. */
    p = screen_table_add(l, SCREEN_PART_MENU, 0, top, SDL_min(tune.menu_text_size, row * 0.6f));
    p->width = width;
    p->height = row;
    const float block = row * ((float)item_count() + HEADINGS_GAP);
    p = screen_table_add(l, (ScreenPartKind)CONTROLS_PART_TABLE, 0, top + block * 0.5f, 0.0f);
    p->width = table - indent;
    p->height = block;
    p->offset.x = indent * 0.5f;
    screen_table_add(l, SCREEN_PART_HINT, 0, tune.controls_hint_y, tune.controls_hint_size);
    screen_table_add(l, SCREEN_PART_TEXT, CONTROLS_TEXT_LISTEN, tune.controls_hint_y, tune.controls_hint_size)->words.role = SCREEN_ROLE_WARNING;
    screen_table_add(l, SCREEN_PART_TEXT, CONTROLS_TEXT_NOTE, tune.controls_note_y, tune.controls_note_size)->words.role = SCREEN_ROLE_HINT;
}

/* Tells 'm' where the table's MENU part puts it, with the room for the
 * column headings under the DEVICE row: that gap is this screen's (a share
 * of whatever row height the part gives), so it is set before the placing,
 * which measures the block of rows. */
static void place_menu(const ScreenLayout *l, Menu *m)
{
    const int at = screen_layout_find(l, SCREEN_PART_MENU, -1);
    if (at < 0) return;   /* (app_screen_layout gives this screen its menu back; a table made by hand may lack it) */
    const float row = l->parts[at].height;
    m->gap_after = ITEM_DEVICE;
    m->gap = (row > 0.0f ? row : tune.menu_row_height) * HEADINGS_GAP;
    screen_layout_place_menu(l, m);
}

static void controls_enter(App *app)
{
    build_rows();
    menu_init(&app->screens.controls.menu, item_count(), FIRST_ACTION);
    screen_open(SCREEN_CONTROLS, &app->screens.controls.layout, NULL);
    place_menu(&app->screens.controls.layout, &app->screens.controls.menu);
    app->screens.controls.slot      = 0;
    app->screens.controls.listening = false;
    app->screens.controls.pad       = false;
}

/* Copies the bindings into the settings. Done after every change (M14
 * review: a window closed while on this screen used to save the old
 * bindings), and app_save writes them when leaving the screen. */
static void store_bindings(App *app)
{
    for (int a = 0; a < ACTION_COUNT; a++) {
        for (int b = 0; b < INPUT_KEYS_PER_ACTION; b++) {
            app->save.settings.keys[a][b] = (int)app->input.keys[a][b];
            app->save.settings.pads[a][b] = app->input.pads[a][b];
        }
        app->save.settings.mice[a] = input_mouse_binding(&app->input, (Action)a);
    }
}

/* BACK, Esc, the right mouse button: save the bindings and go back to the
 * screen this one was opened from. (Before engine 0.10 this saved but never
 * left: the screen could not be closed.) */
static void leave(App *app)
{
    store_bindings(app);
    app_save(app);
    app_ui_sound(app, SFX_MENU_BACK);
    state_pop(app);
}

/* Listening on the gamepad page: the next fresh pad press decides (the
 * keyboard's Esc / Backspace work too). */
static void update_listening_pad(App *app)
{
    Action action = row_action(app->screens.controls.menu.selected);
    SDL_Scancode key = input_take_key(&app->input);
    int button = input_take_button(&app->input);
    if (key == SDL_SCANCODE_ESCAPE || button == SDL_GAMEPAD_BUTTON_EAST) {          /* cancel */
        app->screens.controls.listening = false;
        app_ui_sound(app, SFX_MENU_MOVE);
    } else if (key == SDL_SCANCODE_BACKSPACE || button == SDL_GAMEPAD_BUTTON_BACK) { /* empty */
        input_bind_button(&app->input, action, app->screens.controls.slot, INPUT_PAD_NONE);
        store_bindings(app);
        app->screens.controls.listening = false;
        app_ui_sound(app, SFX_MENU_SELECT);
    } else if (button == INPUT_PAD_NONE) {
        return;                                                                    /* nothing yet */
    } else if (input_bind_button(&app->input, action, app->screens.controls.slot, button)) {
        store_bindings(app);
        app->screens.controls.listening = false;
        app_ui_sound(app, SFX_MENU_SELECT);
    } else {
        app_ui_sound(app, SFX_DENIED);                                             /* Start, Guide */
    }
}

/* Listening for a key: the next fresh key press decides. */
static void update_listening(App *app)
{
    if (app->screens.controls.pad) {
        update_listening_pad(app);
        return;
    }
    Action action = row_action(app->screens.controls.menu.selected);
    SDL_Scancode key = input_take_key(&app->input);
    if (app->screens.controls.slot == MOUSE_SLOT) {          /* the mouse slot: a button, a scroll or a pinch decides */
        const int button = input_take_mouse(&app->input);
        if (key == SDL_SCANCODE_ESCAPE) {
            app->screens.controls.listening = false;
            app_ui_sound(app, SFX_MENU_MOVE);
        } else if (key == SDL_SCANCODE_BACKSPACE || button != INPUT_MOUSE_NONE) {
            if (input_bind_mouse(&app->input, action, key == SDL_SCANCODE_BACKSPACE ? INPUT_MOUSE_NONE : button)) {
                store_bindings(app);
                app_ui_sound(app, SFX_MENU_SELECT);
            } else {
                app_ui_sound(app, SFX_DENIED);               /* PAUSE takes no mouse button */
            }
            app->screens.controls.listening = false;
        }
        return;
    }
    if (key == SDL_SCANCODE_UNKNOWN) return;
    if (key == SDL_SCANCODE_ESCAPE) {                       /* cancel */
        app->screens.controls.listening = false;
        app_ui_sound(app, SFX_MENU_MOVE);
    } else if (key == SDL_SCANCODE_BACKSPACE) {             /* empty this slot */
        input_bind_key(&app->input, action, app->screens.controls.slot, SDL_SCANCODE_UNKNOWN);
        store_bindings(app);
        app->screens.controls.listening = false;
        app_ui_sound(app, SFX_MENU_SELECT);
    } else if (input_bind_key(&app->input, action, app->screens.controls.slot, key)) {
        store_bindings(app);
        app->screens.controls.listening = false;
        app_ui_sound(app, SFX_MENU_SELECT);
    } else {
        app_ui_sound(app, SFX_DENIED);                      /* Enter, F9...: can't be bound */
    }
}

static void controls_update(App *app, float dt)
{
    if (app->screens.controls.listening) {
        update_listening(app);
        return;   /* no menu navigation while listening: arrows could be the new key */
    }
    Menu *m = &app->screens.controls.menu;
    place_menu(&app->screens.controls.layout, m);   /* the same place the layout draws the rows: the mouse can point at them */
    const MenuEvent menu_event = menu_update(m, &app->input, dt);
    switch (menu_event) {
    case MENU_EVENT_MOVED:
        if (is_action_row(m->selected)) {   /* PAUSE has no mouse slot */
            const int n = slot_count(app, row_action(m->selected));
            if (app->screens.controls.slot >= n) app->screens.controls.slot = n - 1;
        }
        app_ui_sound(app, SFX_MENU_MOVE);
        break;
    case MENU_EVENT_LEFT:
    case MENU_EVENT_RIGHT:
        if (m->selected == ITEM_DEVICE) {
            app->screens.controls.pad = !app->screens.controls.pad;          /* keyboard and mouse <-> gamepad */
            app->screens.controls.slot = 0;
            app_ui_sound(app, SFX_MENU_MOVE);
        } else if (is_action_row(m->selected)) {
            const int n = slot_count(app, row_action(m->selected)), step = (menu_event == MENU_EVENT_LEFT) ? n - 1 : 1;
            app->screens.controls.slot = (app->screens.controls.slot + step) % n;
            app_ui_sound(app, SFX_MENU_MOVE);
        }
        break;
    case MENU_EVENT_CONFIRM:
        if (m->selected == ITEM_DEVICE) {
            app->screens.controls.pad = !app->screens.controls.pad;
            app->screens.controls.slot = 0;
            app_ui_sound(app, SFX_MENU_MOVE);
        } else if (is_action_row(m->selected)) {
            app->screens.controls.listening = true;
            input_take_key(&app->input);      /* forget the Enter / A / click that started this */
            input_take_button(&app->input);
            input_take_mouse(&app->input);
            app_ui_sound(app, SFX_MENU_SELECT);
        } else if (m->selected == item_reset()) {
            if (app->screens.controls.pad) input_reset_buttons(&app->input);   /* only this page's device */
            else                   input_reset_keys(&app->input);
            store_bindings(app);
            app_ui_sound(app, SFX_MENU_SELECT);
        } else {
            leave(app);
        }
        break;
    case MENU_EVENT_BACK:
        leave(app);
        break;
    case MENU_EVENT_NONE:
        break;
    }
}

/* "Space" or "-" for an empty slot. SDL knows each key's name (slot_text
 * writes it in capitals). */
static const char *key_name(SDL_Scancode key)
{
    if (key == SDL_SCANCODE_UNKNOWN) return "-";
    const char *name = SDL_GetScancodeName(key);
    return (name != NULL && name[0] != '\0') ? name : "?";
}

/* One slot's text: the binding, in < > when it is the selected slot of
 * the selected row, or what to press while listening for it. */
static void slot_text(const App *app, int row, int b, char *out, size_t size)
{
    const Action act = rows[row];
    const bool pad = app->screens.controls.pad;
    const char *name = b == MOUSE_SLOT ? input_mouse_name(input_mouse_binding(&app->input, act))
                     : pad ? input_button_name(app->input.pads[act][b]) : key_name(app->input.keys[act][b]);
    const bool here = FIRST_ACTION + row == app->screens.controls.menu.selected && b == app->screens.controls.slot;
    if (here && app->screens.controls.listening) snprintf(out, size, "%s", b == MOUSE_SLOT && !pad ? "< " GAME_WORD_CONTROLS_CLICK " >" : "< " GAME_WORD_CONTROLS_PRESS " >");
    else if (here)                               snprintf(out, size, "< %s >", name);
    else                                         snprintf(out, size, "%s", name);
    /* SDL's key names are mixed case ("Left Shift"); the screen shows them
     * in capitals, as every word of the engine's screens. */
    for (char *p = out; *p != '\0'; p++) *p = (char)SDL_toupper((unsigned char)*p);
}

/* What this screen's own parts need beside the App: the menu as it is
 * drawn (placed by the table). On controls_draw's stack; the parts' callback
 * finds it through ScreenDraw.more. */
typedef struct ControlsDraw {
    const Menu *menu;
} ControlsDraw;

/* The sizes both own parts share: the rows' words and the small headings. */
static float words_size(const Menu *m)
{
    return m->text_size > 0.0f ? m->text_size : tune.menu_text_size;
}

static float heads_size(const Menu *m)
{
    return SDL_max(words_size(m) * 0.55f, 13.0f);
}

/* The x of slot column 'c' in a table 'box' wide. */
static float column_x(ScreenBox box, int c)
{
    static const float SHARE[3] = { 0.42f, 0.63f, 0.84f };   /* the columns, as shares of the table's width */
    return box.x + box.w * SHARE[c];
}

/* CONTROLS_PART_HEADS: one small heading over each slot column, just above the first action's row. */
static void draw_heads(Renderer *r, const App *app, const Menu *m, ScreenBox box)
{
    const bool pad = app->screens.controls.pad;
    const float row = m->row_height, head = heads_size(m);
    const char *heads[3] = { pad ? GAME_WORD_CONTROLS_BUTTON " 1" : GAME_WORD_CONTROLS_KEY " 1", pad ? GAME_WORD_CONTROLS_BUTTON " 2" : GAME_WORD_CONTROLS_KEY " 2",
                             GAME_WORD_CONTROLS_MOUSE };
    const int columns = pad ? 2 : 3;
    for (int c = 0; c < columns; c++) {
        screen_text(r, heads[c], vec2(column_x(box, c), menu_row_y(m, m->area_top, FIRST_ACTION) - head - row * 0.25f), head, FONT_ALIGN_CENTER, HINT_COLOR);
    }
}

/* CONTROLS_PART_TABLE: the game's words for each action on the left, then
 * one column per slot. On an action row the chevrons go round the whole
 * table, not the menu's narrower width (the menu draws none there). */
static void draw_table(Renderer *r, const App *app, const Menu *m, ScreenBox box)
{
    const float left = box.x, table = box.w, top = m->area_top;
    const float size = words_size(m), head = heads_size(m);
    const int selected = app->screens.controls.menu.selected;
    const UiTheme *look = ui_theme();
    if (is_action_row(selected) && (look->selector == UI_SELECT_HOLO || look->selector == UI_SELECT_BAR)) {
        /* The holographic look: a faint bar across the table, and the small triangle before it. */
        const float ym = menu_row_y(m, top, selected) + size * 0.5f, h = tune.holo_marker_size;
        renderer_rect(r, vec2(left + table * 0.5f, ym), table + 24.0f, size * 1.6f, color_with_alpha(look->line, look->line.a * tune.holo_bar_alpha));
        if (look->selector == UI_SELECT_HOLO) renderer_triangle(r, vec2(left - 24.0f - h * 1.2f, ym - h), vec2(left - 24.0f - h * 1.2f, ym + h), vec2(left - 24.0f, ym), SELECTED);
    } else if (is_action_row(selected) && look->selector == UI_SELECT_CHEVRONS) {
        const float ym = menu_row_y(m, top, selected) + size * 0.5f, k = head;
        const float lx = left - 24.0f, rx = left + table + 24.0f;
        neon_line(r, vec2(lx - k, ym - k), vec2(lx, ym), tune.menu_chevron_width, SELECTED);
        neon_line(r, vec2(lx - k, ym + k), vec2(lx, ym), tune.menu_chevron_width, SELECTED);
        neon_line(r, vec2(rx + k, ym - k), vec2(rx, ym), tune.menu_chevron_width, SELECTED);
        neon_line(r, vec2(rx + k, ym + k), vec2(rx, ym), tune.menu_chevron_width, SELECTED);
    }
    for (int i = 0; i < rows_count; i++) {
        const bool sel = FIRST_ACTION + i == selected;
        const float y = menu_row_y(m, top, FIRST_ACTION + i);
        screen_text(r, input_action_label(rows[i]), vec2(left, y), size, FONT_ALIGN_LEFT, sel ? SELECTED : ITEM);
        for (int b = 0; b < slot_count(app, rows[i]); b++) {
            char text[48];
            slot_text(app, i, b, text, sizeof text);
            const bool here = sel && b == app->screens.controls.slot;
            screen_text(r, text, vec2(column_x(box, b), y), size, FONT_ALIGN_CENTER, here ? (app->screens.controls.listening ? LISTEN : VALUE) : ITEM);
        }
    }
}

/* The table's callback for this screen's own kinds. */
static void controls_own(Renderer *r, const ScreenPart *part, ScreenBox box, void *user)
{
    const ScreenDraw *d = user;
    const ControlsDraw *c = d->more;
    if ((int)part->kind == CONTROLS_PART_HEADS) draw_heads(r, d->app, c->menu, box);
    else if ((int)part->kind == CONTROLS_PART_TABLE) draw_table(r, d->app, c->menu, box);
}

static void controls_draw(App *app, float alpha)
{
    const ControlsScreen *s = &app->screens.controls;
    const Menu *m = &s->menu;
    const bool pad = s->pad;
    /* The menu (menu_draw) draws the rows without values: it keeps the
     * selection's chevrons and the rows' places, where the mouse points. */
    static MenuItemView items[ACTION_COUNT + 4];   /* static: big enough for every action, kept off the stack */
    items[ITEM_DEVICE] = (MenuItemView){ .label = GAME_WORD_CONTROLS_DEVICE, .value = pad ? "< " GAME_WORD_CONTROLS_GAMEPAD " >" : "< " GAME_WORD_CONTROLS_KEYBOARD " >" };
    for (int i = 0; i < rows_count; i++) items[FIRST_ACTION + i] = (MenuItemView){ .label = "" };
    items[item_reset()] = (MenuItemView){ .label = GAME_WORD_CONTROLS_RESET };
    items[item_back()]  = (MenuItemView){ .label = GAME_WORD_BACK };
    /* A copy to draw: placed by the table, and with no row selected on an
     * action row (the table draws that row's chevrons, round its whole width). */
    Menu shown = *m;
    place_menu(&s->layout, &shown);
    if (is_action_row(m->selected)) shown.selected = -1;

    const char *listen = NULL;
    if (s->listening && pad) listen = GAME_WORD_CONTROLS_LISTEN_PAD;
    else if (s->listening && s->slot == MOUSE_SLOT) listen = GAME_WORD_CONTROLS_LISTEN_MOUSE;
    else if (s->listening) listen = GAME_WORD_CONTROLS_LISTEN_KEY;

    ControlsDraw own = { .menu = &shown };
    ScreenDraw draw = { .app = app, .alpha = alpha, .screen = SCREEN_CONTROLS, .more = &own };
    const ScreenContent content = {
        .heading = GAME_WORD_HEAD_CONTROLS,
        .hint    = s->listening ? NULL : GAME_WORD_HINT_CONTROLS,
        .words   = { [CONTROLS_TEXT_LISTEN] = listen,
                     [CONTROLS_TEXT_NOTE]   = pad ? GAME_WORD_CONTROLS_NOTE_PAD : GAME_WORD_CONTROLS_NOTE_KEYS },
        .menu    = &shown,
        .items   = items,
        .light   = 1.0f,
        .time    = app->ui_time,
        .draw_backdrop = screen_draw_lights,
        .draw_game     = screen_draw_game_part,
        .draw_row      = screen_row_hook(),
        .draw_own      = controls_own,
        .user    = &draw,   /* the address of a local: valid until this function returns, which is after the draw */
    };
    screen_layout_draw(&app->renderer, &s->layout, &content);
}

const StateDef STATE_DEF_CONTROLS = {
    .name    = "controls",
    .overlay = false,
    .enter   = controls_enter,
    .update  = controls_update,
    .draw    = controls_draw,
};
