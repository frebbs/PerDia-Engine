/* =============================================================================
 * render/layer.h: the layers of a frame (the scene, and the interface over it)
 *
 * A frame is drawn in this order:
 *
 *   1. the SCENE     everything drawn as before: the 2D batch and the 3D
 *                    passes, into the HDR picture;
 *   2. the post-effects (bloom, tone mapping), out to the window;
 *   3. the INTERFACE what a person reads and acts through, drawn over the
 *                    finished picture at the window's own pixels.
 *
 * So the interface is not bloomed or graded with the world, and it stays
 * sharp when the scene is drawn smaller than the window (RENDER 1080P under
 * a 4K window). It is still drawn with the same calls (renderer_rect,
 * font_draw_text, a radar...): renderer_set_layer says which layer the calls
 * that FOLLOW go to, and every run of the batch remembers its layer.
 *
 * There are two interface layers, so that a RECORDING can choose:
 *   RENDER_LAYER_UI    the working interface, as the person uses it;
 *   RENDER_LAYER_SHOW  an interface made for showing (a clip, a still).
 * The window shows both (renderer_set_window_layers changes that). A
 * captured frame (core/snap.h, core/host.h's recorder) takes the scene
 * ALONE unless renderer_set_capture_layers adds layers to it. What is drawn
 * in the scene layer is part of the picture and is always captured: an
 * arcade game's bloomed HUD stays where it was.
 *
 * KINDS. A run also has a KIND: how its pixels are made. PLAIN is texture x
 * colour. DISTANCE reads the texture as a distance field (the real font,
 * render/sdffont.h): sharp edges at any size. CORNER draws quarter circles
 * with a one-pixel rim (renderer_round_rect). Both work in every layer.
 *
 * SMOOTH LINES. The scene is drawn with 4 samples a pixel (MSAA), which
 * smooths every slanted edge. The interface is drawn straight into the
 * window, one sample a pixel, so a line there smooths ITSELF: in an
 * interface layer renderer_line (and so the vector font, neon_line, a
 * radar's strokes) draws its rectangle a little wider with a rim that fades
 * over one pixel (the EDGE kind; nobody sets it by hand). Flat shapes there
 * share those runs. What is NOT smoothed in an interface layer: the slanted
 * sides of a filled triangle or polygon.
 *
 * CLIPS. A run may also be CUT to a box of the picture (a panel that
 * scrolls: ui/ui.h): renderer_set_clip puts a box in force, and what is
 * drawn after it shows only inside that box, with an optional soft fade
 * inside its top and bottom edges. The box is a SCISSOR on the GPU (no
 * pixel outside it is even shaded) and the fade is ui.frag's; a clipped run
 * in the scene is drawn with ui.frag too. A box can be written over after
 * the shapes were drawn (render/renderer_patch.h: renderer_rewrite_clip):
 * a panel learns where its edges are only once it closes.
 *
 * ORDER. Within a layer, things are drawn in the order of the calls. The
 * layers themselves are drawn scene, then UI, then SHOW, whatever the order
 * of the calls. A change of layer, kind or clip starts a new run (a draw
 * call): draw a layer's things together.
 *
 * Ownership: the layer, kind and clip in force are fields of the Renderer,
 * reset to the scene, PLAIN and none by renderer_begin_frame (the frame's
 * clips are a small fixed table in it, RENDERER_MAX_CLIPS). The window's and
 * the capture's choice of layers are kept across frames. The two pipelines
 * are the Renderer's (made in renderer_init, released in renderer_shutdown).
 * A collecting renderer (tests, no GPU) records layers and kinds the same
 * way: renderer_run_layer, renderer_run_kind, renderer_run_clip.
 *
 * Example (from labs/game/lab_layers.c):
 *     const RenderLayer before = renderer_set_layer(r, RENDER_LAYER_UI);
 *     renderer_round_rect(r, vec2(PANEL_X, PANEL_Y), PANEL_W, PANEL_H, 14.0f, PANEL);
 *     font_draw_text(r, "THE INTERFACE: AFTER THE BLOOM", vec2(PANEL_X, PANEL_Y - 40.0f), 22.0f, FONT_ALIGN_CENTER, WORDS);
 *     renderer_set_layer(r, before);
 * ============================================================================= */
#pragma once

#include <stdbool.h>
#include <SDL3/SDL.h>
#include "core/math.h"
#include "render/renderer.h"

