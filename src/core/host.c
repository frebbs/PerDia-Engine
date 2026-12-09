/* =============================================================================
 * core/host.c: the window, the GPU and the main loop of a host (see host.h)
 *
 * Three parts:
 *   OPENING      the monitor, the window and the GPU device: the one
 *                implementation, used by the arcade App (core/app.c) too;
 *   THE HOST     init, the loop, the snapshot, the recording and the shutdown;
 * and the pure half (the input, the ticks) is in core/host_input.c.
 *
 * THE LOOP, as the App's (core/app.c):
 *   every frame:
 *     1. the events: the host's own (quit, focus), the input, the caller's;
 *     2. the real time since the last frame into the accumulator, and for
 *        each whole tick in it: the tick's input, then the caller's update;
 *     3. the draw, with 'alpha' (the part of a tick left over), between
 *        renderer_begin_frame and renderer_end_frame; not while the window
 *        is hidden or minimised (nobody would see it).
 * On the FIXED CLOCK (a recording, host.h) step 2 takes no real time: the
 * ticks due are those that bring the world to the moment of the frame about
 * to be drawn (host_fixed_ticks_before), minus those already run.
 * ============================================================================= */

#include "core/host.h"
#include "render/layer.h"   /* which interface layers a captured frame takes */

#include "core/config.h"         /* GAME_WIDTH, GAME_HEIGHT: the renderer's logical size */
#include "render/gpu_ledger.h"   /* GPU objects a frame, and the leak check at shutdown */

/* ---- Opening ------------------------------------------------------------------------- */

/* Which monitor to open on. Normally 0 ("let the desktop decide", which on
 * KDE means the monitor under the mouse). Setting the environment variable
 * PERDIA_DISPLAY picks one instead, either by number (1 = the first monitor
 * SDL lists) or by part of its name (on Wayland that's the monitor's model
 * and serial number, e.g. "H4ZM812544"). Useful for test runs that
 * shouldn't pop up on the screen you're working on. All monitors are logged
 * so you can see the names and numbers. */
SDL_DisplayID host_display_id(int number)
{
    int count = 0;
    SDL_DisplayID *displays = SDL_GetDisplays(&count);   /* a NEW array, OWNED here: freed below */
    const SDL_DisplayID id = displays != NULL && number >= 1 && number <= count ? displays[number - 1] : 0;
    SDL_free(displays);   /* safe on NULL */
    return id;
}

SDL_DisplayID host_pick_display(int number)
{
    int count = 0;
    /* SDL_GetDisplays returns a NEW array that WE own: free it with SDL_free. */
    SDL_DisplayID *displays = SDL_GetDisplays(&count);
    if (displays == NULL) {
        return 0;
    }
    const char *want = SDL_getenv("PERDIA_DISPLAY");   /* borrowed: owned by the environment */
    SDL_DisplayID chosen = 0;
    for (int i = 0; i < count; i++) {
        const char *name = SDL_GetDisplayName(displays[i]);
        SDL_Rect bounds = {0};
        SDL_GetDisplayBounds(displays[i], &bounds);
        SDL_Log("Display %d: %s (%dx%d at %d,%d)", i + 1, name ? name : "?", bounds.w, bounds.h, bounds.x, bounds.y);
        if (want != NULL && chosen == 0) {
            bool by_number = SDL_atoi(want) == i + 1;
            bool by_name   = name != NULL && SDL_strstr(name, want) != NULL;
            if (by_number || by_name) {
                chosen = displays[i];
            }
        }
    }
    SDL_free(displays);
    if (want != NULL) {
        SDL_Log(chosen ? "PERDIA_DISPLAY=%s: using it" : "PERDIA_DISPLAY=%s: no such display, ignored", want);
    }
    if (chosen == 0 && number > 0) {   /* no PERDIA_DISPLAY: the caller's (a saved setting) */
        chosen = host_display_id(number);
        if (chosen == 0) SDL_Log("Display %d: no such display, the desktop decides", number);
    }
    return chosen;
}

/* What the last host_hidden_prepare decided, and whether it set SDL's
 * video driver (so a later visible run in the same process, a test, can
 * take the hint back). File-level 'static': private to this file. */
static bool g_hidden;
static bool g_hidden_hint;

