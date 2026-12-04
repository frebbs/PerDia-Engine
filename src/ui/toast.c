/* =============================================================================
 * ui/toast.c: queue, slide animation and drawing of the popup
 * ============================================================================= */

#include "ui/toast.h"
#include "ui/theme.h"   /* the colours by role (engine 0.28) */

#include <SDL3/SDL.h>
#include "core/config.h"
#include "core/math.h"
#include "core/words.h"    /* the header's words (GAME_WORD_TOAST_ACHIEVEMENT) */
#include "render/font.h"
#include "render/neon.h"
#include "core/tuning.h"   /* tune.*: the tuned numbers */
#include "ui/screen_layout.h"   /* screen_text: words in the theme's face and layer */

#define TOTAL_TIME  (tune.toast_slide_time + tune.toast_hold_time + tune.toast_slide_time)


#define PANEL_FILL (ui_theme()->panel)
#define FRAME      (ui_theme()->heading)
#define HEADER     color_with_alpha(ui_theme()->subtitle, 0.9f)
#define NAME       (ui_theme()->selected)

void toast_init(Toast *t)
{
    SDL_memset(t, 0, sizeof *t);
}

bool toast_push(Toast *t, const char *name)
{
    if (t->count >= TOAST_QUEUE_MAX) {
        return false;
    }
    SDL_strlcpy(t->texts[t->count], name, TOAST_TEXT_LEN);
    t->count++;
    return true;
}

bool toast_update(Toast *t, float dt)
{
    if (t->count == 0) {
        return false;
    }
    bool started = (t->time == 0.0f);   /* first tick of the front toast */
    t->time += dt;
    if (t->time >= TOTAL_TIME) {
        /* Done: drop the front one and move the rest up. Each texts[i] is
         * an array of chars, so the whole block moves with one memmove. */
        t->count--;
        SDL_memmove(t->texts[0], t->texts[1], (size_t)t->count * sizeof t->texts[0]);
        t->time = 0.0f;   /* the next one starts on the next tick */
    }
    return started;
}

/* 0 = hidden above the screen, 1 = fully in. "Ease out" (1 - (1-x)^3) makes
 * it arrive fast and settle softly; leaving uses the same curve backwards. */
static float slide_amount(float time)
{
    float x;
    if (time < tune.toast_slide_time) {
        x = time / tune.toast_slide_time;
    } else if (time < tune.toast_slide_time + tune.toast_hold_time) {
        x = 1.0f;
    } else {
        x = (TOTAL_TIME - time) / tune.toast_slide_time;
    }
    x = clampf(x, 0.0f, 1.0f);
    float inv = 1.0f - x;
    return 1.0f - inv * inv * inv;
}

void toast_draw(const Toast *t, Renderer *r, float ui_time)
{
    if (t->count == 0) {
        return;
    }
    const float cx = (float)GAME_WIDTH * 0.5f;
    /* Slide from fully above the screen (top = -PANEL_H) to PANEL_TOP. */
    float top = lerpf(-tune.toast_height - tune.toast_hidden_margin, tune.toast_top, slide_amount(t->time));
    Vec2 center = vec2(cx, top + tune.toast_height * 0.5f);

    renderer_rect(r, center, tune.toast_width, tune.toast_height, PANEL_FILL);

    /* Neon frame: flashes bright when it arrives, then pulses gently. */
    float flash = SDL_max(0.0f, 1.0f - t->time / tune.toast_flash_time);
    if (r->style.reduce_flashing) flash *= tune.toast_flash_reduced;   /* accessibility: a gentle arrival */
    float pulse = tune.toast_pulse_base + tune.toast_pulse_amp * SDL_sinf(ui_time * tune.toast_pulse_speed);
    Color frame = color_scale(FRAME, pulse + flash * tune.toast_flash_strength);
    const float hw = tune.toast_width * 0.5f, hh = tune.toast_height * 0.5f;
    const UiTheme *look = ui_theme();
    if (look->frame == UI_FRAME_FACETED) {
        /* The holographic look: a thin faceted frame, steady (only the arrival brightens it). */
        ui_faceted_frame(r, vec2(center.x - hw, center.y - hh), vec2(2.0f * hw, 2.0f * hh), look->frame_chamfer, look->line_width,
                         color_with_alpha(look->line, SDL_min(1.0f, look->line.a + flash * 0.25f)));
    } else {
        const Vec2 corners[4] = { { -hw, -hh }, { hw, -hh }, { hw, hh }, { -hw, hh } };
        neon_poly(r, corners, 4, center, tune.toast_frame_width, frame);
    }

    screen_text(r, GAME_WORD_TOAST_ACHIEVEMENT, vec2(cx, top + tune.toast_header_y), tune.toast_header_size,
                   FONT_ALIGN_CENTER, HEADER);
    screen_text(r, t->texts[0], vec2(cx, top + tune.toast_name_y), tune.toast_name_size, FONT_ALIGN_CENTER, NAME);
}
