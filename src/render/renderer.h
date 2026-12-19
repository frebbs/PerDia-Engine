/* =============================================================================
 * render/renderer.h: a simple 2D shape batcher on top of SDL_GPU
 *
 * How it works, in short:
 *   1. renderer_begin_frame() gives us a block of memory to write vertices into.
 *   2. Game code calls renderer_triangle() / renderer_rect() many times. Each
 *      call just appends vertices to that memory; nothing is drawn yet.
 *   3. renderer_end_frame() sends ALL the vertices to the GPU and draws them
 *      with ONE draw call.
 * Collecting everything into one big draw is called BATCHING. GPUs are very
 * fast at drawing lots of triangles at once and slow at many small requests.
 *
 * Coordinates are in logical game units (see core/config.h), with (0,0) at
 * the TOP-LEFT and y growing DOWNWARDS, like most 2D games.
 *
 * Shapes go into an HDR texture first and the PostFx module (postfx.h)
 * turns that into the final, bloomed image in the window.
 *
 * SPRITES (images) go through the same batch. Every vertex carries texture
 * coordinates (u, v), and flat shapes simply sample a 1x1 WHITE texture, so
 * "texture colour x vertex colour" gives the plain vertex colour. Because a
 * draw call can only use one texture, the batch is split into DRAW RUNS: a
 * new run starts whenever the texture changes. Shapes and sprites therefore
 * stay in exactly the order they were submitted.
 *
 * In a benchmark run (core/bench.h) the frame is submitted with a fence
 * and timed (RendererTiming, render/renderer_timing.c); other passes
 * report how full their own buffers were (renderer_report_pass).
 *
 * Who uses it: every game, through the App. The App owns ONE Renderer
 * (embedded in it), calls renderer_init once, begins and ends every frame,
 * and calls renderer_shutdown before destroying the GPU device. A game only
 * BORROWS the 'Renderer *' it is handed in its draw functions, for the
 * length of that call: it never keeps the pointer. Nothing is malloc'd per
 * frame: the batch is a fixed GPU buffer mapped once a frame.
 *
 * Example (the frame from core/app.c, a shape from sample/game/world_draw.c):
 *     if (!renderer_begin_frame(&app->renderer)) return;   // skip this frame
 *     game_draw(&app->renderer, ...);                       // the game appends shapes:
 *     renderer_glow(r, pos, half * 0.9f, color_with_alpha(POD_COLOR, 0.35f * pulse));
 *     renderer_sprite(r, tex, pos, tune.pod_size, tune.pod_size, 0.0f, (Color){ 1.0f, 1.0f, 1.0f, 1.0f });
 *     renderer_end_frame(&app->renderer);                   // one upload, the draw runs, bloom
 * ============================================================================= */
#pragma once

#include <stdbool.h>
#include <SDL3/SDL.h>
#include "core/math.h"
#include "render/postfx.h"
#include "render/texture.h"

/* An RGBA colour (a = opacity, 0..1). We draw into an HDR texture, so r, g
 * and b MAY go above 1.0: "brighter than white" values glow more strongly
 * in the bloom and fade towards white in the tone mapping. */
typedef struct Color {
    float r, g, b, a;
} Color;

/* Returns 'c' with r, g and b multiplied by 'k' (opacity unchanged).
 * k > 1 makes an HDR "hot" colour for bloom. */
static inline Color color_scale(Color c, float k)
{
    c.r *= k;
    c.g *= k;
    c.b *= k;
    return c;
}

/* One vertex as the GPU sees it: a position, a texture coordinate and a
 * colour. The layout must match the inputs declared in
 * assets/shaders/shape.vert, and the pipeline description in renderer.c
 * tells the GPU where each field sits. (u, v) run from (0, 0) at the
 * image's top-left corner to (1, 1) at its bottom-right. */
typedef struct Vertex {
    float x, y;
    float u, v;
    float r, g, b, a;
} Vertex;

/* Maximum vertices per frame: 3 per triangle, so about 21,000 triangles.
 * The GPU buffers are this size: 65536 * 32 bytes = 2 MiB. */
enum { RENDERER_MAX_VERTICES = 65536 };

/* Maximum texture changes per frame (see "draw runs" above). */
enum { RENDERER_MAX_RUNS = 1024 };   /* M12: up from 256 (glows and soft particles add texture switches); 1024 x 32 bytes = 32 KB */

/* A stretch of the vertex batch that uses one texture: one draw call. */
typedef struct DrawRun {
    SDL_GPUTexture *texture;   /* BORROWED: owned by whoever loaded it */
    Uint32          first;     /* index of its first vertex */
    bool            flow;      /* M12: drawn with the flow shader (the nebula), not the shape one */
    float           params[4]; /* M12: its uniforms (time, drift, breathe, unused) */
    Uint8           layer;     /* which layer of the frame it belongs to: a RenderLayer (render/layer.h); 0 = the scene */
    Uint8           kind;      /* how its pixels are made: a RenderKind (render/layer.h); 0 = texture x colour */
    Uint8           clip;      /* the box it is cut to: a number into the frame's clips (render/layer.h); 0 = none */
} DrawRun;