/* The layers, in the order they are drawn. RENDER_LAYER_COUNT counts them. */
typedef enum RenderLayer {
    RENDER_LAYER_SCENE,   /* the picture: bloomed and graded, always captured */
    RENDER_LAYER_UI,      /* the working interface, over the finished picture */
    RENDER_LAYER_SHOW,    /* an interface made for showing, over that */
    RENDER_LAYER_COUNT
} RenderLayer;

/* Sets of interface layers: one bit a layer (1u << RenderLayer). The scene
 * has no bit: it is always drawn. */
enum {
    RENDER_LAYERS_NONE = 0,
    RENDER_LAYERS_UI   = 1u << RENDER_LAYER_UI,
    RENDER_LAYERS_SHOW = 1u << RENDER_LAYER_SHOW,
    RENDER_LAYERS_ALL  = RENDER_LAYERS_UI | RENDER_LAYERS_SHOW,
};

/* How far beyond its own edge a line's rectangle reaches in an interface
 * layer, logical units: room for the one-pixel rim down to a window half
 * the picture's size (where a pixel is two units; the rim needs half of one). */
#define RENDERER_EDGE_PAD 1.5f

/* How a run's pixels are made (assets/shaders/ui.frag has the arithmetic). */
typedef enum RenderKind {
    RENDER_KIND_PLAIN,      /* texture x colour */
    RENDER_KIND_DISTANCE,   /* the texture's alpha is a distance field (a real font's glyphs) */
    RENDER_KIND_CORNER,     /* no texture: (u, v) in a quarter circle of radius 1 */
    RENDER_KIND_EDGE,       /* no texture: (u, v) in a box -1..1 with a soft rim (a line in an interface layer) */
    RENDER_KIND_OWN_GLOW,   /* texture x colour, in the scene layer REPLACING what is under it and left out of the
                             * renderer's glow (a picture with a glow of its own: the lit pass's under a lens,
                             * render3d/depth3d_lens.h); 2D drawn over it later glows as it would. Elsewhere: PLAIN */
    RENDER_KIND_COUNT
} RenderKind;

/* Everything drawn AFTER this call goes to 'layer', until it is changed
 * again or the frame ends. Returns the layer that was in force, to put back
 * (like renderer_push_scale's pair). A layer out of range counts as the scene. */
RenderLayer renderer_set_layer(Renderer *r, RenderLayer layer);
/* The layer in force. */
RenderLayer renderer_layer(const Renderer *r);

/* The same for the kind. A picture or shape drawn while a kind other than
 * PLAIN is in force is drawn that way: set it round the calls that mean it
 * and put the old one back. */
RenderKind renderer_set_kind(Renderer *r, RenderKind kind);

/* Puts 'clip' in force (render/renderer.h: RenderClip; its box is taken
 * through the scale and offset in force now, as a vertex would be): what is
 * drawn after this call is cut to it, until another clip is put in force or
 * the frame ends. Returns the NUMBER of the clip that was in force before
 * (0: none), to put back with renderer_put_clip. When the frame's table is
 * full (RENDERER_MAX_CLIPS) nothing is cut: no clip is put in force.
 *     const Uint8 before = renderer_set_clip(r, (RenderClip){ .x = 100, .y = 200, .w = 400, .h = 300, .on = true });
 *     ... shapes ...
 *     renderer_put_clip(r, before);
 * Clips do not nest: the box in force is the last one set, not the overlap. */
Uint8 renderer_set_clip(Renderer *r, RenderClip clip);
/* Puts the clip 'number' (as renderer_set_clip and renderer_clip return
 * it; 0: none) in force again. A number not set this frame counts as none. */
void renderer_put_clip(Renderer *r, Uint8 number);
/* The number of the clip in force (0: none). */
Uint8 renderer_clip(const Renderer *r);
/* The clip of run 'run', for a test: true and '*out' (may be NULL) filled
 * when the run is cut (its clip is on), false otherwise. */
bool renderer_run_clip(const Renderer *r, Uint32 run, RenderClip *out);

/* Which interface layers the WINDOW shows: a set of RENDER_LAYERS_ bits
 * (the default, also for a zeroed Renderer: RENDER_LAYERS_ALL). */
void renderer_set_window_layers(Renderer *r, Uint32 layers);
/* Which interface layers a CAPTURED frame takes, besides the scene (the
 * default: RENDER_LAYERS_NONE, the world alone). */
void renderer_set_capture_layers(Renderer *r, Uint32 layers);
Uint32 renderer_capture_layers(const Renderer *r);

/* A set of layers from a word, for a command line or an environment
 * variable: "none" (the world alone), "show", "ui", "all". False (and
 * '*layers' untouched) for any other word or NULL. Pure. */
