/* =============================================================================
 * systems/recipes.h: recipes read from a game's text file, matched against a
 * grid of items, and taken; and a timed recipe that burns fuel
 *
 * Making things from things. A game ships its recipes as TEXT (baked into
 * the program with perdia_bake_text, or read from a file at start) and
 * recipes_read turns the text into a Recipes table: plain set-up data,
 * made once and handed to every call, never World state. Three kinds:
 *
 *   SHAPED     a pattern of cells in a grid (2 x 2 by hand, 3 x 3 at a
 *              table): matched ANYWHERE it fits in the grid (the empty rows
 *              and columns round it do not count), and mirrored left to
 *              right too if the recipe says "mirror";
 *   SHAPELESS  a count of each input in any cells of the grid, nothing else;
 *   TIMED      one input and a fuel, and time: a furnace's slots
 *              (recipes_burner_tick).
 *
 * An input names a KIND ("stick") or a GROUP of kinds ("@plank": any of the
 * group), and may name what it LEAVES BEHIND when used ("milk>bucket": the
 * emptied bucket stays). A recipe belongs to a STATION, which the file
 * names: a grid of a side (hand 2, table 3), which may also make the
 * recipes of smaller stations ("station table 3 hand"), or a timed one.
 *
 * THE FILE. One thing a line, words between spaces, '#' starts a comment
 * (systems/lineparse.h reads it):
 *
 *     station hand 2                         # a grid of 2 x 2
 *     station table 3 hand                   # 3 x 3, and every recipe of 'hand'
 *     station furnace timed                  # an input, a fuel, an output
 *     group plank oak_plank birch_plank      # "@plank" is any of these
 *     shaped hand stick*4 P/P P=@plank       # rows split by '/', '.' an empty cell
 *     shaped table pickaxe PPP/.S./.S. P=@plank S=stick
 *     shaped table hoe mirror PP/.S/.S P=@plank S=stick   # also as its mirror image
 *     shapeless hand torch*4 coal stick      # one coal and one stick, anywhere
 *     shapeless table cake milk>bucket*3 sugar*2 egg wheat*3   # "*3": three cells of it
 *     timed furnace iron_ingot iron_ore 200  # 200 ticks a piece
 *     fuel coal 1600                         # ticks of burning one gives
 *     fuel @plank 300
 *
 * Mistakes are refused with their line ("line 12: unknown kind 'stik'"):
 * an unknown word, kind, group or station; a ragged pattern (rows of
 * different lengths); a pattern bigger than its station's grid; a letter
 * with no key, a key not in the pattern; a result bigger than its largest
 * stack; and a DUPLICATE, a recipe with the same inputs at the same station
 * as one before it (a mirrored recipe is the same as its mirror image).
 * Two recipes that overlap only through a group ("@plank" and "oak_plank")
 * are allowed: the one earlier in the file wins.
 *
 * THE MATCH is a pure function of the grid and the table: the grid is cut
 * to the box round its filled cells, and that box's size and which of its
 * cells are filled make a KEY; the table keeps its recipes sorted by key
 * (a mirrored recipe twice), so a binary search finds the few that can
 * match, and each is then compared cell by cell (a shapeless one by
 * assigning inputs to cells, trying every way when groups overlap). Exact,
 * and fast for hundreds of recipes: tens of comparisons, no allocation.
 *
 * TAKING a result (recipes_take) uses ONE item of every filled cell and
 * hands back the result and what was left behind (into the cell it came
 * from when that cell is now empty, else handed back too). The caller says
 * where the result goes (the hand, the pack) BEFORE taking, so nothing is
 * made that has nowhere to go (ui/item_screen.h does).
 *
 * Ownership: a Recipes is plain data (no pointer; about 100 KB at its
 * limits, so a game keeps one static or in set-up storage, not on the
 * stack). recipes_read writes into the caller's table; nothing allocates.
 * The text and the kinds are BORROWED for the call.
 *
 * Example (from labs/game/lab_items.c):
 *     if (!recipes_read(&s->recipes, &KINDS, lab_items_recipes, s->error, sizeof s->error)) SDL_Log("ITEMS lab: %s", s->error);
 *     s->station_table = recipes_station(&s->recipes, "table");
 *     s->station_furnace = recipes_station(&s->recipes, "furnace");
 *     ...
 *     ItemLedger burnt = { 0 };   // the furnace works whether the screen is open or not
 *     recipes_burner_tick(&s->recipes, &KINDS, s->station_furnace, &s->furnace, &s->burner, &burnt);
 * ============================================================================= */