bool host_hidden_asked(const char *value, bool by_default)
{
    if (value == NULL || value[0] == '\0') return by_default;
    return SDL_strcmp(value, "0") != 0;
}

bool host_hidden_prepare(bool by_default)
{
    g_hidden = host_hidden_asked(SDL_getenv(HOST_HIDDEN_ENV), by_default);   /* borrowed: owned by the environment */
    if (!g_hidden) {
        if (g_hidden_hint) SDL_ResetHint(SDL_HINT_VIDEO_DRIVER);
        g_hidden_hint = false;
        return false;
    }
    if (SDL_WasInit(SDL_INIT_VIDEO) != 0) {
        /* Too late to choose the driver: the window is still made hidden
         * and never claimed, so it is never mapped on the desktop. */
        SDL_Log("Hidden run: video already started (%s): the window is only hidden", SDL_GetCurrentVideoDriver());
    } else {
        /* "offscreen": SDL's driver with no display server at all. OVERRIDE
         * beats an SDL_VIDEO_DRIVER in the environment. */
        g_hidden_hint = SDL_SetHintWithPriority(SDL_HINT_VIDEO_DRIVER, "offscreen", SDL_HINT_OVERRIDE);
    }
    SDL_Log("Hidden run: no window is shown, every frame is drawn offscreen (%s=0 shows it)", HOST_HIDDEN_ENV);
    return true;
}

bool host_hidden_active(void)
{
    return g_hidden;
}

HostOpenResult host_open_window_and_gpu(const char *title, int width, int height, bool focusable, bool hidden,
                                        int display, HostWindow *out)
{
    *out = (HostWindow){ 0 };
    /* HIGH_PIXEL_DENSITY asks for full-resolution pixels on HiDPI screens.
     * The window is created from a property set (SDL's "named arguments") so
     * it can be placed on a chosen monitor: see host_pick_display(). */
    out->display = host_pick_display(display);
    SDL_PropertiesID props = SDL_CreateProperties();
    SDL_SetStringProperty(props, SDL_PROP_WINDOW_CREATE_TITLE_STRING, title);
    SDL_SetNumberProperty(props, SDL_PROP_WINDOW_CREATE_WIDTH_NUMBER, width);
    SDL_SetNumberProperty(props, SDL_PROP_WINDOW_CREATE_HEIGHT_NUMBER, height);
    SDL_SetBooleanProperty(props, SDL_PROP_WINDOW_CREATE_RESIZABLE_BOOLEAN, true);
    SDL_SetBooleanProperty(props, SDL_PROP_WINDOW_CREATE_HIGH_PIXEL_DENSITY_BOOLEAN, true);
    SDL_SetBooleanProperty(props, SDL_PROP_WINDOW_CREATE_FOCUSABLE_BOOLEAN, focusable && !hidden);
    SDL_SetBooleanProperty(props, SDL_PROP_WINDOW_CREATE_HIDDEN_BOOLEAN, hidden);   /* a hidden run: never shown */
    if (out->display != 0) {
        SDL_SetNumberProperty(props, SDL_PROP_WINDOW_CREATE_X_NUMBER, SDL_WINDOWPOS_CENTERED_DISPLAY(out->display));
        SDL_SetNumberProperty(props, SDL_PROP_WINDOW_CREATE_Y_NUMBER, SDL_WINDOWPOS_CENTERED_DISPLAY(out->display));
    }
    out->window = SDL_CreateWindowWithProperties(props);
    SDL_DestroyProperties(props);   /* the window copied what it needed */
    if (out->window == NULL) {
        SDL_Log("SDL_CreateWindow failed: %s", SDL_GetError());
        return HOST_OPEN_NO_WINDOW;
    }

    /* Create the GPU device. We say we can provide shaders as SPIR-V (the
     * format Vulkan uses) or MSL (Metal's, on macOS, made from the SPIR-V by
     * the build): SDL picks a driver that takes one of them, and
     * render/shader.c loads whichever the device took. Passing 'true' turns
     * on the GPU debug layer, which reports GPU misuse. We only want that in
     * Debug builds; CMake defines NDEBUG for Release builds. */
#ifdef NDEBUG
    const bool gpu_debug = false;
#else
    const bool gpu_debug = true;
#endif
    out->gpu = SDL_CreateGPUDevice(SDL_GPU_SHADERFORMAT_SPIRV | SDL_GPU_SHADERFORMAT_MSL, gpu_debug, NULL);
    if (out->gpu == NULL) {
        SDL_Log("SDL_CreateGPUDevice failed: %s", SDL_GetError());
        return HOST_OPEN_NO_GPU;
    }
    SDL_Log("GPU driver: %s", SDL_GetGPUDeviceDriver(out->gpu));

    /* Connect the window to the GPU device, so we can draw into the window.
     * Not in a hidden run: no swapchain, the frames go into a texture
     * (renderer_init_offscreen), and the window is never shown. */
    if (hidden) {
        SDL_Log("Hidden run: video driver %s, no swapchain", SDL_GetCurrentVideoDriver());
        return HOST_OPEN_OK;
    }
    if (!SDL_ClaimWindowForGPUDevice(out->gpu, out->window)) {
        SDL_Log("SDL_ClaimWindowForGPUDevice failed: %s", SDL_GetError());
        return HOST_OPEN_NO_SWAPCHAIN;
    }
    return HOST_OPEN_OK;
}