/* The most CLIPS one frame holds (render/layer.h: renderer_set_clip), the
 * number 0 (no clip) included: a scrolled panel takes one. */
enum { RENDERER_MAX_CLIPS = 64 };

/* A box the runs drawn while it is in force are CUT to (render/layer.h:
 * renderer_set_clip), in the picture's units as the vertices are (the
 * scale and offset in force when it was set are applied), with a soft FADE
 * 'fade_top' / 'fade_bottom' units deep inside its top and bottom edges
 * (0: a hard cut there). 'on' false: it cuts nothing (a placeholder a
 * caller writes over once it knows the box). A plain value. */
typedef struct RenderClip {
    float x, y, w, h;
    float fade_top, fade_bottom;
    bool  on;
    bool  spare[3];   /* always false */
} RenderClip;

/* Drawing options for accessibility. All false = the normal look, which is
 * also what a zeroed Renderer gets. */
typedef struct RenderStyle {
    bool reduce_flashing;   /* no strobing blinks, softer white-hot hit flashes and explosion glows */
    bool colour_aid;        /* danger told apart by SHAPE and brightness, not by hue alone */
    bool hud_large;         /* the in-game HUD drawn 25% bigger */
} RenderStyle;

/* The benchmark's GPU timing (render/renderer_timing.c; read by core/bench.c).
 * Off (all zero but wait_ms) unless renderer_timing_start ran, which only a benchmark
 * run does: then each frame is submitted with a FENCE, a flag the GPU raises
 * when it has finished that frame's commands. SDL3's GPU API has no
 * timestamp queries, so a fence is the only clock the GPU gives: it says
 * WHEN the work was done, as seen by the CPU when it asks. */
enum {
    RENDERER_TIMING_FENCES = 4,   /* frames whose fence is still held (SDL keeps at most 3 in flight) */
    RENDERER_OFFSCREEN_IN_FLIGHT = 2,   /* frames an offscreen renderer lets the GPU be behind (Renderer.offscreen_fences) */
};
typedef struct RendererTiming {
    bool          on;            /* fences and timings are taken (a benchmark run) */
    bool          serial;        /* PERDIA_BENCH_GPU: wait for each frame's GPU work before going on */
    SDL_GPUFence *fences[RENDERER_TIMING_FENCES];   /* OWNED: unfinished frames' fences, oldest first */
    int           fence_count;
    double        wait_ms;       /* this frame: time spent waiting for a swapchain image (measured in every run) */
    double        gpu_ms;        /* this frame, serial only: submit to done (-1: not measured) */
    bool          gpu_behind;    /* this frame was ready while the GPU was still on an earlier one */
    Uint32        skip;          /* PERDIA_BENCH_SKIP: the RENDERER_SKIP_* parts a benchmark leaves out (0: none) */
} RendererTiming;

/* Parts of a frame a benchmark can leave out to see what each costs
 * (PERDIA_BENCH_SKIP, core/bench.h; bits of RendererTiming.skip). The lit
 * depth pass reads them in depth3_end; nothing else does, and a normal run
 * never sets them. */
enum {
    RENDERER_SKIP_SHADOW  = 1u << 0,   /* "shadow":  the shadow maps are cleared, nothing drawn into them */
    RENDERER_SKIP_MESHES  = 1u << 1,   /* "meshes":  no retained mesh copies */
    RENDERER_SKIP_TERRAIN = 1u << 2,   /* "terrain": no GPU ground */
    RENDERER_SKIP_STREAM  = 1u << 3,   /* "stream":  no streamed vertices */
    RENDERER_SKIP_CULL    = 1u << 4,   /* "cull":    culling off (everything drawn in every pass) */
    RENDERER_SKIP_DEPTH   = 1u << 5,   /* "depth":   no depth pass at all (its picture is not drawn) */
    RENDERER_SKIP_BLOOM   = 1u << 6,   /* "bloom":   no bloom (core/bench.c turns GLOW off) */
    RENDERER_SKIP_LAMP_CACHE = 1u << 7,   /* "lampcache": every lamp's shadow tiles drawn every frame (none kept) */
};

/* What a 3D pass's culling kept this frame (renderer_report_cull), for the
 * benchmark: mesh copies and ground blocks there were, and how many were
 * drawn in the main pass and into the shadow maps (all maps added up). */
typedef struct RendererCull {
    Uint32 instances, instances_main, instances_shadow;
    Uint32 blocks, blocks_main, blocks_shadow;
} RendererCull;

/* The renderer itself: the GPU objects it owns, the frame's batch and the
 * drawing options. The App embeds one; read its fields only through the
 * functions below (a game's own GPU pass uses renderer_gpu and friends). It
 * is big (the run list alone is 32 KB), so a test keeps one 'static'. */
