/* =============================================================================
 * game/scene_draw.c: a frame of the labs (world_draw, see world.h)
 *
 * Three layers, drawn in this order so the later ones cover the earlier
 * (the 2D batch has no depth buffer: what is drawn last is on top):
 *   1. the open lab's own picture (lab_draw), in the 1920 x 1080 screen's
 *      units or through a 3D view of its own;
 *   2. (in the interface layer, render/layer.h) the header strip along the top: "LAB 1/29  HELLO", the line about it,
 *      and the keys that move between labs. Drawn after the lab so a lab
 *      can never hide which lab it is;
 *   3. the lab list, when it is open: a veil over everything, and the rows.
 * Drawing only READS the World ('const World *').
 * ============================================================================= */

#include "game/world.h"

#include <stdio.h>   /* snprintf */
#include <SDL3/SDL.h>
#include "core/config.h"
#include "core/tuning.h"
#include "render/layer.h"
#include "render/font.h"
#include "render/neon.h"

/* Colours: art direction, so they stay in code. */
static const Color TITLE_COLOR = { 0.3f, 0.9f, 1.0f, 1.0f };
static const Color LINE_COLOR  = { 0.6f, 0.75f, 0.9f, 1.0f };
static const Color KEYS_COLOR  = { 1.0f, 0.85f, 0.3f, 0.9f };
static const Color HOT         = { 1.0f, 0.3f, 0.85f, 1.0f };

static void draw_header(const World *w, Renderer *r)
{
    const float width = (float)GAME_WIDTH, m = tune.header_margin;
    renderer_rect(r, vec2(width * 0.5f, tune.header_height * 0.5f), width, tune.header_height, (Color){ 0, 0, 0, tune.header_alpha });
    renderer_line(r, vec2(0.0f, tune.header_height), vec2(width, tune.header_height), 2.0f, color_scale(TITLE_COLOR, 0.5f));
    const LabDef *info = lab_def(w->lab);
    char text[96];   /* a local array: snprintf never writes past 'sizeof text' bytes */
    snprintf(text, sizeof text, "LAB %d/%d  %s", w->lab + 1, lab_count(), info->title);
    font_draw_text(r, text, vec2(m, tune.header_title_y), tune.header_title_size, FONT_ALIGN_LEFT, TITLE_COLOR);
    font_draw_text(r, info->line, vec2(m, tune.header_line_y), tune.header_line_size, FONT_ALIGN_LEFT, LINE_COLOR);
    font_draw_text(r, "TAB NEXT  PGUP BACK  L LIST", vec2(width - m, tune.header_title_y + tune.header_title_size * 0.2f),
                   tune.header_line_size, FONT_ALIGN_RIGHT, KEYS_COLOR);
    if (w->lab_pinned) font_draw_text(r, "PINNED", vec2(width - m, tune.header_line_y), tune.header_line_size, FONT_ALIGN_RIGHT, HOT);
    else if (w->lab_group != LAB_NONE) {   /* NEXT and PREVIOUS stay inside one group */
        char group[48];
        snprintf(group, sizeof group, "GROUP %s", lab_group_name(w->lab_group));
        for (char *c = group; *c != '\0'; c++) *c = (char)SDL_toupper(*c);
        font_draw_text(r, group, vec2(width - m, tune.header_line_y), tune.header_line_size, FONT_ALIGN_RIGHT, HOT);
    }
}

/* The list: a veil, a heading, the groups' headings with their labs under
 * them (the cursor's row framed) from the World's own scroll (world_list_first_row: the same number the
 * pointer's row is worked out from), and the keys at the bottom. */
static void draw_list(const World *w, Renderer *r)
{
    const float cx = (float)GAME_WIDTH * 0.5f, cy = (float)GAME_HEIGHT * 0.5f;
    const float left = cx - tune.list_width * 0.5f, h = tune.list_row_height;
    renderer_rect(r, vec2(cx, cy), (float)GAME_WIDTH, (float)GAME_HEIGHT, (Color){ 0, 0, 0, 0.75f });
    font_draw_text(r, "THE LABS", vec2(cx, tune.list_top - h * 1.6f), tune.list_text_size * 1.4f, FONT_ALIGN_CENTER, TITLE_COLOR);
    const int first = world_list_first_row(w);
    for (int row = 0; row < tune.list_rows && first + row < lab_list_count(); row++) {
        const LabListRow entry = lab_list_row(first + row);
        const float top = tune.list_top + (float)row * h;
        char text[48];
        if (entry.lab == LAB_NONE) {   /* a group's heading: its name and how many labs it has */
            snprintf(text, sizeof text, "%s  (%d)", lab_group_name(entry.group), entry.group_size);
            for (char *c = text; *c != '\0'; c++) *c = (char)SDL_toupper(*c);
            font_draw_text(r, text, vec2(left + 20.0f, top + (h - tune.list_text_size) * 0.5f), tune.list_text_size, FONT_ALIGN_LEFT, KEYS_COLOR);
            renderer_line(r, vec2(left, top + h - 3.0f), vec2(left + tune.list_width, top + h - 3.0f), 1.5f, color_scale(KEYS_COLOR, 0.35f));
            continue;
        }
        const LabDef *info = lab_def(entry.lab);
        const bool here = first + row == w->list_cursor;
        if (here) neon_panel(r, vec2(cx, top + h * 0.5f), vec2(tune.list_width, h - 6.0f), HOT, 0.15f);
        snprintf(text, sizeof text, "%d", entry.lab + 1);
        font_draw_text(r, text, vec2(left + 20.0f, top + (h - tune.list_text_size) * 0.5f), tune.list_text_size, FONT_ALIGN_LEFT, LINE_COLOR);
        font_draw_text(r, info->title, vec2(left + 90.0f, top + (h - tune.list_text_size) * 0.5f), tune.list_text_size,
                       FONT_ALIGN_LEFT, here ? HOT : TITLE_COLOR);
        font_draw_text(r, info->line, vec2(left + 400.0f, top + (h - tune.list_line_size) * 0.5f), tune.list_line_size,
                       FONT_ALIGN_LEFT, LINE_COLOR);
    }
    const float bottom = tune.list_top + (float)SDL_min(tune.list_rows, lab_list_count()) * h + h;
    font_draw_text(r, "UP DOWN OR POINT: CHOOSE   FIRE OR CLICK: OPEN   L OR BACKSPACE: CLOSE", vec2(cx, bottom),
                   tune.list_line_size * 1.2f, FONT_ALIGN_CENTER, KEYS_COLOR);
}

void world_draw(const World *w, Renderer *r, const Art *art, Uint64 ui_tick, float alpha)
{
    (void)art;       /* vectors only */
    (void)ui_tick;
    /* While the list is open the lab waits: drawn as it stood at its last tick. */
    lab_draw(w->lab, &w->lab_state, r, w->list_open ? 1.0f : alpha, w->lab_time);
    /* The header and the list are the interface: its layer, so a saved frame
     * takes the lab alone unless PERDIA_SNAP_HUD asks for them (render/layer.h). */
    const RenderLayer before = renderer_set_layer(r, RENDER_LAYER_UI);
    draw_header(w, r);
    if (w->list_open) draw_list(w, r);
    renderer_set_layer(r, before);
}
