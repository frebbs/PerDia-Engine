/* =============================================================================
 * game/hud_draw.c: the HUD over the 3D scene (see scene.h)
 *
 * A crosshair; health, ammo and the keys held in the bottom-left; the
 * score, the wave and the lives along the top; the doors' and the key's
 * messages; a red edge when hurt; the big words (EXIT, GAME OVER).
 * ============================================================================= */
#include "game/scene.h"

#include <stdio.h>   /* snprintf */
#include <SDL3/SDL.h>
#include "core/config.h"
#include "core/tuning.h"
#include "render/font.h"
#include "ui/hud.h"

static const Color HUD = { 0.35f, 0.95f, 1.0f, 1.0f };
static const Color DIM = { 0.35f, 0.65f, 0.8f, 0.85f };
static const Color HOT = { 1.0f, 0.35f, 0.3f, 1.0f };

static void crosshair(Renderer *r)
{
    const Vec2 c = vec2((float)GAME_WIDTH * 0.5f, (float)GAME_HEIGHT * 0.5f);
    const float s = tune.crosshair_size, g = s * 0.35f, wd = 2.0f;
    renderer_line(r, vec2(c.x - s, c.y), vec2(c.x - g, c.y), wd, HUD);
    renderer_line(r, vec2(c.x + g, c.y), vec2(c.x + s, c.y), wd, HUD);
    renderer_line(r, vec2(c.x, c.y - s), vec2(c.x, c.y - g), wd, HUD);
    renderer_line(r, vec2(c.x, c.y + g), vec2(c.x, c.y + s), wd, HUD);
}

static void top_strip(const World *w, Renderer *r, float size)
{
    const float y = tune.hud_text_y, m = tune.hud_margin;
    renderer_rect(r, vec2((float)GAME_WIDTH * 0.5f, tune.hud_strip_height * 0.5f), (float)GAME_WIDTH, tune.hud_strip_height,
                  (Color){ 0, 0, 0, tune.hud_strip_alpha });
    char text[64];   /* snprintf never writes past 'sizeof text' bytes */
    snprintf(text, sizeof text, "%07d", w->score);
    font_draw_text(r, text, vec2(m, y), size, FONT_ALIGN_LEFT, HUD);
    snprintf(text, sizeof text, "HI %07d", SDL_max(w->hi_score, w->score));
    font_draw_text(r, text, vec2((float)GAME_WIDTH * 0.5f, y), size, FONT_ALIGN_CENTER, DIM);
    snprintf(text, sizeof text, "WAVE %d   LIVES %d", w->wave, w->lives);
    font_draw_text(r, text, vec2((float)GAME_WIDTH - m, y), size, FONT_ALIGN_RIGHT, HUD);
    if (w->cheated && !w->demo) font_draw_text(r, "DEV", vec2(m, y + size * 1.6f), size * 0.7f, FONT_ALIGN_LEFT, (Color){ 1, 0.55f, 0.1f, 1 });
}

static void vitals(const World *w, Renderer *r, float size)
{
    const float m = tune.hud_margin, y = (float)GAME_HEIGHT - m - size;
    char text[48];
    snprintf(text, sizeof text, "HEALTH %d", SDL_max(w->player.health, 0));
    font_draw_text(r, text, vec2(m, y), size * 1.2f, FONT_ALIGN_LEFT, w->player.health <= 25 ? HOT : HUD);
    snprintf(text, sizeof text, "AMMO %d", w->player.ammo);
    font_draw_text(r, text, vec2((float)GAME_WIDTH - m, y), size * 1.2f, FONT_ALIGN_RIGHT, w->player.ammo <= 5 ? HOT : HUD);
    if (keys3_has(w->player.keys, LEVEL_RED_KEY)) {   /* the red card, above the health */
        const Vec2 at = vec2(m + size * 1.2f, y - size * 2.2f);
        renderer_rect(r, at, size * 2.2f, size * 1.4f, level_key_color(LEVEL_RED_KEY));
        renderer_rect(r, vec2(at.x, at.y - size * 0.35f), size * 2.2f, size * 0.24f, (Color){ 0.05f, 0.05f, 0.07f, 0.9f });
    }
}

static void messages(const World *w, Renderer *r, float size)
{
    const float cx = (float)GAME_WIDTH * 0.5f, cy = (float)GAME_HEIGHT * 0.5f, big = tune.hud_message_size;
    const float left = tune.message_time - w->message_age;
    if (w->message != MSG_NONE && left > 0.0f) {
        const char *text = w->message == MSG_NEED_KEY ? "YOU NEED THE RED KEY" : w->message == MSG_GOT_KEY ? "RED KEY" : "THE WAY OUT";
        Color c = w->message == MSG_EXIT ? (Color){ 0.3f, 1.0f, 0.55f, 1 } : level_key_color(LEVEL_RED_KEY);
        c.a = SDL_clamp(left / 0.6f, 0.0f, 1.0f);
        font_draw_text(r, text, vec2(cx, cy + big * 1.3f), size * 1.3f, FONT_ALIGN_CENTER, c);
    }
    if (w->phase == PHASE_GAME_OVER) {
        font_draw_text(r, "GAME OVER", vec2(cx, cy - big * 0.5f), big, FONT_ALIGN_CENTER, HOT);
        if (w->phase_time >= tune.game_over_input_delay) {
            font_draw_text(r, "FIRE: PLAY AGAIN   ESC: TITLE", vec2(cx, cy + big * 0.9f), big * 0.35f, FONT_ALIGN_CENTER, DIM);
        }
    } else if (w->phase == PHASE_WAVE_CLEAR) {
        font_draw_text(r, "OUT OF THE HALLS", vec2(cx, cy - big * 0.5f), big * 0.8f, FONT_ALIGN_CENTER, (Color){ 0.3f, 1.0f, 0.55f, 1 });
    } else if (!w->player.alive) {
        font_draw_text(r, "DOWN", vec2(cx, cy - big * 0.5f), big * 0.8f, FONT_ALIGN_CENTER, HOT);
    }
}

void hud_draw(const World *w, Renderer *r)
{
    const float size = hud_size(r, tune.hud_text_size, tune.hud_large_scale);
    if (w->player.hurt_flash > 0.0f) {   /* a red veil over the edges after a hit */
        const float a = 0.35f * w->player.hurt_flash;
        const float t = 70.0f;
        renderer_rect(r, vec2((float)GAME_WIDTH * 0.5f, t * 0.5f), (float)GAME_WIDTH, t, (Color){ 0.8f, 0.05f, 0.02f, a });
        renderer_rect(r, vec2((float)GAME_WIDTH * 0.5f, (float)GAME_HEIGHT - t * 0.5f), (float)GAME_WIDTH, t, (Color){ 0.8f, 0.05f, 0.02f, a });
        renderer_rect(r, vec2(t * 0.5f, (float)GAME_HEIGHT * 0.5f), t, (float)GAME_HEIGHT, (Color){ 0.8f, 0.05f, 0.02f, a });
        renderer_rect(r, vec2((float)GAME_WIDTH - t * 0.5f, (float)GAME_HEIGHT * 0.5f), t, (float)GAME_HEIGHT, (Color){ 0.8f, 0.05f, 0.02f, a });
    }
    if (w->player.alive && w->phase == PHASE_PLAYING) crosshair(r);
    top_strip(w, r, size);
    vitals(w, r, size);
    messages(w, r, size);
}