typedef struct Renderer {
    /* BORROWED pointers: the App owns the device and window. The renderer
     * uses them but must never destroy them. */
    SDL_GPUDevice *gpu;
    SDL_Window    *window;

    /* OWNED GPU objects: the renderer creates these and must release them. */
    SDL_GPUGraphicsPipeline *pipeline;        /* shaders + how to draw       */
    SDL_GPUGraphicsPipeline *flow_pipeline;   /* M12: the same, with flow.frag (the nebula in flux); NULL = fall back to 'pipeline' */
    SDL_GPUGraphicsPipeline *kind_pipeline;   /* the same, with ui.frag: runs of another RenderKind in the scene; NULL = drawn plain */
    SDL_GPUGraphicsPipeline *ui_pipeline;     /* ui.frag into the window itself: the interface's layers (render/layer.h); NULL = they are not drawn */
    SDL_GPUGraphicsPipeline *own_glow_pipeline;   /* shape.frag, replacing, alpha 0: RENDER_KIND_OWN_GLOW runs in the scene; NULL = drawn plain */
    SDL_GPUBuffer           *vertex_buffer;   /* GPU memory the draw reads   */
    SDL_GPUTransferBuffer   *transfer_buffer; /* CPU-writable staging memory */
    SDL_GPUSampler          *sampler;         /* how textures are filtered    */
    Texture                  white;           /* 1x1 white pixel, for shapes  */
    Texture                  font_atlas[2];   /* the real font's two faces (render/sdffont.h: sdffont_draw), made the first time they are asked for */
    Uint8                    font_state;      /* 0: not asked for yet; 1: made; 2: could not be made (not tried again) */

    /* OWNED and EMBEDDED (not a pointer): the struct itself lives inside
     * Renderer, so there's nothing to malloc or free for it, only the GPU
     * objects it creates (released by postfx_shutdown). */
    PostFx postfx;

    /* Per-frame state, only valid between begin_frame and end_frame. */
    SDL_GPUCommandBuffer *cmd;
    Vertex               *vertices;      /* points INTO the mapped transfer buffer */
    Uint32                vertex_count;
    bool                  overflow_warned;
    DrawRun               runs[RENDERER_MAX_RUNS];
    Uint32                run_count;
    bool                  runs_warned;
    Vec2                  offset;        /* added to every vertex (screen shake); reset each frame */
    /* The ATLAS MODE (renderer_set_atlas): while 'shape_texture' is set,
     * flat shapes sample its white spot at (shape_u, shape_v) instead of the
     * 1x1 white texture, so they share draw runs with pictures from the same
     * atlas. NULL: the white texture, as usual. Reset each frame. */
    SDL_GPUTexture       *shape_texture;
    float                 shape_u, shape_v;
    /* The SCALE in force (renderer_set_scale, renderer_push_scale): a point p
     * drawn comes out at p * scale + scale_shift (then the offset is added).
     * Kept as a factor and a shift, not a centre, so two scales compose into
     * one of the same form. Reset each frame. */
    float                 scale;         /* 1 = as drawn */
    Vec2                  scale_shift;
    /* The LAYER and KIND in force (render/layer.h: renderer_set_layer,
     * renderer_set_kind): what is drawn now goes into runs marked with them.
     * Reset each frame to the scene and the plain kind. */
    Uint8                 layer, kind;
    /* The CLIPS (render/layer.h: renderer_set_clip): the number in force,
     * how many of the table are used this frame (number 0, no clip, is
     * never written), and the table. Reset each frame to none. */
    Uint8                 clip, clip_count;
    RenderClip            clips[RENDERER_MAX_CLIPS];
    /* Which interface layers are left out of the window, and which a
     * captured frame takes (bits 1u << RenderLayer). Kept across frames;
     * zero is the default: the window shows every layer, a capture the
     * scene alone. */
    Uint32                layers_hidden, capture_layers;

    /* Accessibility (M10 stage 5): options that change HOW things are drawn.
     * The App copies them in from the settings (app_apply_settings); the
     * drawing code reads them, so the game rules never know about them. */
    RenderStyle           style;

    /* Vertices refused since renderer_begin_frame because the batch or the
     * run list was full (renderer_stats). */
    Uint32                dropped_vertices;

    /* M11 render setting: true = draw the scene at most 1920x1080 and let
     * the final pass scale it up to the window (cheaper on big screens);
     * false = draw at the window's full resolution (sharpest, up to 4K). */
    bool                  cap_1080;
    Uint32                scene_width;   /* M12: pixels across the last frame's scene (> 1920: 4K art pays off) */

    /* Frame capture (core/snap.h: a PERDIA_SNAP run's stills and recordings):
     * a second copy of every finished frame, at exactly 1920x1080 whatever
     * the window size, read back from the GPU. The texture and the buffer
     * are both set or both NULL (NULL unless renderer_capture_enable
     * succeeded). OWNED: released by renderer_shutdown. */
    SDL_GPUTextureFormat   output_format;     /* the window's pixel format (the capture texture's too) */
    Uint32                 capture_width, capture_height;   /* the captured picture's size in pixels (0, 0: 1920 x 1080; renderer_capture_set_size) */
    SDL_GPUTexture        *capture_texture;   /* the composite pass draws the frame here too */
    SDL_GPUTransferBuffer *capture_buffer;    /* DOWNLOAD buffer the GPU copies that texture into */
    SDL_GPUFence          *capture_fence;     /* the last frame's "download finished" signal */

    /* The OFFSCREEN mode (renderer_init_offscreen: a hidden run, core/host.h):
     * no swapchain; each frame is drawn into the capture texture when there
     * is one, else into 'offscreen_texture', the window's size in pixels
     * (made on the first frame, made again when that size changes). OWNED:
     * released by renderer_shutdown. */
    bool                   offscreen;
    SDL_GPUTexture        *offscreen_texture;
    Uint32                 offscreen_width, offscreen_height;
    /* With no swapchain nothing holds the CPU back: it could submit frames
     * far faster than the GPU runs them, and every frame waiting on the GPU
     * keeps its memory (the transfer buffers SDL cycles behind each upload),
     * until the card is full. So an offscreen renderer keeps the fences of
     * its last RENDERER_OFFSCREEN_IN_FLIGHT frames and waits for the oldest
     * before it submits another (renderer_timing.c). OWNED, oldest first;
     * released by renderer_timing_stop (renderer_shutdown calls it). */
    SDL_GPUFence          *offscreen_fences[RENDERER_OFFSCREEN_IN_FLIGHT];
    int                    offscreen_in_flight;

    /* The COLLECTING mode (renderer_begin_collect, at the end of this file):
     * a renderer for tests that has no window and no GPU and writes its
     * vertices into the caller's array. Both are zero in a normal renderer. */
    bool                   collecting;        /* true: 'vertices' is the caller's array, and no GPU call is ever made */
    Uint32                 vertex_capacity;   /* how many vertices that array holds; 0 = the normal limit, RENDERER_MAX_VERTICES */

    /* What other passes reported this frame (renderer_report_pass; reset by
     * renderer_begin_frame): the fullest one's vertices and capacity, and
     * the vertices every pass refused, summed. */
    Uint32                 pass_vertices, pass_capacity, pass_dropped;
    Uint32                 pass_instances;    /* renderer_report_pass_counts: mesh instances, summed over the frame's passes */
    Uint32                 pass_lights, pass_lights_dropped;   /* renderer_report_lights: the most shaded, the left out summed */
    RendererCull           cull;              /* what culling passes kept (renderer_report_cull), summed; reset likewise */
    RendererTiming         timing;            /* the benchmark's (above); zero otherwise */
} Renderer;

