/* =============================================================================
 * game/lab_layers.c: the LAYERS lab: the interface drawn after the bloom
 *
 * What it shows: render/layer.h. A bright neon ring turns behind two
 * panels of words. The left panel is drawn in the SCENE, as every HUD was
 * up to now: its words bloom with the ring and are graded with it. The
 * right panel is drawn in the interface's layer, over the finished picture:
 * no bloom, round corners with a one-pixel rim, sharp at the window's own
 * pixels (make the window large, or small, to see it). A caption at the
 * bottom is in the SHOW layer, the one made for a recording.
 *
 * FIRE moves the right panel between the layers (interface, scene), to see
 * the same calls drawn both ways. A recording of this lab (PERDIA_SNAP) takes
 * the scene alone unless PERDIA_SNAP_HUD says otherwise (core/snap.h).
 *
 * The state follows the labs' rules (game/lab_hello.c): fixed size, no
 * pointer it owns, changed only by start and update.
 *
 * The drawing shows the one rule of render/layer.h: renderer_set_layer says
 * where the calls that FOLLOW go, and hands back the layer before it, which
 * is put back afterwards. The same panel function draws both panels; only
 * the layer in force differs.
 * ============================================================================= */

#include <stdbool.h>
#include <SDL3/SDL_stdinc.h>
#include "input/input.h"
#include "render/renderer.h"
#include "game/lab_tick.h"
#include "game/lab.h"

#include <SDL3/SDL.h>
#include "core/config.h"
#include "core/math.h"
#include "render/font.h"
#include "render/layer.h"
#include "render/neon.h"

typedef struct LabLayers {
    float spin, prev_spin;   /* the ring's turn, radians (prev_: last tick's, for smooth drawing) */
    bool  in_scene;          /* the right panel is drawn in the scene too (FIRE swaps) */
    int   presses;           /* how many times FIRE swapped it (the tests read it) */
} LabLayers;

/* Starts the lab: the right panel in the interface's layer. */
static void lab_layers_start(LabLayers *s, Uint64 seed);

/* One tick: the ring turns; FIRE moves the right panel to the other layer. */
static void lab_layers_update(LabLayers *s, const LabTick *t);

/* The ring, the two panels and the caption, each in its layer. */
static void lab_layers_draw(const LabLayers *s, Renderer *r, float alpha, float time);

/* Taps FIRE now and then. */
static void lab_layers_bot(const LabLayers *s, Input *in, Uint64 tick);

/* The lab's numbers: screen units, seconds and radians. */
static const float SPIN_RATE = 0.5f;      /* the ring's turn, radians a second */
static const float RING_X    = 960.0f;    /* the ring's middle: behind both panels */
static const float RING_Y    = 560.0f;
static const float RING_SIZE = 330.0f;
static const float LEFT_X    = 560.0f;    /* the panels' middles */
static const float RIGHT_X   = 1360.0f;
static const float PANEL_Y   = 560.0f;
static const float PANEL_W   = 640.0f;
static const float PANEL_H   = 300.0f;
static const float ROUND     = 18.0f;     /* the panels' corner radius */
static const float TEXT_SIZE = 24.0f;
static const float LINE_STEP = 52.0f;     /* from one line of words to the next */
static const float CAPTION_Y = 940.0f;

/* Colours: art direction, so they stay in code. The ring is "hot" (above 1): it blooms. */
static const Color RING    = { 1.6f, 0.5f, 1.4f, 1.0f };
static const Color PANEL   = { 0.02f, 0.04f, 0.09f, 0.82f };
static const Color WORDS   = { 0.75f, 0.92f, 1.0f, 1.0f };
static const Color DIM     = { 0.5f, 0.62f, 0.75f, 1.0f };
static const Color CAPTION = { 1.0f, 0.85f, 0.4f, 1.0f };

static void lab_layers_start(LabLayers *s, Uint64 seed)
{
    (void)seed;   /* no randomness */
    (void)s;      /* zeroed by game/lab.c: the right panel starts in the interface's layer */
}

static void lab_layers_update(LabLayers *s, const LabTick *t)
{
    s->prev_spin = s->spin;
    s->spin += SPIN_RATE * t->dt;
    const float turn = 2.0f * SDL_PI_F;
    if (s->spin > turn) { s->spin -= turn; s->prev_spin -= turn; }   /* both: the drawing's blend never jumps */
    if (input_pressed(t->in, ACTION_FIRE)) {
        s->in_scene = !s->in_scene;
        s->presses++;
    }
}

/* A panel and three lines of words, in whatever layer is in force. */
static void draw_panel(Renderer *r, float x, const char *title, const char *line1, const char *line2)
{
    renderer_round_rect(r, vec2(x, PANEL_Y), PANEL_W, PANEL_H, ROUND, PANEL);
    const float top = PANEL_Y - LINE_STEP - TEXT_SIZE * 0.5f;
    font_draw_text(r, title, vec2(x, top), TEXT_SIZE, FONT_ALIGN_CENTER, WORDS);
    font_draw_text(r, line1, vec2(x, top + LINE_STEP), TEXT_SIZE * 0.8f, FONT_ALIGN_CENTER, DIM);
    font_draw_text(r, line2, vec2(x, top + LINE_STEP * 2.0f), TEXT_SIZE * 0.8f, FONT_ALIGN_CENTER, DIM);
}

static void lab_layers_draw(const LabLayers *s, Renderer *r, float alpha, float time)
{
    (void)time;
    const float spin = s->prev_spin + (s->spin - s->prev_spin) * alpha;
    /* The scene: the ring, and the left panel over it. Both bloom. */
    neon_ngon(r, vec2(RING_X, RING_Y), RING_SIZE, 6, spin, 6.0f, RING);
    neon_ngon(r, vec2(RING_X, RING_Y), RING_SIZE * 0.7f, 6, -spin, 4.0f, RING);
    draw_panel(r, LEFT_X, "IN THE SCENE", "BLOOMED AND GRADED", "WITH THE WORLD");

    /* The interface's layer: over the finished picture. 'before' is the
     * layer that was in force (the scene), put back at the end. */
    const RenderLayer before = renderer_set_layer(r, s->in_scene ? RENDER_LAYER_SCENE : RENDER_LAYER_UI);
    if (s->in_scene) draw_panel(r, RIGHT_X, "IN THE SCENE TOO", "FIRE: BACK TO", "THE INTERFACE'S LAYER");
    else             draw_panel(r, RIGHT_X, "THE INTERFACE", "AFTER THE BLOOM", "FIRE: INTO THE SCENE");

    /* The SHOW layer: what a recording may take in place of the working interface. */
    renderer_set_layer(r, RENDER_LAYER_SHOW);
    font_draw_text(r, "THE SHOW LAYER: A CAPTION FOR A RECORDING", vec2((float)GAME_WIDTH * 0.5f, CAPTION_Y), TEXT_SIZE,
                   FONT_ALIGN_CENTER, CAPTION);
    renderer_set_layer(r, before);
}

static void lab_layers_bot(const LabLayers *s, Input *in, Uint64 tick)
{
    (void)s;
    in->down[ACTION_FIRE] = (tick % 90) < 3;   /* a short tap every 90 ticks */
}

/* ---- Registration: this file is the whole lab ---------------------------------- */
LAB_DEFINE(layers, LabLayers, "LAYERS", "THE INTERFACE DRAWN AFTER THE BLOOM: SCENE - INTERFACE - SHOW. FIRE: SWAP", "ui", NULL);