/* ---- The host ------------------------------------------------------------------------ */

bool host_init(Host *h, const HostDesc *desc)
{
    /* 'sizeof *h' is the size of the Host the pointer points to, not of the pointer. */
    SDL_memset(h, 0, sizeof *h);
    h->desc = *desc;   /* a copy: the caller's may go (its strings are borrowed, see HostDesc) */
    if (h->desc.tick_rate <= 0) h->desc.tick_rate = 60;
    if (h->desc.frames < 0) h->desc.frames = 0;
    if (h->desc.rec_path != NULL) {   /* a recording: the run ends after its last frame */
        h->desc.rec_start_frame = SDL_max(h->desc.rec_start_frame, 0);
        h->desc.rec_frames = SDL_max(h->desc.rec_frames, 1);
        if (h->desc.rec_fps <= 0) h->desc.rec_fps = 30;
        h->desc.frames = h->desc.rec_start_frame + h->desc.rec_frames;
    }
    h->fixed_clock = h->desc.rec_fps > 0 && h->desc.frames > 0;
    if (h->desc.snap_at_frame <= 0) h->desc.snap_at_frame = h->desc.frames;
    h->tick_seconds = 1.0 / (double)h->desc.tick_rate;
    h->hidden = host_hidden_prepare(h->desc.hidden);   /* before SDL_Init: it chooses the video driver */
    if (!SDL_Init(SDL_INIT_VIDEO)) {
        SDL_Log("SDL_Init failed: %s", SDL_GetError());
        return false;
    }
    const int w = h->desc.window_width > 0 ? h->desc.window_width : GAME_WIDTH / 2;
    const int ht = h->desc.window_height > 0 ? h->desc.window_height : GAME_HEIGHT / 2;
    HostWindow opened;
    const bool unattended = h->desc.frames > 0;   /* plays by itself: never takes the keyboard */
    const HostOpenResult result = host_open_window_and_gpu(h->desc.title ? h->desc.title : "PerDia Engine", w, ht, !unattended,
                                                           h->hidden, h->desc.display, &opened);
    h->window = opened.window;   /* kept even on a failure: host_shutdown releases them */
    h->gpu = opened.gpu;
    h->display = opened.display;
    h->present = SDL_GPU_PRESENTMODE_VSYNC;   /* what SDL_ClaimWindowForGPUDevice sets */
    const bool drawing = result == HOST_OPEN_OK && (h->hidden ? renderer_init_offscreen(&h->renderer, h->gpu, h->window)
                                                               : renderer_init(&h->renderer, h->gpu, h->window));
    if (!drawing) {
        host_shutdown(h, NULL, NULL);
        return false;
    }
    renderer_set_capture_layers(&h->renderer, h->desc.capture_layers);   /* 0: a snapshot or recording shows the world alone */
    if (h->desc.snap_path != NULL && h->desc.snap_at_frame > 0 && !renderer_capture_enable(&h->renderer)) {
        SDL_Log("host: the frame capture could not be made: no snapshot");
        h->snap_failed = true;
    }
    if (h->desc.rec_path != NULL && !renderer_capture_enable(&h->renderer)) {
        SDL_Log("host: the frame capture could not be made: nothing can be recorded");
        host_shutdown(h, NULL, NULL);
        return false;
    }
    if (h->fixed_clock) {
        SDL_Log("host: fixed clock, %d frames a second (%d ticks a second)", h->desc.rec_fps, h->desc.tick_rate);
    }
    if (h->desc.fullscreen && !h->hidden) host_set_fullscreen(h, true);
    /* Sound, when asked for and somebody is there to hear it. No device is
     * not a failure: h->audio stays off and every call on it does nothing. */
    if (h->desc.audio && !unattended && !h->hidden) (void)host_audio_init(&h->audio);
    h->running = true;
    return true;
}