/* Zeroes '*r' and creates its GPU objects (the post-processing, the shape
 * and flow pipelines, the vertex buffers, the sampler, the white texture)
 * for drawing into 'window'. 'gpu' and 'window' are BORROWED: they must
 * outlive the renderer. False if anything could not be made; what was made
 * is already released then. */
bool renderer_init(Renderer *r, SDL_GPUDevice *gpu, SDL_Window *window);
/* The format of an offscreen renderer's picture: 8 bits a channel in the
 * order a Vulkan window's swapchain usually has, so a capture reads it as
 * "bgra" (renderer_capture_format). */
#define RENDERER_OFFSCREEN_FORMAT SDL_GPU_TEXTUREFORMAT_B8G8R8A8_UNORM
/* The same for a HIDDEN RUN (core/host.h): 'window' was never claimed by
 * 'gpu', so there is no swapchain; renderer_end_frame draws the finished
 * picture into a texture instead (the capture's, when renderer_capture_enable
 * made one, which a snapshot or a recording then reads; else one of the
 * window's size in pixels), waits for no display and presents nothing.
 * Everything else is as renderer_init. 'window' may be NULL (the picture is
 * then 1920 x 1080). */
bool renderer_init_offscreen(Renderer *r, SDL_GPUDevice *gpu, SDL_Window *window);
/* Releases every GPU object the renderer owns (the capture ones too). Safe
 * on a half-made renderer; call it before the device is destroyed. For a
 * collecting renderer it only lets go of the caller's buffer. */
void renderer_shutdown(Renderer *r);

/* Starts a frame: acquires its command buffer and maps the vertex batch,
 * which is then empty, with offset 0, scale 1 and no atlas. Returns false
 * if the frame can't be started; then skip drawing and don't call
 * end_frame. */
bool renderer_begin_frame(Renderer *r);
/* Ends the frame: uploads the batch, waits for the window's next image
 * (vsync paces the game here), draws the runs into the HDR scene, applies
 * the bloom and tone mapping and presents. Nothing for a collecting
 * renderer: its vertices stay readable. */
void renderer_end_frame(Renderer *r);

/* A GAME'S OWN GPU PASS (render3d/depth3d.h is one) records its work on the
 * frame's command buffer between renderer_begin_frame and renderer_end_frame,
 * before the renderer records its own pass at the end of the frame. These
 * four hand it what it needs without reading the Renderer's fields: */
/* The GPU device (BORROWED: the App's). NULL for a collecting renderer. */
SDL_GPUDevice *renderer_gpu(const Renderer *r);
/* The frame's command buffer (BORROWED: valid until renderer_end_frame).
 * NULL outside a frame and for a collecting renderer: then record nothing. */
