/* =============================================================================
 * tests/test_host_settings.c: a host's options (core/host_settings.h), their
 * pages (ui/ui_settings.h) and the lit pass's quality presets
 *
 * Linked with the engine's library alone (perdia, no game), as test_host.c:
 * it is also the proof that a host's options need no game's code.
 *
 * THE TEXT: the defaults; written and read back, every vsync and quality;
 * the words a person may write (on / off / yes / no, the presets' names or
 * numbers); a bad value refused and its setting kept; an unknown key
 * ignored; a damaged line reported; a buffer too small writes nothing.
 * THE FILE: no file reads as the defaults; saved and loaded back equal
 * (under PERDIA_SAVE_DIR, a folder in the build).
 * IN FORCE, with no window: the renderer's options, the RenderStyle and the
 * Ui's access; the present mode chosen for each vsync; the window's
 * description, with no fullscreen in an unattended run.
 * THE QUALITY: HIGH changes nothing; LOW and ULTRA bound what they say, and
 * twice is once; shadows and reflections that are off stay off.
 * THE PAGES: a tick's pass with the focus on a piece and confirm changes
 * the setting and says so; a pass with no input changes nothing.
 * ============================================================================= */

#include <stdio.h>
#include <SDL3/SDL.h>
#include "core/host.h"
#include "core/host_settings.h"
#include "render3d/depth3d.h"
#include "systems/kvfile.h"
#include "ui/ui.h"
#include "ui/ui_settings.h"

static int g_failures;

#define CHECK(cond)                                                        \
    do {                                                                   \
        if (!(cond)) {                                                     \
            printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);         \
            g_failures++;                                                  \
        }                                                                  \
    } while (0)

/* Two settings are the same, byte for byte (the struct is plain values). */
static bool same(const HostSettings *a, const HostSettings *b)
{
    return SDL_memcmp(a, b, sizeof *a) == 0;
}

static void test_defaults(void)
{
    HostSettings s;
    SDL_memset(&s, 0xAB, sizeof s);   /* garbage first: every field must be written */
    host_settings_default(&s);
    CHECK(!s.fullscreen && s.vsync == HOST_VSYNC_ON && s.display == 0 && !s.cap_1080);
    CHECK(s.bloom && s.quality == HOST_QUALITY_HIGH && !s.large_text && !s.reduce_flashing);
}

static void test_round_trip(void)
{
    for (int v = 0; v < HOST_VSYNC_COUNT; v++) {
        for (int q = 0; q < HOST_QUALITY_COUNT; q++) {
            HostSettings s;
            host_settings_default(&s);
            s.fullscreen = (v + q) % 2 == 0;
            s.vsync = v;
            s.quality = q;
            s.display = q;
            s.cap_1080 = q % 2 == 1;
            s.bloom = v != 1;
            s.large_text = q > 1;
            s.reduce_flashing = v == 2;
            char text[HOST_SETTINGS_TEXT_MAX];
            const size_t used = host_settings_write(&s, text, sizeof text);
            CHECK(used > 0 && used == SDL_strlen(text));
            HostSettings back;
            host_settings_default(&back);
            CHECK(host_settings_parse(&back, text));
            CHECK(same(&s, &back));
        }
    }
    HostSettings s;
    host_settings_default(&s);
    char small[40];
    CHECK(host_settings_write(&s, small, sizeof small) == 0 && small[0] == '\0');   /* never half a file */
}

static void test_words_and_bad_values(void)
{
    HostSettings s;
    host_settings_default(&s);
    CHECK(host_settings_parse(&s, "fullscreen = yes\nbloom = OFF\nlarge_text = true\nvsync = Mailbox\nquality = 0\n"));
    CHECK(s.fullscreen && !s.bloom && s.large_text && s.vsync == HOST_VSYNC_MAILBOX && s.quality == HOST_QUALITY_LOW);
    CHECK(host_settings_parse(&s, "# a comment\nquality = ultra\nsomething_newer = 7\n"));   /* unknown: ignored */
    CHECK(s.quality == HOST_QUALITY_ULTRA);

    host_settings_default(&s);
    const HostSettings before = s;
    CHECK(!host_settings_parse(&s, "vsync = sideways\n"));
    CHECK(!host_settings_parse(&s, "quality = 9\n"));
    CHECK(!host_settings_parse(&s, "display = -1\n"));
    CHECK(!host_settings_parse(&s, "bloom = maybe\n"));
    CHECK(!host_settings_parse(&s, "fullscreen 1\n"));   /* no '=': a damaged line */
    CHECK(same(&s, &before));
    CHECK(!host_settings_parse(&s, "bloom = maybe\ndisplay = 2\n"));   /* the rest is still read */
    CHECK(s.display == 2 && s.bloom);
    CHECK(SDL_strcmp(host_vsync_key(HOST_VSYNC_OFF), "off") == 0 && host_vsync_key(HOST_VSYNC_COUNT) == NULL);
    CHECK(SDL_strcmp(host_quality_key(HOST_QUALITY_MEDIUM), "medium") == 0 && host_quality_key(-1) == NULL);
}