void host_quit(Host *h)
{
    h->running = false;
}

void host_set_fullscreen(Host *h, bool on)
{
    if (h->window == NULL || h->hidden) return;   /* a hidden run's window is never shown */
    if (on && h->display != 0) {   /* fullscreen on the chosen monitor: move there first */
        SDL_SetWindowPosition(h->window, SDL_WINDOWPOS_CENTERED_DISPLAY(h->display), SDL_WINDOWPOS_CENTERED_DISPLAY(h->display));
    }
    if (SDL_SetWindowFullscreen(h->window, on)) {
        h->fullscreen = on;
    } else {
        SDL_Log("SDL_SetWindowFullscreen failed: %s", SDL_GetError());
    }
}

SDL_GPUPresentMode host_present_mode(int vsync, bool mailbox_ok, bool immediate_ok)
{
    switch (vsync) {
    case HOST_VSYNC_OFF:
        if (immediate_ok) return SDL_GPU_PRESENTMODE_IMMEDIATE;
        return mailbox_ok ? SDL_GPU_PRESENTMODE_MAILBOX : SDL_GPU_PRESENTMODE_VSYNC;
    case HOST_VSYNC_MAILBOX:
        return mailbox_ok ? SDL_GPU_PRESENTMODE_MAILBOX : SDL_GPU_PRESENTMODE_VSYNC;
    default:
        return SDL_GPU_PRESENTMODE_VSYNC;   /* HOST_VSYNC_ON, and anything out of range */
    }
}

void host_set_vsync(Host *h, int vsync)
{
    if (h->window == NULL || h->gpu == NULL || h->hidden) return;   /* hidden: no swapchain to pace */
    const bool mailbox_ok = SDL_WindowSupportsGPUPresentMode(h->gpu, h->window, SDL_GPU_PRESENTMODE_MAILBOX);
    const bool immediate_ok = SDL_WindowSupportsGPUPresentMode(h->gpu, h->window, SDL_GPU_PRESENTMODE_IMMEDIATE);
    const SDL_GPUPresentMode mode = host_present_mode(vsync, mailbox_ok, immediate_ok);
    if (mode == h->present) return;
    /* SDR: the window's ordinary 8-bit colours, as the swapchain was made. */
    if (SDL_SetGPUSwapchainParameters(h->gpu, h->window, SDL_GPU_SWAPCHAINCOMPOSITION_SDR, mode)) {
        h->present = mode;
    } else {
        SDL_Log("host: present mode %d refused: %s", (int)mode, SDL_GetError());
    }
}

void host_set_display(Host *h, int number)
{
    if (h->window == NULL || h->hidden) return;
    const SDL_DisplayID id = host_display_id(number);
    if (id == 0) {   /* the desktop's choice: the window stays where it is */
        if (number <= 0) h->display = 0;
        return;
    }
    if (id == h->display && SDL_GetDisplayForWindow(h->window) == id) return;
    h->display = id;
    const bool full = h->fullscreen;
    if (full) host_set_fullscreen(h, false);   /* a fullscreen window moves by leaving, moving and going back */
    SDL_SetWindowPosition(h->window, SDL_WINDOWPOS_CENTERED_DISPLAY(id), SDL_WINDOWPOS_CENTERED_DISPLAY(id));
    if (full) host_set_fullscreen(h, true);
}

/* The frame just drawn, from the renderer's capture to the .bmp file
 * 'path' (the snapshot's or a recorded frame's: the same path for both).
 * The capture is 1920 x 1080, 4 bytes a pixel, in the window's byte order.
 * False (logged) when there was no captured frame or the file could not be
 * written. */