SDL_GPUCommandBuffer *renderer_frame_commands(const Renderer *r);
/* Pixels across the scene as the renderer drew it last frame (the window's
 * size, or at most 1920 with the 1080p setting); 0 before the first frame. A
 * pass whose picture covers the scene makes it this wide, pixel for pixel. */
Uint32 renderer_scene_width(const Renderer *r);
/* True for a collecting renderer (renderer_begin_collect: tests, no GPU). */
bool renderer_is_collecting(const Renderer *r);

/* How full the frame's batch is, counted since renderer_begin_frame: ask
 * after drawing. The batch holds RENDERER_MAX_VERTICES vertices in at most
 * RENDERER_MAX_RUNS runs; a shape that does not fit is NOT drawn (the
 * first time, a line in the log says so) and its vertices are counted in
 * 'dropped'. A 3D scene of many outlined tiles is the usual way to get
 * there (a line is 6 vertices, a glow 72), and the shapes lost are the
 * ones drawn last: the nearest. A game can watch 'dropped' in a Debug
 * build, or draw less when 'vertices' comes close to the limit. */
typedef struct RendererStats {
    Uint32 vertices;   /* in the batch so far */
    Uint32 runs;       /* draw calls so far */
    Uint32 dropped;    /* vertices refused so far: should stay 0 */
    /* Another pass's vertices, as it reported them (renderer_report_pass):
     * the fullest pass of the frame, its capacity, and what all refused. */
    Uint32 pass_vertices, pass_capacity, pass_dropped;
    /* The mesh instances those passes drew, summed (renderer_report_pass_counts;
     * 0 when no pass reported them). */
    Uint32 pass_instances;
    /* Its lights (renderer_report_lights): the most shaded in one pass, and those left out, summed. */
    Uint32 pass_lights, pass_lights_dropped;
    RendererCull cull;   /* what the passes' culling kept (renderer_report_cull), added up */
} RendererStats;
/* The counts above for this frame so far, returned BY VALUE (a copy). */
RendererStats renderer_stats(const Renderer *r);

/* A pass with a vertex buffer of its own (the lit depth pass,
 * render3d/depth3d.h, calls it from depth3_end) tells the renderer how full
 * it was this frame, so the benchmark can report it without the core part
 * knowing that pass. Several passes in one frame: the fullest is kept and
 * the refused vertices are added up. Safe with r == NULL (does nothing).
 * Example (from src/render3d/depth3d.c):
 *     renderer_report_pass(r, d->count, d->capacity, d->dropped); */
void renderer_report_pass(Renderer *r, Uint32 used, Uint32 capacity, Uint32 dropped);
/* The same pass's mesh instances this frame, added to the frame's sum
 * (RendererStats.pass_instances) for the performance overlay
 * (ui/perf_overlay.h); its lights come through renderer_report_lights.
 * Safe with r == NULL. Example (from src/render3d/depth3d.c):
 *     renderer_report_pass_counts(r, d->instance_count); */
void renderer_report_pass_counts(Renderer *r, Uint32 instances);

/* A 3D pass that culls (render3d/depth3d_cull.h) adds what it kept this
 * frame, for the benchmark. Safe with r == NULL. 'c' is read (copied).
 * Example (from src/render3d/depth3d.c):
 *     renderer_report_cull(r, &d->cull.counts); */
void renderer_report_cull(Renderer *r, const RendererCull *c);

/* The same for a pass's LIGHTS: how many it shaded and how many it had to
 * leave out (render3d/depth3d_lights.h). Safe with r == NULL.
 * Example (from src/render3d/depth3d.c):
 *     renderer_report_lights(r, d->lights_shaded, d->lights_dropped); */
void renderer_report_lights(Renderer *r, Uint32 shaded, Uint32 dropped);

/* The benchmark's GPU timing (RendererTiming above; core/bench.c calls
 * these). start: from now on each frame is fenced; 'serial' also waits for
 * the fence right after the submit, so the frame's GPU time is measured on
 * its own (and the CPU and GPU no longer overlap: frames get slower). stop:
 * releases the fences still held, an offscreen renderer's too
 * (renderer_shutdown calls it). Both do nothing for a collecting renderer.
 * Normal and snapshot runs never call start; with a window they submit
 * exactly as before, offscreen they keep a fence a frame
 * (Renderer.offscreen_fences).
 * Example (from src/core/bench.c):
 *     renderer_timing_start(&app->renderer, bench_gpu_serial()); */
void renderer_timing_start(Renderer *r, bool serial);
void renderer_timing_stop(Renderer *r);
/* The two calls renderer.c makes into renderer_timing.c each frame: polling
 * the earlier frames' fences (from renderer_end_frame, once the CPU has the
 * frame ready, before it waits for a swapchain image), and the submit
 * (from renderer_end_frame: a plain SDL_SubmitGPUCommandBuffer unless the
 * timing is on). Not for a game. */
void renderer_timing_poll(Renderer *r);
void renderer_timing_submit(Renderer *r);