#pragma once

#include <stdbool.h>
#include <stddef.h>   /* size_t */
#include <SDL3/SDL_stdinc.h>
#include "core/describe.h"
#include "systems/items.h"

/* The table's limits. */
enum {
    RECIPES_MAX = 512,          /* recipes in a table */
    RECIPE_SIDE = 3,            /* the largest grid's side */
    RECIPE_CELLS = 9,           /* RECIPE_SIDE squared: the cells a recipe or a grid has */
    RECIPE_STATIONS = 16,       /* stations named in a file */
    RECIPE_GROUPS = 64,         /* groups named in a file */
    RECIPE_GROUP_KINDS = 32,    /* kinds in one group */
    RECIPE_FUELS = 64,          /* fuel lines */
    RECIPE_WORD = 24,           /* a station's or a group's name, its '\0' included */
};

/* The three kinds of recipe. */
typedef enum RecipeType {
    RECIPE_SHAPED,
    RECIPE_SHAPELESS,
    RECIPE_TIMED,
} RecipeType;

/* One recipe. An input is a kind (> 0), a group (< 0: group -1 - in), or an
 * empty cell (0). */
typedef struct Recipe {
    int       type;                 /* a RecipeType */
    int       station;              /* the station's index in the table */
    int       w, h;                 /* SHAPED: the pattern's size, cut to its filled cells; else w is how many inputs, h 1 */
    bool      mirror;               /* SHAPED: it matches its mirror image too */
    int       in[RECIPE_CELLS];     /* SHAPED: row by row, w x h; else the inputs 0 .. w-1, each one cell */
    int       leave[RECIPE_CELLS];  /* the kind each input leaves behind when used (0: nothing) */
    ItemStack result;               /* what it makes */
    int       ticks;                /* TIMED: how long one takes */
    int       line;                 /* the line of the file it came from */
} Recipe;

/* A station: where recipes are made. */
typedef struct RecipeStation {
    char   name[RECIPE_WORD];
    int    side;     /* a grid's side, 1 .. RECIPE_SIDE; 0 for a timed station */
    bool   timed;    /* an input, a fuel and an output (recipes_burner_tick) */
    Uint32 serves;   /* the stations whose recipes it makes, as bits (its own always) */
} RecipeStation;

/* A group of kinds an input may name ("@plank"). */
typedef struct RecipeGroup {
    char name[RECIPE_WORD];
    int  count;
    int  kind[RECIPE_GROUP_KINDS];
} RecipeGroup;

/* A fuel: what it is (a kind or a group, as an input), how long one burns,
 * and what it leaves behind. */
typedef struct RecipeFuel {
    int what;
    int ticks;
    int leave;
} RecipeFuel;

/* One line of the index: a key and the recipe it leads to. */
typedef struct RecipeKey {
    Uint32 key;
    int    recipe;
    int    mirrored;   /* 1: the mirror image's key */
} RecipeKey;

/* The whole table, made by recipes_read. */
typedef struct Recipes {
    int           recipes;
    Recipe        recipe[RECIPES_MAX];
    int           stations;
    RecipeStation station[RECIPE_STATIONS];
    int           groups;
    RecipeGroup   group[RECIPE_GROUPS];
    int           fuels;
    RecipeFuel    fuel[RECIPE_FUELS];
    int           keys;
    RecipeKey     key[RECIPES_MAX * 2];   /* sorted by key, then recipe: what recipes_match searches */
} Recipes;

/* What a grid matches. recipe -1: nothing. */
typedef struct RecipeMatch {
    int recipe;                   /* the recipe's index, or -1 */
    bool mirrored;                /* SHAPED: it matched as its mirror image */
    int leave[RECIPE_CELLS];      /* for each cell of the grid: the kind it leaves behind when used (0: none) */
} RecipeMatch;

