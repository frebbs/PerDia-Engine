/* =============================================================================
 * ui/speech.c: a line of words over something (see speech.h)
 * ============================================================================= */

#include "ui/speech.h"

#include <SDL3/SDL.h>
#include "core/config.h"
#include "render/font.h"

void speech_say(Speech *s, const char *text, float seconds)
{
    /* SDL_strlcpy copies at most 'sizeof s->text' bytes INCLUDING the
     * final '\0', so the array can never be overrun. 'sizeof' works here
     * because 'text' in the struct is a real array, not a pointer. */
    SDL_strlcpy(s->text, text != NULL ? text : "", sizeof s->text);
    s->time_left = s->text[0] != '\0' ? seconds : 0.0f;
}

void speech_update(Speech *s, float dt)
{
    if (s->time_left > 0.0f) s->time_left = SDL_max(s->time_left - dt, 0.0f);
}

bool speech_active(const Speech *s)
{
    return s->time_left > 0.0f;
}

void label_draw(Renderer *r, const char *text, Vec2 at, float size, Color color)
{
    const float pad = size * 0.5f, half = font_text_width(text, size) * 0.5f + pad;
    /* Keep the whole plate on the screen. */
    const float x = SDL_clamp(at.x, half, (float)GAME_WIDTH - half);
    const float y = SDL_clamp(at.y, pad, (float)GAME_HEIGHT - size - pad);
    renderer_rect(r, vec2(x, y + size * 0.5f), half * 2.0f, size + pad * 2.0f, (Color){ 0.0f, 0.0f, 0.02f, 0.85f * color.a });
    font_draw_text(r, text, vec2(x, y), size, FONT_ALIGN_CENTER, color);
}

void speech_draw(const Speech *s, Renderer *r, Vec2 over, float size, Color color)
{
    if (!speech_active(s)) return;
    color.a *= SDL_min(s->time_left / 0.3f, 1.0f);   /* the last 0.3 s fade out ('color' is this function's own copy) */
    label_draw(r, s->text, vec2(over.x, over.y - size * 2.5f), size, color);
}
