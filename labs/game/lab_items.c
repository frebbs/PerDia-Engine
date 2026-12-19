/* =============================================================================
 * game/lab_items.c: the ITEMS lab: a pack, a hotbar, a chest, a crafting
 * table and a furnace (systems/items.h, systems/recipes.h, ui/hotbar.h,
 * ui/item_screen.h, ui/item_draw.h)
 *
 * What it shows: the item screen over five containers: a pack of 36 (its
 * first nine the HOTBAR's row), a chest of 27, a crafting table's 3 x 3
 * grid and the result it would make, and a furnace's input, fuel and
 * output. The recipes are labs/data/lab_items.recipes, baked into the
 * program and read when the lab starts: fourteen of every kind (shaped,
 * mirrored, shapeless, with groups, one that leaves its bucket behind,
 * timed). The furnace burns on while the screen is closed. Under it all a
 * READOUT holds the count to account: every kind's items in the containers,
 * the hand and on the ground are what there were at the start plus what
 * recipes made less what they used: "KEPT" while that holds, every tick.
 *
 * Controls: ITEMS (E or I, pad Back) opens and closes the screen. On it,
 * the pointer: a click picks a stack up or puts it down, the right button
 * takes half or puts one down, a drag spreads the stack (the right button:
 * one on each slot), Shift and a click sends it to the chest or the pack
 * (on the result: makes as many as the inputs allow); a click outside drops
 * it. The keys or a pad: the arrows or the d-pad move the cursor, Enter or
 * pad A is the click, HALF A STACK (X) the right button, SEND A STACK (F)
 * the Shift-click, DROP AN ITEM (Q). Closed: 1 to 9 and the wheel choose
 * the hotbar's slot, FIRE uses what is in hand (a tool wears; a block is
 * placed and leaves the pack).
 *
 * The bot plays a script through Input alone: planks from logs, sticks,
 * torches, ore and coal into the furnace, a dye from two, mud that leaves
 * its bucket, the pickaxe from the furnace's ingots; the keys and a drop;
 * then the hotbar and the pickaxe's wear. After the script it clicks about
 * at random, the readout keeping count.
 *
 * The state is fixed-size plain data with no pointer: the recipes too
 * (about 80 KB of the lab's arena). The item kinds are this file's static
 * table, made by an X-macro list as a game's .def list would be.
 * ============================================================================= */

#include <stdbool.h>
#include <SDL3/SDL_stdinc.h>
#include "input/input.h"
#include "render/renderer.h"
#include "game/lab_tick.h"
#include "game/lab.h"
#include "game/labs_run.h"

#include <stdio.h>   /* snprintf */
#include <SDL3/SDL.h>
#include "baked/lab_items_recipes.h"   /* lab_items_recipes: labs/data/lab_items.recipes, written by the build */
#include "render/font.h"
#include "systems/items.h"
#include "systems/recipes.h"
#include "ui/hotbar.h"
#include "ui/item_draw.h"
#include "ui/item_screen.h"

/* ---- The kinds: an X-macro list, as a game's game/items.def would be -------------------- */