/* What taking a result made. */
typedef struct RecipeTake {
    ItemStack result;                  /* the recipe's result */
    int       lefts;                   /* how many of 'left' are used */
    ItemStack left[RECIPE_CELLS];      /* what was left behind and found no empty cell of its own */
} RecipeTake;

/* The slots of a timed station's container, in order. */
enum { RECIPE_BURNER_IN = 0, RECIPE_BURNER_FUEL = 1, RECIPE_BURNER_OUT = 2, RECIPE_BURNER_SLOTS = 3 };

/* A timed station's own state, World state beside its container: which
 * recipe it works on, how far, and how much burning is left. Zero to start. */
typedef struct RecipeBurner {
    int recipe;      /* the recipe in progress (-1 or 0 with progress 0: none) */
    int progress;    /* ticks of it done */
    int burn;        /* ticks of burning left */
    int burn_full;   /* what the last fuel gave (for a gauge) */
} RecipeBurner;

/* ---- Reading ------------------------------------------------------------------- */

/* Reads 'text' (the whole file, '\0'-ended) into '*out', the kinds' names
 * looked up in 'kinds'. True when it read; false at the first mistake, with
 * "line N: what" in 'error' (size bytes; may be NULL) and '*out' left empty
 * (no recipes), so a game that goes on has nothing wrong to match. */
bool recipes_read(Recipes *out, const ItemKinds *kinds, const char *text, char *error, size_t error_size);

/* The station called 'name', or -1. */
int recipes_station(const Recipes *r, const char *name);

/* True when kind 'kind' is what input 'in' asks for (the kind itself, or a
 * member of the group). */
bool recipes_accepts(const Recipes *r, int in, int kind);

/* ---- Matching and taking ------------------------------------------------------------ */

/* The index's keys: a SHAPED pattern's (w x h cells, 'in' row by row, which
 * of them are filled), and a SHAPELESS recipe's (how many inputs). The
 * reader files recipes under them and the match looks the grid up by them. */
Uint32 recipes_key_shaped(int w, int h, const int *in);
Uint32 recipes_key_shapeless(int inputs);

/* What 'grid' makes at station 'station': the grid is the station's side
 * squared cells, row by row (a Container of side x side slots; more slots
 * are not read). The first recipe in the file's order that matches; recipe
 * -1 for none, an unknown or a timed station, or a grid too small. */
RecipeMatch recipes_match(const Recipes *r, const ItemKinds *kinds, int station, const Container *grid);

/* Takes the result once: matches, then uses one item of every filled cell
 * and puts what each leaves behind into its cell when that is now empty,
 * else into out->left. False (nothing changed, out->result empty) when
 * nothing matches. 'ledger' (may be NULL) is told the result (+), the
 * inputs (-) and what was left behind (+). */
bool recipes_take(const Recipes *r, const ItemKinds *kinds, int station, Container *grid, RecipeTake *out, ItemLedger *ledger);

/* ---- A timed station ------------------------------------------------------------------ */

/* The timed recipe of station 'station' that takes 'kind', or -1. */
int recipes_timed_for(const Recipes *r, int station, int kind);

/* How long a fuel of 'kind' burns, in ticks (0: not a fuel). */
int recipes_fuel_ticks(const Recipes *r, int kind);

/* One tick of a timed station: 'slots' holds its input, fuel and output
 * (RECIPE_BURNER_IN, _FUEL, _OUT; at least 3 slots). When the input has a
 * timed recipe of this station whose result fits in the output and nothing
 * burns, one fuel is used (what it leaves behind takes its slot; a fuel
 * that leaves something is only used when it is the last of its stack).
 * While it burns, the work goes on; when it has taken the recipe's ticks,
 * one input is used and the result put out. Work stops (its progress back
 * to 0) when the input is taken away or the output is full. 'ledger' (may be
 * NULL) is told what was used and made. */
void recipes_burner_tick(const Recipes *r, const ItemKinds *kinds, int station, Container *slots, RecipeBurner *b, ItemLedger *ledger);

/* ---- Descriptions (core/describe.h) ------------------------------------------------- */

extern const DescType desc_recipe_burner;   /* RecipeBurner */