/* Frame capture (driven by core/snap.c). After renderer_capture_enable, every
 * end_frame also draws the frame into a texture of the capture's size (1920
 * x 1080 unless renderer_capture_set_size said another; the scene is drawn
 * at the size the game's picture has in it, whatever the window) and asks
 * the GPU to copy it back. renderer_capture_map waits for that copy and
 * returns the pixels: width * height * 4 bytes (renderer_capture_size) in
 * the window's format (see renderer_capture_format), or
 * NULL if there is no frame. The pointer is BORROWED and only valid until
 * renderer_capture_unmap, which must follow every non-NULL map.
 * renderer_capture_enable returns false if the window's format is not 8 bits
 * a channel or the GPU objects could not be made (no capture then: nothing
 * is kept of a half-made pair, and frames are drawn as without it). A
 * second call after a success makes nothing and returns true. */
bool        renderer_capture_enable(Renderer *r);
/* The captured picture's size in pixels, for a capture not yet switched on
 * (after renderer_capture_enable it does nothing and returns false: the
 * texture is made). The game's 16:9 picture is fitted into it as into a
 * window of that size (bars where the shape differs), and the scene is
 * drawn with exactly that many pixels: so a capture of 1280 x 720 shows the
 * small words as a 1280 x 720 window does. Each side is held to
 * RENDERER_CAPTURE_MIN .. RENDERER_CAPTURE_MAX; 0, 0 puts back 1920 x 1080. */
enum { RENDERER_CAPTURE_MIN = 64, RENDERER_CAPTURE_MAX = 7680 };
bool        renderer_capture_set_size(Renderer *r, Uint32 width, Uint32 height);
/* The captured picture's size (out: '*width', '*height', either may be
 * NULL): what renderer_capture_set_size said, or 1920 x 1080. */
void        renderer_capture_size(const Renderer *r, Uint32 *width, Uint32 *height);
const void *renderer_capture_map(Renderer *r);
void        renderer_capture_unmap(Renderer *r);
/* The byte order of the captured pixels as ffmpeg names it ("bgra" or
 * "rgba"), or NULL if the window's format has no 8-bit-per-channel layout. */
const char *renderer_capture_format(const Renderer *r);

/* Where a point of the WINDOW (as the mouse reports it: window units from
 * its top-left corner) is in the game's 1920 x 1080 picture. The picture is
 * scaled to fit the window with black bars where the shapes differ, so
 * this undoes that; a point over a bar comes out below 0 or beyond the size. */
Vec2 renderer_window_to_game(const Renderer *r, float window_x, float window_y);

/* THE PICTURE'S OPTIONS, as a person's settings choose them (the App's
 * from its save, a host's from core/host_settings.h). Both last across
 * frames until changed. Bloom: the glow round bright things
 * (render/postfx.h), on in a new renderer. Cap 1080: the scene drawn at
 * most 1920 x 1080 and scaled up to a bigger window (cheaper on a big
 * screen), or (false, a new renderer's) at the window's own pixels. */
void renderer_set_bloom(Renderer *r, bool on);
void renderer_set_cap_1080(Renderer *r, bool on);

/* THE PICTURE'S LOOK (PostLook in render/postfx.h): how much glows and how
 * far, the exposure and the tone map. A game's or a host's own choice (not
 * a person's setting): set once, or whenever the world shown changes.
 * 'look' is copied, its numbers kept within range; it lasts until changed.
 * renderer_look gives the one in force (postfx_look_default in a new renderer). */
void renderer_set_look(Renderer *r, const PostLook *look);
PostLook renderer_look(const Renderer *r);

/* Shifts everything drawn AFTER this call by 'offset' logical units, until
 * changed again or the frame ends. Used for screen shake: the game world is
 * drawn shaken, then the offset is set back to zero for the HUD. */
void renderer_set_offset(Renderer *r, Vec2 offset);

/* Draws everything AFTER this call scaled by 'scale' around 'center', until
 * renderer_reset_scale (or the frame ends). It REPLACES whatever scale was
 * in force, a camera's zoom included: render/camera.h's camera_begin sets
 * the zoom this way, and camera_end resets it.
 * (A "transform": every vertex v becomes center + (v - center) * scale.) */
void renderer_set_scale(Renderer *r, Vec2 center, float scale);
void renderer_reset_scale(Renderer *r);

/* A saved scale (renderer_push_scale hands one back): a point p comes out
 * at p * scale + shift. A plain value: copy it, keep it on the stack. */
typedef struct RendererScale {
    Vec2  shift;
    float scale;
} RendererScale;

/* Scales everything drawn AFTER this call by 'scale' around 'center'
 * WITHIN the scale already in force, and returns that earlier scale so
 * renderer_pop_scale can put it back. Used to draw an object at
 * WORLD_SCALE around its own position (its outline, line widths and
 * sprite all shrink together, so the drawing code keeps its design-size
 * numbers) inside a camera's zoom, which then still applies: 'center' is
 * in the units being drawn (world units inside a camera). Pushes nest: a
 * push inside a push multiplies the two. Pair every push with one pop, in
 * reverse order, like brackets.
 * Example (from src/render/particle.c):
 *     const RendererScale before = renderer_push_scale(r, pos, WORLD_SCALE);
 *     draw_particle(r, p, i, pos, c, t, fade, dot);
 *     renderer_pop_scale(r, before);
 */