/* id, name (the recipe file's word), words, largest stack, wear, block it places, flags, shape, colour, accent */
#define LAB_ITEMS(X)                                                                                                        \
    X(OAK_LOG,      "oak_log",      "OAK LOG",      64, 0,   1, FUEL, BLOCK,   0.45f, 0.30f, 0.16f, 0.70f, 0.55f, 0.30f) \
    X(BIRCH_LOG,    "birch_log",    "BIRCH LOG",    64, 0,   2, FUEL, BLOCK,   0.85f, 0.85f, 0.78f, 0.35f, 0.33f, 0.30f) \
    X(OAK_PLANK,    "oak_plank",    "OAK PLANKS",   64, 0,   3, FUEL, BLOCK,   0.76f, 0.58f, 0.32f, 0.88f, 0.70f, 0.42f) \
    X(BIRCH_PLANK,  "birch_plank",  "BIRCH PLANKS", 64, 0,   4, FUEL, BLOCK,   0.90f, 0.84f, 0.62f, 0.97f, 0.93f, 0.75f) \
    X(STICK,        "stick",        "STICK",        64, 0,   0, FUEL, ROD,     0.62f, 0.44f, 0.24f, 0.75f, 0.56f, 0.32f) \
    X(COAL,         "coal",         "COAL",         64, 0,   0, FUEL, DISC,    0.16f, 0.16f, 0.18f, 0.40f, 0.40f, 0.44f) \
    X(IRON_ORE,     "iron_ore",     "IRON ORE",     64, 0,   5, 0,    DISC,    0.55f, 0.52f, 0.50f, 0.85f, 0.60f, 0.45f) \
    X(IRON_INGOT,   "iron_ingot",   "IRON INGOT",   64, 0,   0, 0,    ROD,     0.80f, 0.82f, 0.86f, 0.95f, 0.96f, 1.00f) \
    X(SAND,         "sand",         "SAND",         64, 0,   6, 0,    BLOCK,   0.92f, 0.85f, 0.58f, 0.98f, 0.93f, 0.72f) \
    X(GLASS,        "glass",        "GLASS",        64, 0,   7, 0,    BLOCK,   0.60f, 0.85f, 0.92f, 0.85f, 0.97f, 1.00f) \
    X(DIRT,         "dirt",         "DIRT",         64, 0,   8, 0,    BLOCK,   0.45f, 0.32f, 0.22f, 0.36f, 0.55f, 0.25f) \
    X(MUD,          "mud",          "MUD",          64, 0,   9, 0,    BLOCK,   0.32f, 0.25f, 0.22f, 0.40f, 0.32f, 0.28f) \
    X(BUCKET,       "bucket",       "BUCKET",       16, 0,   0, 0,    POT,     0.70f, 0.72f, 0.76f, 0.90f, 0.92f, 0.95f) \
    X(WATER_BUCKET, "water_bucket", "WATER BUCKET",  1, 0,   0, 0,    POT,     0.30f, 0.55f, 0.95f, 0.90f, 0.92f, 0.95f) \
    X(TORCH,        "torch",        "TORCH",        64, 0,  10, 0,    ROD,     0.62f, 0.44f, 0.24f, 1.00f, 0.85f, 0.30f) \
    X(RED_DYE,      "red_dye",      "RED DYE",      64, 0,   0, 0,    DISC,    0.90f, 0.20f, 0.20f, 1.00f, 0.55f, 0.55f) \
    X(BLUE_DYE,     "blue_dye",     "BLUE DYE",     64, 0,   0, 0,    DISC,    0.20f, 0.35f, 0.95f, 0.55f, 0.70f, 1.00f) \
    X(PURPLE_DYE,   "purple_dye",   "PURPLE DYE",   64, 0,   0, 0,    DISC,    0.62f, 0.25f, 0.85f, 0.85f, 0.60f, 1.00f) \
    X(WORK_TABLE,   "work_table",   "WORK TABLE",   64, 0,  11, FUEL, BLOCK,   0.60f, 0.42f, 0.22f, 0.85f, 0.70f, 0.45f) \
    X(CHEST_BLOCK,  "chest_block",  "CHEST",        64, 0,  12, FUEL, BLOCK,   0.66f, 0.46f, 0.20f, 0.95f, 0.80f, 0.35f) \
    X(PICKAXE,      "pickaxe",      "IRON PICKAXE",  1, 250, 0, 0,    TOOL,    0.62f, 0.44f, 0.24f, 0.86f, 0.88f, 0.92f) \
    X(SWORD,        "sword",        "IRON SWORD",    1, 250, 0, 0,    BLADE,   0.62f, 0.44f, 0.24f, 0.86f, 0.88f, 0.92f) \
    X(AXE,          "axe",          "IRON AXE",      1, 250, 0, 0,    TOOL,    0.62f, 0.44f, 0.24f, 0.75f, 0.78f, 0.84f) \
    X(GEM,          "gem",          "GEM",          16, 0,   0, 0,    DIAMOND, 0.30f, 0.95f, 0.85f, 0.85f, 1.00f, 0.95f)

enum { LAB_FUEL = 1u };   /* the kinds' flag the furnace's fuel slot takes */

#define LAB_ITEM_ID(id, ...) LAB_ITEM_##id,
enum { LAB_ITEM_NONE, LAB_ITEMS(LAB_ITEM_ID) LAB_ITEM_COUNT };
#undef LAB_ITEM_ID