static void test_file(void)
{
    /* A folder of the test's own (the working folder is the build's): the
     * person's own settings are never read or written. */
    CHECK(SDL_SetEnvironmentVariable(SDL_GetEnvironment(), "PERDIA_SAVE_DIR", "host_settings_test", true));
    char path[1024];
    if (kv_pref_path_in("perdia-test", "host-settings", "settings.cfg", path, sizeof path)) {
        (void)SDL_RemovePath(path);   /* a run before left one; none is fine */
    }
    HostSettings s, want;
    CHECK(!host_settings_load(&s, "perdia-test", "host-settings"));   /* no file yet */
    host_settings_default(&want);
    CHECK(same(&s, &want));
    want.quality = HOST_QUALITY_LOW;
    want.fullscreen = true;
    want.vsync = HOST_VSYNC_OFF;
    CHECK(host_settings_save(&want, "perdia-test", "host-settings"));
    CHECK(host_settings_load(&s, "perdia-test", "host-settings"));
    CHECK(same(&s, &want));
}

static void test_apply(void)
{
    static Host h;   /* static: the Renderer in it is big; zeroed: no window, no device */
    HostSettings s;
    host_settings_default(&s);
    s.cap_1080 = true;
    s.bloom = false;
    s.large_text = true;
    s.reduce_flashing = true;
    s.fullscreen = true;   /* no window: nothing to make fullscreen, and nothing breaks */
    Ui ui;
    ui_init(&ui, NULL);
    host_settings_apply(&h, &s, &ui);
    CHECK(h.renderer.cap_1080 && !h.renderer.postfx.bloom_enabled);
    CHECK(h.renderer.style.hud_large && h.renderer.style.reduce_flashing && !h.fullscreen);
    CHECK(ui.large && ui.reduce_flashing);
    host_settings_default(&s);
    host_settings_apply(&h, &s, NULL);   /* no Ui: the rest still applies */
    CHECK(!h.renderer.cap_1080 && h.renderer.postfx.bloom_enabled && !h.renderer.style.hud_large);

    CHECK(host_present_mode(HOST_VSYNC_ON, true, true) == SDL_GPU_PRESENTMODE_VSYNC);
    CHECK(host_present_mode(HOST_VSYNC_OFF, true, true) == SDL_GPU_PRESENTMODE_IMMEDIATE);
    CHECK(host_present_mode(HOST_VSYNC_OFF, true, false) == SDL_GPU_PRESENTMODE_MAILBOX);
    CHECK(host_present_mode(HOST_VSYNC_OFF, false, false) == SDL_GPU_PRESENTMODE_VSYNC);
    CHECK(host_present_mode(HOST_VSYNC_MAILBOX, true, true) == SDL_GPU_PRESENTMODE_MAILBOX);
    CHECK(host_present_mode(HOST_VSYNC_MAILBOX, false, true) == SDL_GPU_PRESENTMODE_VSYNC);
    CHECK(host_present_mode(99, true, true) == SDL_GPU_PRESENTMODE_VSYNC);

    s.fullscreen = true;
    s.display = 2;
    HostDesc desc = { .title = "test" };
    host_settings_desc(&s, &desc);
    CHECK(desc.fullscreen && desc.display == 2);
    desc = (HostDesc){ .frames = 10 };   /* unattended: never fullscreen */
    host_settings_desc(&s, &desc);
    CHECK(!desc.fullscreen && desc.display == 2);
}