static bool save_frame(Host *h, const char *path)
{
    const char *order = renderer_capture_format(&h->renderer);
    const void *pixels = renderer_capture_map(&h->renderer);   /* BORROWED until unmap */
    if (pixels == NULL || order == NULL) {
        if (pixels != NULL) renderer_capture_unmap(&h->renderer);
        SDL_Log("host: no captured frame to save into %s", path);
        return false;
    }
    const SDL_PixelFormat format = SDL_strcmp(order, "bgra") == 0 ? SDL_PIXELFORMAT_BGRA32 : SDL_PIXELFORMAT_RGBA32;
    /* A surface that only POINTS at the mapped pixels (nothing copied); the
     * pixels must stay mapped until it is saved and destroyed. The cast
     * drops 'const': SDL's type wants a writable pointer, and saving only reads. */
    SDL_Surface *s = SDL_CreateSurfaceFrom(GAME_WIDTH, GAME_HEIGHT, format, (void *)pixels, GAME_WIDTH * 4);
    const bool ok = s != NULL && SDL_SaveBMP(s, path);
    if (!ok) SDL_Log("host: could not save %s: %s", path, SDL_GetError());
    SDL_DestroySurface(s);   /* safe on NULL */
    renderer_capture_unmap(&h->renderer);
    return ok;
}

/* The frame just drawn (h->frames - 1, counted from 0), if the recording
 * wants it. A failed write ends the run: the frames after it would leave a
 * hole in the numbered files. */
static void record_frame(Host *h)
{
    int number = 0;
    if (!host_rec_number(&h->desc, h->frames - 1, &number)) return;
    char path[1024];   /* the name is built here; 'sizeof path' is the array's whole size, 1024 bytes */
    if (!host_rec_file(path, sizeof path, h->desc.rec_path, number)) {
        SDL_Log("host: the recording's file name is too long: %s", h->desc.rec_path);
    } else if (save_frame(h, path)) {
        if (number % 30 == 0 || number + 1 == h->desc.rec_frames) {   /* not every frame: the log stays readable */
            SDL_Log("host: recorded frame %d of %d (%s)", number + 1, h->desc.rec_frames, path);
        }
        return;
    }
    SDL_Log("host: the recording stopped at frame %d", number);
    h->rec_failed = true;
    h->running = false;
}

/* The events: the host's own use, the input, then the caller's. */
static void take_events(Host *h, const HostCallbacks *cb, void *ctx)
{
    SDL_Event e;
    while (SDL_PollEvent(&e)) {
        if (e.type == SDL_EVENT_QUIT) {   /* the window closed, or a signal (Ctrl+C) */
            SDL_Log("Quit requested from outside (window closed or a signal)");
            h->running = false;
        }
        if (h->desc.frames == 0) host_input_event(&h->input, &e);   /* an unattended run reads no input */
        if (cb->event != NULL) cb->event(ctx, h, &e);
    }
}

/* One tick's input, its pointer and motion turned into logical pixels. */
static void tick_input(Host *h)
{
    HostInput *in = &h->input;
    host_input_tick(in);
    if (h->window == NULL) return;   /* (the tests: window units are the only ones) */
    const Vec2 at = renderer_window_to_game(&h->renderer, in->mouse_x, in->mouse_y);
    const Vec2 zero = renderer_window_to_game(&h->renderer, 0.0f, 0.0f);
    const Vec2 moved = renderer_window_to_game(&h->renderer, in->mouse_dx, in->mouse_dy);
    in->mouse_x = at.x;
    in->mouse_y = at.y;
    in->mouse_dx = moved.x - zero.x;   /* the mapping is a scale and a shift: a motion takes the scale only */
    in->mouse_dy = moved.y - zero.y;
}

/* Nobody would see a frame now: the window is minimised, hidden or covered.
 * An unattended run draws every frame (it counts them), and so does a
 * hidden run (its window is hidden on purpose: its frames go offscreen). */
static bool window_hidden(const Host *h)
{
    if (h->window == NULL || h->desc.frames > 0 || h->hidden) return false;
    const SDL_WindowFlags flags = SDL_GetWindowFlags(h->window);
    return (flags & (SDL_WINDOW_MINIMIZED | SDL_WINDOW_HIDDEN | SDL_WINDOW_OCCLUDED)) != 0;
}