RendererScale renderer_push_scale(Renderer *r, Vec2 center, float scale);
/* Puts back the scale that a renderer_push_scale returned. */
void renderer_pop_scale(Renderer *r, RendererScale before);

/* One flat-coloured triangle through the points a, b, c (logical units). */
void renderer_triangle(Renderer *r, Vec2 a, Vec2 b, Vec2 c, Color color);
/* The same triangle with a texture coordinate of the caller's at each
 * corner ('ta', 'tb', 'tc'), drawn like a flat shape (no picture). The
 * coordinates only matter to a run of a kind that reads them
 * (render/layer.h: renderer_round_rect's corners, set with renderer_set_kind
 * round the call); a plain run in the scene ignores them. */
void renderer_triangle_uv(Renderer *r, Vec2 a, Vec2 b, Vec2 c, Vec2 ta, Vec2 tb, Vec2 tc, Color color);
/* A soft round glow: bright 'color' in the centre fading to fully
 * transparent at 'radius'. Made of a "fan" of thin triangles around the
 * centre; the GPU blends the colour smoothly from each vertex to the next. */
void renderer_glow(Renderer *r, Vec2 center, float radius, Color color);
/* Axis-aligned rectangle given by its CENTRE and full width and height. */
void renderer_rect(Renderer *r, Vec2 center, float w, float h, Color color);
/* A rectangle from its top-left to its bottom-right corner with a colour
 * PER CORNER (in the order top-left, top-right, bottom-right, bottom-left),
 * blended smoothly between them. Used for the Abyss Lantern's darkness: a
 * grid of these, each corner as dark as that spot is far from a light. */
void renderer_rect_gradient(Renderer *r, Vec2 top_left, Vec2 bottom_right, const Color corners[4]);
/* A straight line from a to b, 'thickness' units wide, with square ends
 * that extend half the thickness past each end, so corners join up neatly.
 * In an interface layer (render/layer.h) its edges are smoothed by a rim one
 * pixel wide; the rectangle pushed is then RENDERER_EDGE_PAD wider all round. */
void renderer_line(Renderer *r, Vec2 a, Vec2 b, float thickness, Color color);

/* M12: like renderer_sprite (no rotation), but drawn through the flow
 * shader: the image's content drifts and curls by up to 'drift' texture
 * units and its patches brighten/dim by 'breathe', evolving with 'time'
 * (seconds). Used for the nebula. Each call is its own draw run. 'tex' is
 * BORROWED for the frame; nothing is drawn if it is NULL or not loaded. */
void renderer_flow_sprite(Renderer *r, const Texture *tex, Vec2 center, float w, float h,
                          Color tint, float time, float drift, float breathe);

/* Draws a whole texture as a rectangle: centred on 'center', 'w' x 'h'
 * logical units, rotated by 'angle' radians (clockwise on screen, since +y
 * is down). Each texel is multiplied by 'tint', which may be HDR (> 1) to
 * make a sprite glow, or have a < 1 to fade it out. 'tex' is BORROWED: it
 * must stay alive until renderer_end_frame. Does nothing if 'tex' is NULL
 * or isn't loaded, so callers should check and draw a fallback. */
void renderer_sprite(Renderer *r, const Texture *tex, Vec2 center, float w, float h,
                     float angle, Color tint);

/* Draws only the part of 'tex' from (u0, v0) to
 * (u1, v1) (each 0..1, the texture's own coordinates), stretched over a
 * 'w' x 'h' rectangle. This is how one cell of a video atlas is shown.
 * Does nothing if 'tex' is NULL or not loaded. */
void renderer_sprite_region(Renderer *r, const Texture *tex, Vec2 center, float w, float h,
                            float u0, float v0, float u1, float v1, Color tint);

/* A TEXTURED TRIANGLE: the part of 'tex' between the texture coordinates
 * 'ta', 'tb', 'tc' (each 0..1) stretched over the screen triangle a, b, c,
 * times 'tint'. The mapping is "affine" (straight across the triangle on
 * the screen, without correcting for depth), which looks right for small
 * triangles: a 3D game draws its surfaces as many of them. Does nothing if
 * 'tex' is not loaded: callers draw a fallback. */
void renderer_textured_triangle(Renderer *r, const Texture *tex, Vec2 a, Vec2 b, Vec2 c,
                                Vec2 ta, Vec2 tb, Vec2 tc, Color tint);

/* THE ATLAS MODE (pictures on 3D surfaces: deprecated for 3D games (engine 0.32): draw vector shapes and meshes; a better 3D picture path may come later;
 * a 2D game may use it as before). Every texture change starts a new draw run, and a frame
 * may have at most RENDERER_MAX_RUNS of them: a 3D scene that mixes many
 * textured triangles with lines and fills, sorted by depth, would switch
 * between the picture and the white texture at every step. An ATLAS (one
 * image holding all the pictures) with a pure white area fixes that: after
 * renderer_set_atlas(r, atlas, u, v), flat shapes (triangles, rectangles,
 * lines, glows) take their colour from the atlas at (u, v), which must be
 * inside a white area big enough to stay white at small mip levels (say
 * 64 x 64 pixels; give its middle). Pictures drawn from the same atlas and
 * shapes then share one run. renderer_set_atlas(r, NULL, 0, 0), or the next
 * frame, goes back to the white texture. */
