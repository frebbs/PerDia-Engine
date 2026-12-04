/* =============================================================================
 * ui/theme.c: the two looks (the holographic defaults and the neon
 * arcade one) and the theme in use, made once from the defaults and the
 * game's hook
 * ============================================================================= */

#include "ui/theme.h"
#include "game/game_info.h"   /* GAME_UI_THEME, if the game has one */

#include <stdbool.h>
#include <SDL3/SDL.h>   /* SDL_min */

/* The one theme in use, and whether it has been made yet. 'static' at file
 * scope: one copy for the whole program, private to this file. */
static UiTheme theme_in_use;
static bool    theme_made;

void ui_theme_defaults(UiTheme *theme)
{
    /* The holographic HUD: near-white words with a cool cyan tint, cyan-white
     * lines at a lower brightness, dim cool labels, one warm accent (pale
     * amber) for the best and the chosen, an amber-red warning. Nothing is
     * bloomed: the interface layer is drawn after the post effects. */
    *theme = (UiTheme){
        .heading  = { 0.86f, 0.95f, 1.0f, 1.0f },
        .subtitle = { 0.55f, 0.72f, 0.82f, 0.9f },
        .hint     = { 0.45f, 0.6f, 0.7f, 0.85f },
        .item     = { 0.7f, 0.82f, 0.9f, 1.0f },
        .selected = { 0.92f, 0.98f, 1.0f, 1.0f },
        .value    = { 0.62f, 0.88f, 1.0f, 1.0f },
        .bar_off  = { 0.2f, 0.3f, 0.38f, 0.6f },
        .text     = { 0.82f, 0.93f, 1.0f, 1.0f },
        .row      = { 0.78f, 0.9f, 0.98f, 0.95f },
        .empty    = { 0.45f, 0.6f, 0.7f, 0.4f },
        .best     = { 1.0f, 0.86f, 0.6f, 1.0f },
        .warning  = { 1.0f, 0.5f, 0.32f, 1.0f },
        .done     = { 0.6f, 0.95f, 0.85f, 1.0f },
        .locked   = { 0.3f, 0.38f, 0.45f, 1.0f },
        .letter   = { 0.86f, 0.95f, 1.0f, 1.0f },
        .slot     = { 1.0f, 0.86f, 0.6f, 1.0f },
        .panel    = { 0.02f, 0.04f, 0.06f, 0.9f },
        .row_panel = { 0.03f, 0.08f, 0.14f, 0.62f },   /* the dark blue the help rows have always lain on */
        .line     = { 0.6f, 0.85f, 0.95f, 0.75f },
        .line_dim = { 0.45f, 0.6f, 0.7f, 0.55f },
        .face            = MENU_FACE_REAL,
        .heading_face    = MENU_FACE_REAL_BOLD,
        .layer           = RENDER_LAYER_UI,
        .selector        = UI_SELECT_HOLO,
        .frame           = UI_FRAME_FACETED,
        .frame_chamfer   = 14.0f,
        .line_width      = 1.5f,
        .row_numbers     = true,
        .title_effects   = false,
        .heading_strokes = true,
        .corner_label    = true,
    };
}

void ui_theme_neon(UiTheme *theme)
{
    /* The arcade look, value for value as every game had it before the
     * holographic HUD (the tests' recorded titles are drawn in it). */
    *theme = (UiTheme){
        .heading  = { 1.0f, 0.25f, 0.8f, 1.0f },
        .subtitle = { 0.3f, 0.85f, 1.0f, 0.8f },
        .hint     = { 0.3f, 0.6f, 0.8f, 0.7f },
        .item     = { 0.35f, 0.75f, 0.9f, 1.0f },
        .selected = { 1.0f, 0.3f, 0.85f, 1.0f },
        .value    = { 0.3f, 0.9f, 1.0f, 1.0f },
        .bar_off  = { 0.12f, 0.18f, 0.25f, 1.0f },
        .text     = { 0.75f, 0.92f, 1.0f, 1.0f },
        .row      = { 0.55f, 0.9f, 1.0f, 0.9f },
        .empty    = { 0.3f, 0.5f, 0.7f, 0.35f },
        .best     = { 1.0f, 0.82f, 0.3f, 1.0f },
        .warning  = { 1.0f, 0.55f, 0.1f, 1.0f },
        .done     = { 0.3f, 1.0f, 0.6f, 1.0f },
        .locked   = { 0.16f, 0.2f, 0.28f, 1.0f },
        .letter   = { 0.3f, 0.95f, 1.0f, 1.0f },
        .slot     = { 1.0f, 0.85f, 0.3f, 1.0f },
        .panel    = { 0.02f, 0.01f, 0.06f, 0.95f },
        .row_panel = { 0.03f, 0.08f, 0.14f, 0.62f },
        .line     = { 0.3f, 0.85f, 1.0f, 0.8f },   /* (drawn by nothing in this look: no frame, no strokes) */
        .line_dim = { 0.3f, 0.6f, 0.8f, 0.7f },
        .face            = MENU_FACE_DISPLAY,
        .heading_face    = MENU_FACE_DISPLAY,
        .layer           = RENDER_LAYER_SCENE,
        .selector        = UI_SELECT_CHEVRONS,
        .frame           = UI_FRAME_NONE,
        .frame_chamfer   = 0.0f,
        .line_width      = 2.0f,
        .row_numbers     = false,
        .title_effects   = true,
        .heading_strokes = false,
        .corner_label    = false,
    };
}

void ui_faceted_frame(Renderer *r, Vec2 top_left, Vec2 size, float chamfer, float width, Color color)
{
    const float c = SDL_min(chamfer, SDL_min(size.x, size.y) * 0.5f);
    const float x0 = top_left.x, y0 = top_left.y, x1 = x0 + size.x, y1 = y0 + size.y;
    /* The eight corners of the cut rectangle, clockwise from the top edge's
     * left end. A local array: on the stack, gone when the function returns. */
    const Vec2 p[8] = {
        vec2(x0 + c, y0), vec2(x1 - c, y0), vec2(x1, y0 + c), vec2(x1, y1 - c),
        vec2(x1 - c, y1), vec2(x0 + c, y1), vec2(x0, y1 - c), vec2(x0, y0 + c),
    };
    for (int i = 0; i < 8; i++) {
        if (c <= 0.0f && (i % 2) == 1) continue;   /* square corners: the cuts are points, nothing to draw */
        renderer_line(r, p[i], p[(i + 1) % 8], width, color);
    }
}

const UiTheme *ui_theme(void)
{
    if (!theme_made) {
        ui_theme_defaults(&theme_in_use);
#ifdef GAME_UI_THEME
        GAME_UI_THEME(&theme_in_use);   /* the game's own colours for the roles it wants */
#endif
        theme_made = true;
    }
    return &theme_in_use;
}

void ui_theme_set(const UiTheme *theme)
{
    if (theme == NULL) {
        theme_made = false;   /* made again on the next ui_theme() */
        return;
    }
    theme_in_use = *theme;
    theme_made   = true;
}