/* One frame drawn: begin, the caller's draw, end, and the snapshot. */
static void draw_frame(Host *h, const HostCallbacks *cb, void *ctx, float alpha)
{
    if (!renderer_begin_frame(&h->renderer)) return;
    cb->draw(ctx, h, alpha);
    renderer_end_frame(&h->renderer);
    h->frames++;
    if (h->desc.snap_path != NULL && !h->snap_failed && h->frames == (Uint64)h->desc.snap_at_frame) {
        h->snap_failed = !save_frame(h, h->desc.snap_path);
        if (!h->snap_failed) SDL_Log("host: frame %llu saved to %s", (unsigned long long)h->frames, h->desc.snap_path);
    }
    if (h->desc.rec_path != NULL) record_frame(h);
    if (h->desc.frames > 0 && h->frames >= (Uint64)h->desc.frames) h->running = false;
}

/* The ticks due this frame, and the draw's alpha. Real time: what the
 * clock says passed, through the accumulator. Fixed: those that bring the
 * world to the moment of frame h->frames (the next drawn), less those run
 * (a frame that could not be drawn moves nothing on: its ticks are not due
 * again). */
static int ticks_due(Host *h, double *accumulator, Uint64 *previous_ns, float *alpha)
{
    const Uint64 now_ns = SDL_GetTicksNS();
    const double frame_seconds = (double)(now_ns - *previous_ns) / 1e9;
    *previous_ns = now_ns;
    if (!h->fixed_clock) {
        const int due = host_ticks_due(accumulator, frame_seconds, h->tick_seconds);
        *alpha = (float)(*accumulator / h->tick_seconds);
        return due;
    }
    const Uint64 target = host_fixed_ticks_before(h->frames, h->desc.tick_rate, h->desc.rec_fps);
    *alpha = host_fixed_alpha(h->frames, h->desc.tick_rate, h->desc.rec_fps);
    return target > h->ticks ? (int)(target - h->ticks) : 0;
}

void host_run(Host *h, const HostCallbacks *cb, void *ctx)
{
    Uint64 previous_ns = SDL_GetTicksNS();
    double accumulator = 0.0;
    while (h->running) {
        take_events(h, cb, ctx);
        host_audio_update(&h->audio);   /* the voice's finished clips freed; nothing when off */
        float alpha = 0.0f;
        const int due = ticks_due(h, &accumulator, &previous_ns, &alpha);
        for (int t = 0; t < due && h->running; t++) {
            tick_input(h);
            if (cb->update != NULL) cb->update(ctx, h, (float)h->tick_seconds);
            h->ticks++;
        }
        if (!h->running) break;
        if (window_hidden(h)) {
            SDL_DelayNS((Uint64)(h->tick_seconds * 1e9));   /* no vsync to wait on: sleep instead of spinning */
        } else {
            draw_frame(h, cb, ctx, alpha);
        }
        gpu_ledger_frame_end();   /* this frame's GPU objects made and released (render/gpu_ledger.h) */
    }
}

void host_shutdown(Host *h, const HostCallbacks *cb, void *ctx)
{
    /* Released in the REVERSE order of creation, as the App does. The mixer
     * first: its thread stops, so no live source's callback (the caller's
     * code) runs while the caller's own things are released below. */
    host_audio_shutdown(&h->audio);   /* safe when it was never opened */
    if (h->gpu != NULL) {
        /* The GPU must have finished every frame before anything it may
         * still read is released. */
        SDL_WaitForGPUIdle(h->gpu);
        if (cb != NULL && cb->gpu_shutdown != NULL) cb->gpu_shutdown(ctx, h);   /* the caller's, while the device lives */
        renderer_shutdown(&h->renderer);
        if (h->window != NULL && !h->hidden) SDL_ReleaseWindowFromGPUDevice(h->gpu, h->window);   /* hidden: never claimed */
        /* Everything made through the ledger's wrappers should be gone:
         * anything alive is a leak, logged by tag (gpu_ledger_leaked says how many). */
        (void)gpu_ledger_report_leaks();
        SDL_DestroyGPUDevice(h->gpu);
        h->gpu = NULL;   /* cleared so it cannot be used again by mistake */
    }
    if (h->window != NULL) {
        SDL_DestroyWindow(h->window);
        h->window = NULL;
    }
    h->running = false;
    SDL_Quit();
}