void renderer_set_atlas(Renderer *r, const Texture *atlas, float white_u, float white_v);

/* ---------------------------------------------------------------------------
 * THE COLLECTING MODE: a renderer for tests, with no window and no GPU
 *
 * A test of drawing code wants to ask "what did this call draw?": how many
 * vertices, where on the screen, with which picture. The drawing functions
 * above only append vertices to an array, so a test can hand the renderer an
 * array of its own and read it afterwards:
 *
 *     static Renderer r;                 // static: a Renderer is big (its run list)
 *     static Vertex   buffer[4096];
 *     renderer_begin_collect(&r, buffer, SDL_arraysize(buffer));
 *     my_game_draw_something(&r, ...);
 *     Uint32 count = 0;
 *     const Vertex *v = renderer_collected(&r, &count);
 *
 * OWNERSHIP: 'buffer' is BORROWED. The caller owns it and must keep it alive
 * (static, or a local that outlives every drawing call) for as long as the
 * renderer is used; the renderer allocates nothing, so there is nothing to
 * release. A collecting renderer never calls the GPU:
 *   - renderer_begin_frame empties the batch (as a real frame start does)
 *     and returns true;
 *   - renderer_end_frame does nothing: the vertices stay readable;
 *   - renderer_shutdown lets go of the buffer (nothing is freed): drawing
 *     then does nothing and renderer_collected gives NULL;
 *   - renderer_stats counts as usual, and 'dropped' counts the vertices that
 *     did not fit the caller's array.
 * The capture functions and renderer_window_to_game need a real window and
 * are not for a collecting renderer.
 *
 * It starts like the first moment of a frame: offset 0, scale 1, no atlas,
 * the normal RenderStyle. Flat shapes (triangles, lines, glows) go into runs
 * whose texture is NULL, because there is no white texture without a GPU.
 * --------------------------------------------------------------------------- */

/* Zeroes '*r' and makes it collect into 'buffer', which holds 'capacity'
 * vertices (more than RENDERER_MAX_VERTICES are not used). A shape that does
 * not fit is not drawn and is counted in renderer_stats().dropped, exactly
 * as in a real frame. With a NULL buffer or a capacity of 0 nothing is
 * collected (drawing does nothing). Call it again to start afresh. */
void renderer_begin_collect(Renderer *r, Vertex *buffer, Uint32 capacity);

/* The vertices collected so far, in drawing order, and how many through
 * '*count' (which may be NULL). The pointer is the caller's own buffer seen
 * as 'const': read, don't write. NULL and 0 if 'r' is not collecting. */
const Vertex *renderer_collected(const Renderer *r, Uint32 *count);

/* The helpers below only READ the batch ('const Renderer *'), and work on
 * any renderer whose batch is readable: a collecting one, or a real one
 * between begin_frame and end_frame. */

/* The box around 'count' vertices starting at index 'first': its top-left
 * corner in '*out_min' and its bottom-right in '*out_max' (screen y grows
 * downwards, so min.y is the TOP). A range reaching past the end of the
 * batch is cut there. False, with both set to (0, 0), if no vertex is left. */
bool renderer_vertex_bounds(const Renderer *r, Uint32 first, Uint32 count, Vec2 *out_min, Vec2 *out_max);

/* Run number 'run' (0 .. renderer_stats().runs - 1): the index of its first
 * vertex and how many vertices it holds. Both 0 for a run that is not there. */
Uint32 renderer_run_first(const Renderer *r, Uint32 run);
Uint32 renderer_run_vertices(const Renderer *r, Uint32 run);

/* True if run 'run' was drawn with 'tex'. Pass NULL to ask "flat shapes?":
 * the run used the renderer's white texture (not the atlas mode). False for
 * a run that is not there, or a 'tex' that is not loaded. */
bool renderer_run_uses(const Renderer *r, Uint32 run, const Texture *tex);

/* A TEST TEXTURE: a Texture that counts as loaded, made without a GPU. The
 * drawing functions skip a picture whose gpu_texture is NULL, and otherwise
 * only COMPARE that pointer (to split the batch into runs), so the address
 * of some static memory will do: it is never read as a texture. 'index'
 * (0 .. RENDERER_TEST_TEXTURES - 1; higher ones wrap around) picks one of a
 * few different addresses, so that two test textures start separate runs.
 * ONLY for a collecting renderer: never give one to a real renderer, to
 * texture_release or to any SDL function. Nothing to release. */
enum { RENDERER_TEST_TEXTURES = 8 };
/* Test texture number 'index', 'width' x 'height' (see above); returned BY VALUE. */
Texture renderer_test_texture(Uint32 index, int width, int height);