static void test_quality(void)
{
    Depth3Scene base, q;
    depth3_scene_default(&base);
    q = base;
    depth3_scene_quality(&q, HOST_QUALITY_HIGH);
    CHECK(SDL_memcmp(&q, &base, sizeof q) == 0);   /* HIGH: the engine's look, untouched */
    depth3_scene_quality(&q, 42);                  /* out of range counts as HIGH */
    CHECK(SDL_memcmp(&q, &base, sizeof q) == 0);

    base.sky_cube = 256;
    q = base;
    depth3_scene_quality(&q, HOST_QUALITY_LOW);
    CHECK(q.shadow_map_size == 1024 && q.sky_cube == 64 && q.ground.reach <= 1500.0f);
    CHECK(q.shadow_far_range <= q.shadow_range * 2.0f + 1e-3f && q.shadow_range == base.shadow_range);
    Depth3Scene twice = q;
    depth3_scene_quality(&twice, HOST_QUALITY_LOW);
    CHECK(SDL_memcmp(&twice, &q, sizeof q) == 0);   /* twice is once */

    q = base;
    depth3_scene_quality(&q, HOST_QUALITY_MEDIUM);
    CHECK(q.shadow_map_size == 1536 && q.sky_cube == 128 && q.shadow_far_range == base.shadow_far_range);
    q = base;
    depth3_scene_quality(&q, HOST_QUALITY_ULTRA);
    CHECK(q.shadow_map_size == 4096 && q.sky_cube == 512 && q.ground.reach == base.ground.reach);

    base.shadow_map_size = 0;
    base.sky_cube = 0;
    q = base;
    depth3_scene_quality(&q, HOST_QUALITY_ULTRA);
    CHECK(q.shadow_map_size == 0 && q.sky_cube == 0);   /* off stays off */
}

/* One tick's pass of the three pages in a panel, with 'in' (NULL: none). */
static bool pages_pass(Ui *ui, HostSettings *s, const UiInput *in)
{
    ui_begin(ui, NULL, in, 1.0f / 60.0f);
    ui_panel_begin(ui, HUD_TOP_LEFT, 40.0f, 40.0f, 860.0f, NULL);
    bool changed = ui_settings_display(ui, s, NULL);
    changed = ui_settings_graphics(ui, s, NULL) || changed;
    changed = ui_settings_access(ui, s, NULL) || changed;
    ui_panel_end(ui);
    ui_end(ui);
    return changed;
}

static void test_pages(void)
{
    Ui ui;
    ui_init(&ui, NULL);
    HostSettings s, before;
    host_settings_default(&s);
    before = s;
    const UiInput none = { 0 };
    CHECK(!pages_pass(&ui, &s, &none) && same(&s, &before));   /* nothing pressed: nothing changes */
    const UiInput confirm = { .confirm = true };
    const char *const labels[] = { "FULLSCREEN", "BLOOM", "REDUCE FLASHING" };
    for (int i = 0; i < 3; i++) {
        ui_set_focus(&ui, labels[i]);
        CHECK(pages_pass(&ui, &s, &confirm));
        CHECK(!pages_pass(&ui, &s, &none));   /* the confirm was one tick's */
    }
    CHECK(s.fullscreen && !s.bloom && s.reduce_flashing && !s.large_text);
    const UiInput right = { .nav_x = 1 };   /* QUALITY: one step up, HIGH to ULTRA */
    ui_set_focus(&ui, "QUALITY");
    CHECK(pages_pass(&ui, &s, &right) && s.quality == HOST_QUALITY_ULTRA);
    UiSettingsPages pages = { .settings = &s, .words = NULL };
    ui_begin(&ui, NULL, &none, 1.0f / 60.0f);
    ui_panel_begin(&ui, HUD_TOP_LEFT, 40.0f, 40.0f, 860.0f, NULL);
    ui_settings_access_page(&ui, &pages);   /* the adapters: a page of a UiScreen */
    ui_panel_end(&ui);
    ui_end(&ui);
    CHECK(!pages.changed);
}

int main(void)
{
    if (!SDL_Init(0)) {   /* no video: the MONITOR choice is AUTO alone */
        printf("SDL_Init failed: %s\n", SDL_GetError());
        return 1;
    }
    test_defaults();
    test_round_trip();
    test_words_and_bad_values();
    test_file();
    test_apply();
    test_quality();
    test_pages();
    SDL_Quit();
    if (g_failures > 0) {
        printf("test_host_settings: %d check(s) failed\n", g_failures);
        return 1;
    }
    printf("test_host_settings: all checks passed\n");
    return 0;
}