bool render_layers_parse(const char *word, Uint32 *layers);

/* The layer and the kind of run number 'run' (0 .. renderer_stats().runs - 1),
 * for a test; the scene and PLAIN for a run that is not there. */
RenderLayer renderer_run_layer(const Renderer *r, Uint32 run);
RenderKind  renderer_run_kind(const Renderer *r, Uint32 run);
/* How many vertices the batch holds in 'layer' so far. */
Uint32 renderer_layer_vertices(const Renderer *r, RenderLayer layer);

/* A filled rectangle with ROUND corners of 'radius' (cut to half the
 * smaller side), given by its centre and full size: 42 vertices, its
 * corners' rims one pixel wide in any layer. A radius of 0 or less draws a
 * plain renderer_rect. Its runs are of the CORNER kind; the kind in force
 * is put back afterwards. */
void renderer_round_rect(Renderer *r, Vec2 center, float w, float h, float radius, Color color);
/* A line from a to b, 'thickness' wide, with ROUND ends (a "capsule": the
 * ends are half discs of the line's own width, so strokes that meet at a
 * corner join smoothly whatever the angle). 18 vertices, of the CORNER
 * kind, its rim one pixel wide in any layer. a == b draws a round dot.
 * The kind in force is put back afterwards. */
void renderer_capsule(Renderer *r, Vec2 a, Vec2 b, float thickness, Color color);

/* How many vertices a round rectangle is, and the vertices themselves: the
 * place and the texture coordinate of each, in drawing order, written into
 * the caller's two arrays (render/renderer_patch.h rewrites a round
 * rectangle already in the batch with them). Pure. */
enum { RENDERER_ROUND_RECT_VERTICES = 42 };
void renderer_round_rect_points(Vec2 center, float w, float h, float radius, Vec2 pos[RENDERER_ROUND_RECT_VERTICES],
                                Vec2 uv[RENDERER_ROUND_RECT_VERTICES]);

/* ---- The renderer's own use (not for a game) ------------------------------- */

/* Makes / releases the two pipelines above (renderer_init, renderer_shutdown).
 * init is true even when they could not be made (logged): the interface's
 * layers are then not drawn, and other kinds are drawn plain. */
bool renderer_layer_init(Renderer *r);
void renderer_layer_shutdown(Renderer *r);
/* Draws, into the open render 'pass', every run whose layer is in 'layer_bits'
 * (bits 1u << RenderLayer, the scene's included). 'overlay' true: with the
 * interface's pipeline (the pass draws into the window's format, no MSAA);
 * false: with the scene's pipelines. 'viewport' is where the picture lies
 * in the pass's target of 'target_w' x 'target_h' pixels: a clipped run's
 * box is turned into that target's pixels (a scissor), and the scissor is
 * put back to the whole target after it. */
void renderer_draw_runs(Renderer *r, SDL_GPURenderPass *pass, Uint32 layer_bits, bool overlay, const SDL_GPUViewport *viewport,
                        Uint32 target_w, Uint32 target_h);
/* One render pass over 'target' ('target_w' x 'target_h' pixels, kept as it
 * is) inside 'viewport', drawing the interface layers in 'layers'. No pass
 * at all when no run is in them. */
void renderer_draw_overlay(Renderer *r, SDL_GPUTexture *target, const SDL_GPUViewport *viewport, Uint32 target_w, Uint32 target_h,
                           Uint32 layers);
/* The end of a captured frame (render/renderer_capture.c): the picture and
 * the capture's layers into the capture texture, its download, the submit. */
void renderer_capture_record(Renderer *r);
/* Its last step alone: the capture texture's download and the submit with
 * the fence. A hidden run that drew the frame into the capture calls it. */
void renderer_capture_download(Renderer *r);
/* An offscreen renderer's picture for this frame (render/renderer_capture.c):
 * the capture texture when there is one, else its own texture of the
 * window's size in pixels (made, or made again, here). Its size in
 * '*width' x '*height'. NULL (logged) when the texture could not be made:
 * the frame is then not drawn. */
SDL_GPUTexture *renderer_offscreen_target(Renderer *r, Uint32 *width, Uint32 *height);
/* Letterboxing (render/renderer.c): where the game's 16:9 picture lies in a
 * target of 'sw' x 'sh' pixels, as large as fits and centred. The window's
 * frame and a capture of another size both ask it. */
SDL_GPUViewport renderer_letterbox(Uint32 sw, Uint32 sh);