#define LAB_ITEM_ROW(id, nm, wd, st, we, bl, fl, sh, r, g, b, ar, ag, ab) \
    [LAB_ITEM_##id] = { nm, wd, st, we, bl, LAB_##fl, { 0 }, ITEM_SHAPE_##sh, { r, g, b, 1.0f }, { ar, ag, ab, 1.0f } },
enum { LAB_0 = 0 };   /* "flags 0" in the list */
static const ItemKind LAB_KINDS[LAB_ITEM_COUNT] = { LAB_ITEMS(LAB_ITEM_ROW) };
#undef LAB_ITEM_ROW
static const ItemKinds KINDS = { LAB_KINDS, LAB_ITEM_COUNT };

/* ---- The state --------------------------------------------------------------------------- */

enum { A_MAIN, A_HOT, A_GRID, A_RESULT, A_CHEST, A_IN, A_FUEL, A_OUT, A_COUNT };
enum { PACK_SLOTS = 36, HOT_SLOTS = 9, CHEST_SLOTS = 27 };

typedef struct LabItems {
    Recipes      recipes;                    /* read from the baked file at the start */
    char         error[160];                 /* the reader's mistake ('\0': none) */
    Container    pack, chest, table, furnace;
    Hotbar       hotbar;
    ItemScreen   screen;
    RecipeBurner burner;
    int          station_table, station_furnace;
    int          start[LAB_ITEM_COUNT];      /* each kind's count at the start */
    int          account[LAB_ITEM_COUNT];    /* what recipes, the furnace and wear made (+) and used (-) */
    int          ground[LAB_ITEM_COUNT];     /* dropped or placed: out of the containers, into the world */
    int          made, smelted, drops, uses, broke, opened;
    bool         kept;                       /* every kind's count matched its account on every tick */
    float        flash;                      /* 1 just after something was made, fading */
} LabItems;

static void lab_items_start(LabItems *s, Uint64 seed);
static void lab_items_update(LabItems *s, const LabTick *t);
static void lab_items_draw(const LabItems *s, Renderer *r, float alpha, float time);
static void lab_items_bot(const LabItems *s, Input *in, Uint64 tick);

static const float SLOT = 64.0f, GAP = 8.0f;
static const char *const TITLES[A_COUNT] = { "PACK", "HOTBAR", "CRAFTING TABLE", "MAKES", "CHEST", "SMELT", "FUEL", "OUT" };

/* The game's keys for the screen (game/actions.def). */
static const ItemPressKeys KEYS = { ACTION_ITEM_HALF, ACTION_ITEM_SEND, ACTION_ITEM_DROP, ACTION_ITEMS };

static ItemArea area(Container *box, int first, int count, int columns, int role, float x, float y, int send0, int send1)
{
    ItemArea a;
    SDL_zero(a);
    a.box = box;
    a.first = first;
    a.count = count;
    a.columns = columns;
    a.role = role;
    a.at = vec2(x, y);
    a.sends = send0 >= 0 ? 2 : 0;
    a.send[0] = send0;
    a.send[1] = send1;
    return a;
}

/* The screen over these containers: made anew for every call (the update's
 * over the state's own, the drawing's and the bot's over copies). */
static void lab_setup(ItemScreenSetup *set, Container *pack, Container *chest, Container *table, Container *furnace,
                      const Recipes *r, int station)
{
    SDL_zerop(set);
    set->area[A_MAIN] = area(pack, HOT_SLOTS, PACK_SLOTS - HOT_SLOTS, 9, ITEM_AREA_STORE, 636.0f, 520.0f, A_CHEST, A_HOT);
    set->area[A_HOT] = area(pack, 0, HOT_SLOTS, 9, ITEM_AREA_STORE, 636.0f, 820.0f, A_CHEST, A_MAIN);
    set->area[A_GRID] = area(table, 0, 9, 3, ITEM_AREA_GRID, 200.0f, 220.0f, A_HOT, A_MAIN);
    set->area[A_RESULT] = area(NULL, 0, 1, 1, ITEM_AREA_RESULT, 520.0f, 292.0f, -1, -1);
    set->area[A_CHEST] = area(chest, 0, CHEST_SLOTS, 9, ITEM_AREA_STORE, 1100.0f, 220.0f, A_HOT, A_MAIN);
    set->area[A_IN] = area(furnace, RECIPE_BURNER_IN, 1, 1, ITEM_AREA_STORE, 740.0f, 220.0f, A_HOT, A_MAIN);
    set->area[A_FUEL] = area(furnace, RECIPE_BURNER_FUEL, 1, 1, ITEM_AREA_STORE, 740.0f, 364.0f, A_HOT, A_MAIN);
    set->area[A_OUT] = area(furnace, RECIPE_BURNER_OUT, 1, 1, ITEM_AREA_OUTPUT, 880.0f, 292.0f, A_HOT, A_MAIN);
    set->area[A_GRID].station = station;
    set->area[A_RESULT].grid = A_GRID;
    set->area[A_FUEL].accepts = LAB_FUEL;
    for (int a = 0; a < A_COUNT; a++) set->area[a].title = TITLES[a];
    set->areas = A_COUNT;
    set->kinds = &KINDS;
    set->recipes = r;
    set->pack = pack;
    set->slot = SLOT;
    set->gap = GAP;
}

/* A kind's count in every container and the hand. */
static int count_kind(const LabItems *s, int kind)
{
    const int n = container_count(&s->pack, kind) + container_count(&s->chest, kind) + container_count(&s->table, kind) +
                  container_count(&s->furnace, kind);
    return n + (s->screen.held.kind == kind ? s->screen.held.count : 0);
}

static void put(Container *c, int slot, int kind, int count)
{
    c->slot[slot] = item_stack(kind, count);
}

static void lab_items_start(LabItems *s, Uint64 seed)
{
    (void)seed;   /* the bench is the same every time: the bot's script relies on it */
    if (!recipes_read(&s->recipes, &KINDS, lab_items_recipes, s->error, sizeof s->error)) SDL_Log("ITEMS lab: %s", s->error);
    s->station_table = recipes_station(&s->recipes, "table");
    s->station_furnace = recipes_station(&s->recipes, "furnace");
    container_init(&s->pack, PACK_SLOTS);
    container_init(&s->chest, CHEST_SLOTS);
    container_init(&s->table, 9);
    container_init(&s->furnace, RECIPE_BURNER_SLOTS);
    const int hot[HOT_SLOTS][2] = { { LAB_ITEM_OAK_LOG, 12 }, { LAB_ITEM_COAL, 16 }, { LAB_ITEM_IRON_ORE, 6 }, { LAB_ITEM_SAND, 8 },
                                    { LAB_ITEM_DIRT, 8 }, { LAB_ITEM_WATER_BUCKET, 1 }, { LAB_ITEM_RED_DYE, 4 }, { LAB_ITEM_BLUE_DYE, 4 }, { 0, 0 } };
    for (int i = 0; i < HOT_SLOTS; i++) put(&s->pack, i, hot[i][0], hot[i][1]);
    put(&s->pack, 9, LAB_ITEM_BIRCH_LOG, 6);
    put(&s->pack, 10, LAB_ITEM_STICK, 2);
    put(&s->pack, 14, LAB_ITEM_GEM, 5);
    put(&s->chest, 0, LAB_ITEM_IRON_INGOT, 2);
    put(&s->chest, 1, LAB_ITEM_SAND, 20);
    put(&s->chest, 4, LAB_ITEM_COAL, 9);
    put(&s->chest, 9, LAB_ITEM_GLASS, 3);
    put(&s->chest, 13, LAB_ITEM_BUCKET, 2);
    hotbar_init(&s->hotbar, 0, HOT_SLOTS);
    s->burner.recipe = -1;
    for (int k = 1; k < LAB_ITEM_COUNT; k++) s->start[k] = count_kind(s, k);
    s->kept = true;
}

/* What a step made and used, and what it dropped, into the lab's account. */
static void take_account(LabItems *s, const ItemLedger *ledger)
{
    for (int i = 0; i < ledger->kinds; i++) {
        if (ledger->kind[i] > 0 && ledger->kind[i] < LAB_ITEM_COUNT) s->account[ledger->kind[i]] += ledger->delta[i];
    }
}

/* FIRE with the screen closed: the stack in hand is used. A tool wears (and
 * may break); a block is placed, out of the pack into the world. */
static void use_held(LabItems *s, const LabTick *t)
{
    const int slot = hotbar_slot(&s->hotbar);
    const ItemStack held = container_get(&s->pack, slot);
    const ItemKind *k = item_kind(&KINDS, held.kind);
    if (k == NULL) return;
    s->uses++;
    if (k->wear > 0) {
        ItemLedger l = { 0 };
        if (container_wear(&s->pack, &KINDS, slot, 25, &l)) s->broke++;
        take_account(s, &l);
    } else if (k->block != 0) {
        s->ground[held.kind] += container_take(&s->pack, slot, 1).count;
    }
    lab_emit(t, EVT_LAB_PING, held.kind, 960.0f);
}

/* One tick of the open screen, its drops onto the ground. */
static void screen_tick(LabItems *s, const LabTick *t)
{
    ItemPress press;
    item_press_from_input(&press, t->in, &KEYS);
    ItemScreenSetup set;
    lab_setup(&set, &s->pack, &s->chest, &s->table, &s->furnace, &s->recipes, s->station_table);
    const ItemScreenResult res = item_screen_step(&s->screen, &set, &press);
    take_account(s, &res.ledger);
    for (int i = 0; i < res.drops; i++) {
        s->ground[res.drop[i].kind] += res.drop[i].count;
        s->drops++;
    }
    if (res.made > 0) {
        s->made += res.made;
        s->flash = 1.0f;
        lab_emit(t, EVT_LAB_PING, res.made, 600.0f);
    }
}

static void lab_items_update(LabItems *s, const LabTick *t)
{
    s->flash = SDL_max(0.0f, s->flash - t->dt * 2.0f);
    if (input_pressed(t->in, ACTION_ITEMS) && !s->screen.open) {
        ItemScreenSetup set;
        lab_setup(&set, &s->pack, &s->chest, &s->table, &s->furnace, &s->recipes, s->station_table);
        item_screen_open(&s->screen, &set);
        s->opened++;
    } else if (s->screen.open) {
        screen_tick(s, t);
    } else {
        HotbarPress hp;
        hotbar_press_from_input(&hp, t->in, -1, -1);   /* the labs' shoulders change the lab: the hotbar has none */
        hotbar_step(&s->hotbar, &hp);
        if (input_pressed(t->in, ACTION_FIRE)) use_held(s, t);
    }
    ItemLedger burnt = { 0 };   /* the furnace works whether the screen is open or not */
    const int before = container_count(&s->furnace, LAB_ITEM_IRON_INGOT) + container_count(&s->furnace, LAB_ITEM_GLASS);
    recipes_burner_tick(&s->recipes, &KINDS, s->station_furnace, &s->furnace, &s->burner, &burnt);
    take_account(s, &burnt);
    if (container_count(&s->furnace, LAB_ITEM_IRON_INGOT) + container_count(&s->furnace, LAB_ITEM_GLASS) > before) s->smelted++;
    for (int k = 1; k < LAB_ITEM_COUNT; k++) {
        if (count_kind(s, k) + s->ground[k] != s->start[k] + s->account[k]) s->kept = false;
    }
}

/* ---- Drawing ------------------------------------------------------------------------------- */

/* The furnace's flame (the fuel left: a bar beside the fuel slot) and its
 * work's progress (a bar from the input towards the output). */
static void draw_furnace(const LabItems *s, Renderer *r, const ItemDrawStyle *look)
{
    const float burn = s->burner.burn_full > 0 ? (float)s->burner.burn / (float)s->burner.burn_full : 0.0f;
    const float fx = 740.0f - 22.0f, fy = 364.0f;   /* beside the fuel slot, as tall as it */
    renderer_rect(r, vec2(fx, fy + SLOT * 0.5f), 10.0f, SLOT, look->slot);
    renderer_rect(r, vec2(fx, fy + SLOT - SLOT * burn * 0.5f), 10.0f, SLOT * burn, (Color){ 1.0f, 0.55f, 0.15f, 1.0f });
    const int rec = s->burner.recipe;
    const float done = rec >= 0 && rec < s->recipes.recipes ? (float)s->burner.progress / (float)s->recipes.recipe[rec].ticks : 0.0f;
    const float x0 = 740.0f + SLOT + 14.0f, x1 = 880.0f - 14.0f, y = 292.0f + SLOT * 0.5f;   /* between the input's column and the output */
    renderer_rect(r, vec2((x0 + x1) * 0.5f, y), x1 - x0, 8.0f, look->slot);
    renderer_rect(r, vec2(x0 + (x1 - x0) * done * 0.5f, y), (x1 - x0) * done, 8.0f, look->wear);
}

/* The readout: the account of every kind, summed, and whether it held. */
static void draw_readout(const LabItems *s, Renderer *r, const ItemDrawStyle *look)
{
    int now = 0, ground = 0, start = 0, made = 0, used = 0;
    for (int k = 1; k < LAB_ITEM_COUNT; k++) {
        now += count_kind(s, k);
        ground += s->ground[k];
        start += s->start[k];
        made += SDL_max(s->account[k], 0);
        used += SDL_max(-s->account[k], 0);
    }
    char text[160];   /* snprintf never writes past 'sizeof text' bytes */
    snprintf(text, sizeof text, "ITEMS HERE %d + IN THE WORLD %d = AT THE START %d + MADE %d - USED %d", now, ground, start, made, used);
    font_draw_text(r, text, vec2(960.0f, 944.0f), 22.0f, FONT_ALIGN_CENTER, look->text);
    const Color good = { 0.45f, 1.0f, 0.55f, 1.0f }, bad = { 1.0f, 0.35f, 0.3f, 1.0f };
    snprintf(text, sizeof text, "%s   RECIPES %d   MADE %d   SMELTED %d   DROPPED %d   TOOL USES %d",
             s->kept ? "EVERY KIND KEPT TO ITS COUNT" : "A COUNT WAS BROKEN", s->recipes.recipes, s->made, s->smelted, s->drops, s->uses);
    font_draw_text(r, text, vec2(960.0f, 978.0f), 20.0f, FONT_ALIGN_CENTER, s->kept ? good : bad);
    if (s->error[0] != '\0') font_draw_text(r, s->error, vec2(960.0f, 1006.0f), 20.0f, FONT_ALIGN_CENTER, bad);
}

static void lab_items_draw(const LabItems *s, Renderer *r, float alpha, float time)
{
    (void)alpha;
    (void)time;
    const UiStyle ui = ui_style_holo();
    ItemDrawStyle look = item_draw_style(&ui);
    look.count = color_mix(look.count, (Color){ 1.0f, 1.0f, 1.0f, 1.0f }, s->flash * 0.5f);
    if (s->screen.open) {
        Container pack = s->pack, chest = s->chest, table = s->table, furnace = s->furnace;   /* the drawing's copies */
        ItemScreenSetup set;
        lab_setup(&set, &pack, &chest, &table, &furnace, &s->recipes, s->station_table);
        item_screen_draw(r, &s->screen, &set, &look);
        draw_furnace(s, r, &look);
        font_draw_text(r, "E: CLOSE   CLICK: TAKE / PUT   RIGHT: HALF / ONE   DRAG: SPREAD   SHIFT: SEND   X F Q: HALF SEND DROP",
                       vec2(960.0f, 112.0f), 18.0f, FONT_ALIGN_CENTER, look.title);
    } else {
        hotbar_draw(r, &s->hotbar, &s->pack, &KINDS, &look, HUD_BOTTOM_CENTRE, 0.0f, 190.0f, SLOT, GAP);
        const ItemKind *k = item_kind(&KINDS, hotbar_held(&s->hotbar, &s->pack).kind);
        char text[96];
        snprintf(text, sizeof text, "IN HAND: %s", k != NULL ? k->words : "NOTHING");
        font_draw_text(r, text, vec2(960.0f, 760.0f), 26.0f, FONT_ALIGN_CENTER, look.title);
        font_draw_text(r, "E: ITEMS   1 - 9 OR THE WHEEL: THE HOTBAR   FIRE: USE WHAT IS IN HAND", vec2(960.0f, 112.0f), 18.0f,
                       FONT_ALIGN_CENTER, look.title);
    }
    draw_readout(s, r, &look);
}

/* ---- The bot ------------------------------------------------------------------------------ */

/* What one step of the script does. */
typedef enum BotDo { B_KEY, B_CLICK, B_RIGHT, B_SHIFT, B_DRAG, B_NAV, B_NUMBER, B_WHEEL, B_USE, B_WAIT } BotDo;
typedef struct BotStep {
    int what;    /* a BotDo */
    int a, i;    /* an area and a slot; B_KEY: the action; B_NAV: the direction; B_DRAG: the slots as bits */
} BotStep;

enum { STEP_TICKS = 20 };

static const BotStep SCRIPT[] = {
    { B_KEY, ACTION_ITEMS, 0 },
    /* Three oak logs into the grid, one at a time; all the planks they make into the pack. */
    { B_CLICK, A_HOT, 0 }, { B_RIGHT, A_GRID, 4 }, { B_RIGHT, A_GRID, 4 }, { B_RIGHT, A_GRID, 4 }, { B_CLICK, A_HOT, 0 },
    { B_SHIFT, A_RESULT, 0 },
    /* Two planks one over the other: sticks into the hand, onto the sticks in the pack. */
    { B_CLICK, A_HOT, 8 }, { B_RIGHT, A_GRID, 1 }, { B_RIGHT, A_GRID, 4 }, { B_CLICK, A_HOT, 8 }, { B_CLICK, A_RESULT, 0 },
    { B_CLICK, A_MAIN, 1 },
    /* Coal over a stick: torches. */
    { B_CLICK, A_HOT, 1 }, { B_RIGHT, A_GRID, 1 }, { B_CLICK, A_HOT, 1 }, { B_CLICK, A_MAIN, 1 }, { B_RIGHT, A_GRID, 4 },
    { B_CLICK, A_MAIN, 1 }, { B_SHIFT, A_RESULT, 0 },
    /* Ore and two coal into the furnace. */
    { B_CLICK, A_HOT, 2 }, { B_CLICK, A_IN, 0 }, { B_CLICK, A_HOT, 1 }, { B_RIGHT, A_FUEL, 0 }, { B_RIGHT, A_FUEL, 0 }, { B_CLICK, A_HOT, 1 },
    /* Red and blue, apart: purple, by count. */
    { B_CLICK, A_HOT, 6 }, { B_RIGHT, A_GRID, 0 }, { B_CLICK, A_HOT, 6 }, { B_CLICK, A_HOT, 7 }, { B_RIGHT, A_GRID, 8 },
    { B_CLICK, A_HOT, 7 }, { B_CLICK, A_RESULT, 0 }, { B_CLICK, A_MAIN, 3 },
    /* Dirt spread over four cells by a drag, the water bucket: mud, and the bucket stays. */
    { B_CLICK, A_HOT, 4 }, { B_DRAG, A_GRID, 0x1b }, { B_CLICK, A_HOT, 5 }, { B_CLICK, A_GRID, 8 }, { B_SHIFT, A_RESULT, 0 },
    /* Closed with things in the grid (they go back to the pack), opened again. */
    { B_KEY, ACTION_ITEMS, 0 }, { B_WAIT, 0, 0 }, { B_KEY, ACTION_ITEMS, 0 },
    /* The chest's ingots sent to the pack; the keys: the cursor down onto the glass, half of it taken, dropped. */
    { B_SHIFT, A_CHEST, 0 }, { B_NAV, 0, 1 }, { B_KEY, ACTION_ITEM_HALF, 0 }, { B_KEY, ACTION_ITEM_DROP, 0 },
    { B_WAIT, 0, 0 }, { B_WAIT, 0, 0 }, { B_WAIT, 0, 0 }, { B_WAIT, 0, 0 },
    /* The furnace's ingots: three across the top of the grid, two sticks below: a pickaxe. */
    { B_CLICK, A_OUT, 0 }, { B_RIGHT, A_GRID, 0 }, { B_RIGHT, A_GRID, 1 }, { B_RIGHT, A_GRID, 2 }, { B_CLICK, A_CHEST, 26 },
    { B_CLICK, A_MAIN, 1 }, { B_RIGHT, A_GRID, 4 }, { B_RIGHT, A_GRID, 7 }, { B_CLICK, A_MAIN, 1 },
    { B_CLICK, A_RESULT, 0 }, { B_CLICK, A_HOT, 8 }, { B_CLICK, A_CHEST, 25 },
    /* Closed: the pickaxe in hand by its number, used; the wheel. */
    { B_KEY, ACTION_ITEMS, 0 }, { B_NUMBER, 9, 0 }, { B_USE, 0, 0 }, { B_USE, 0, 0 }, { B_USE, 0, 0 }, { B_WHEEL, 1, 0 },
    { B_USE, 0, 0 }, { B_KEY, ACTION_ITEMS, 0 },
};
enum { SCRIPT_STEPS = (int)(sizeof SCRIPT / sizeof SCRIPT[0]) };

/* The middle of slot 'i' of area 'a' (the layout alone: no container is read). */
static Vec2 slot_mid(const LabItems *s, int a, int i)
{
    Container none;   /* the layout reads no slot: one empty container stands for all */
    container_init(&none, 0);
    ItemScreenSetup set;
    lab_setup(&set, &none, &none, &none, &none, &s->recipes, s->station_table);
    const Vec2 c = item_area_slot(&set, a, i);
    return vec2(c.x + SLOT * 0.5f, c.y + SLOT * 0.5f);
}

/* The pointer at 'at' this tick (the labs' Input forgets it every tick). */
static void point(Input *in, Vec2 at)
{
    in->mouse_seen = in->mouse_moved = true;
    in->mouse_x = at.x;
    in->mouse_y = at.y;
}

/* A drag across the slots of area 'a' whose bits are in 'bits', the primary held. */
static void bot_drag(const LabItems *s, Input *in, int a, int bits, int phase)
{
    int slots[9], n = 0;
    for (int i = 0; i < 9; i++) if ((bits >> i & 1) != 0) slots[n++] = i;
    const int at = SDL_clamp((phase - 4) / 3, 0, n - 1);
    point(in, slot_mid(s, a, slots[at]));
    in->mouse_down[INPUT_MOUSE_LEFT] = phase >= 4 && phase < 4 + 3 * n;
}

static void bot_step(const LabItems *s, Input *in, const BotStep *st, int phase)
{
    const bool press = phase == 8;
    switch (st->what) {
    case B_KEY:    in->down[st->a] = press; break;
    case B_CLICK:  point(in, slot_mid(s, st->a, st->i)); in->mouse_down[INPUT_MOUSE_LEFT] = press; break;
    case B_RIGHT:  point(in, slot_mid(s, st->a, st->i)); in->mouse_down[INPUT_MOUSE_RIGHT] = press; break;
    case B_SHIFT:  point(in, slot_mid(s, st->a, st->i)); in->mouse_down[INPUT_MOUSE_LEFT] = press; in->shift = press; break;
    case B_DRAG:   bot_drag(s, in, st->a, st->i, phase); break;
    case B_NAV:    in->menu_x = phase == 8 ? (float)st->a : 0.0f; in->menu_y = phase == 8 ? (float)st->i : 0.0f; break;
    case B_NUMBER: if (press) { in->typed[0] = (Uint16)(SDL_SCANCODE_1 + st->a - 1); in->typed_count = 1; } break;
    case B_WHEEL:  in->wheel = press ? (float)st->a : 0.0f; break;
    case B_USE:    in->down[ACTION_FIRE] = press; break;
    default: break;
    }
}

/* After the script: a click, a right click or a shift-click on a slot picked
 * by a hash of the tick, the screen opened and closed now and then. */
static void bot_wander(const LabItems *s, Input *in, Uint64 tick)
{
    Uint64 h = (tick / STEP_TICKS) * 0x9E3779B97F4A7C15ull;
    h ^= h >> 29;
    h *= 0xBF58476D1CE4E5B9ull;
    h ^= h >> 32;
    const int phase = (int)(tick % STEP_TICKS);
    const bool press = phase == 8;
    if (!s->screen.open || h % 40 == 0) {
        in->down[ACTION_ITEMS] = press;
        return;
    }
    const int a = (int)((h >> 8) % A_COUNT);
    const int counts[A_COUNT] = { PACK_SLOTS - HOT_SLOTS, HOT_SLOTS, 9, 1, CHEST_SLOTS, 1, 1, 1 };
    point(in, slot_mid(s, a, (int)((h >> 16) % (Uint64)counts[a])));
    const int how = (int)((h >> 40) % 4);
    in->mouse_down[how == 1 ? INPUT_MOUSE_RIGHT : INPUT_MOUSE_LEFT] = press;
    in->shift = press && how == 2;
}

static void lab_items_bot(const LabItems *s, Input *in, Uint64 tick)
{
    const Uint64 step = tick / STEP_TICKS;
    if (step < (Uint64)SCRIPT_STEPS) bot_step(s, in, &SCRIPT[step], (int)(tick % STEP_TICKS));
    else bot_wander(s, in, tick);
}

/* The bot's script made planks, sticks, torches, purple, mud and the
 * pickaxe, smelted ingots, dropped something and wore the pickaxe; the
 * count of every kind held on every tick, through the script and the random
 * clicking after it; the recipes read; and a frame draws, open and closed. */
static void lab_items_check(void)
{
    static LabRun run;
    run_lab(&run, lab_find("items"), 3, SCRIPT_STEPS * STEP_TICKS + LAB_TEST_TICKS * 2);
    const LabItems *s = LAB_AS(LabItems, &run.state);
    CHECK(s->error[0] == '\0' && s->recipes.recipes == 14);
    CHECK(s->kept);
    CHECK(s->made >= 8 && s->smelted >= 3 && s->drops >= 1 && s->opened >= 3);
    CHECK(s->account[LAB_ITEM_TORCH] >= 4 && s->account[LAB_ITEM_PURPLE_DYE] >= 2);   /* made, and used by no recipe */
    CHECK(s->account[LAB_ITEM_MUD] >= 4 && s->account[LAB_ITEM_PICKAXE] >= 1);
    CHECK(s->uses >= 4);
    CHECK(draw_lab(lab_find("items"), &run.state).vertices > 0u);
    LabRun *early = &run;
    run_lab(early, lab_find("items"), 3, STEP_TICKS * 30);
    CHECK(LAB_AS(LabItems, &early->state)->screen.open && draw_lab(lab_find("items"), &early->state).vertices > 1000u);
}

LAB_DEFINE(items, LabItems, "ITEMS", "A PACK, A HOTBAR, A CHEST, A CRAFTING TABLE AND A FURNACE: RECIPES FROM A FILE", "world", lab_items_check);
