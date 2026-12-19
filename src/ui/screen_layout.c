/* =============================================================================
 * ui/screen_layout.c: the table of a screen's parts (see screen_layout.h)
 *
 * The table's own functions: making a part, adding, finding, removing and
 * reordering. Pure: no renderer, no theme, nothing but the arrays inside
 * the ScreenLayout. The drawing is in ui/screen_layout_draw.c.
 *
 * A ScreenLayout is an array with a count, the plainest list C has: adding
 * writes parts[count] and counts up; removing or moving a part shifts the
 * ones after it with SDL_memmove, which (unlike SDL_memcpy) is right when
 * the bytes moved from and to overlap, as they do inside one array.
 * ============================================================================= */

#include "ui/screen_layout.h"

#include <SDL3/SDL.h>
#include "core/config.h"   /* GAME_WIDTH, GAME_HEIGHT */
#include "ui/theme.h"      /* screen_part: the theme's face and layer */

void screen_layout_clear(ScreenLayout *l)
{
    SDL_memset(l, 0, sizeof *l);   /* sizeof *l: the whole struct's bytes, the padding between fields too */
}

ScreenFace screen_face_of(MenuFace face)
{
    switch (face) {
    case MENU_FACE_READING:   return SCREEN_FACE_READING;
    case MENU_FACE_ROUND:     return SCREEN_FACE_ROUND;
    case MENU_FACE_REAL:      return SCREEN_FACE_REAL;
    case MENU_FACE_REAL_BOLD: return SCREEN_FACE_REAL_BOLD;
    case MENU_FACE_DISPLAY:
    default:                  return SCREEN_FACE_DISPLAY;
    }
}

ScreenPart screen_part(ScreenPartKind kind, int id, HudAnchor anchor, Vec2 offset, float size)
{
    ScreenPart p;
    SDL_memset(&p, 0, sizeof p);   /* zeroed whole first: two parts made alike are then alike byte for byte */
    p.kind = kind;
    p.id = id;
    p.anchor = anchor;
    p.offset = offset;
    p.size = size;
    p.align = hud_align(anchor);
    switch (kind) {
    case SCREEN_PART_HEADING:
    case SCREEN_PART_RULE:
        p.words.role = SCREEN_ROLE_HEADING;
        p.words.lit = true;
        break;
    case SCREEN_PART_HINT:
        p.words.role = SCREEN_ROLE_HINT;
        break;
    case SCREEN_PART_TEXT:
    case SCREEN_PART_PANEL:   /* its frame */
        p.words.role = SCREEN_ROLE_SUBTITLE;
        break;
    case SCREEN_PART_VEIL:    /* black, half see-through, until the caller says otherwise */
        p.words.role = SCREEN_ROLE_OWN;
        p.words.color = (Color){ 0.0f, 0.0f, 0.0f, 0.5f };
        break;
    default:
        break;   /* the other kinds have no words of their own to colour */
    }
    /* The parts with words take the theme's face and layer (the display face in the scene, by default). */
    const UiTheme *t = ui_theme();
    if (kind == SCREEN_PART_HEADING || kind == SCREEN_PART_TEXT || kind == SCREEN_PART_MENU || kind == SCREEN_PART_HINT) {
        p.words.face = screen_face_of(kind == SCREEN_PART_HEADING ? t->heading_face : t->face);
        p.words.layer = t->layer;
    }
    return p;
}

void screen_part_set_text(ScreenPart *part, const char *text)
{
    /* SDL_strlcpy copies at most 'size - 1' characters and always ends the
     * copy with '\0': a longer text is cut, never written past the array. */
    SDL_strlcpy(part->text, text != NULL ? text : "", sizeof part->text);
}

int screen_layout_add(ScreenLayout *l, const ScreenPart *part)
{
    if (l->count >= SCREEN_PARTS_MAX) return -1;
    SDL_memcpy(&l->parts[l->count], part, sizeof *part);
    return l->count++;   /* the index it was written at; then one more part */
}

int screen_layout_find(const ScreenLayout *l, ScreenPartKind kind, int id)
{
    for (int i = 0; i < l->count; i++) {
        if (l->parts[i].kind == kind && (id < 0 || l->parts[i].id == id)) return i;
    }
    return -1;
}

ScreenPart *screen_layout_part(ScreenLayout *l, ScreenPartKind kind, int id)
{
    const int i = screen_layout_find(l, kind, id);
    return i >= 0 ? &l->parts[i] : NULL;   /* the address of an element: a pointer into the caller's layout */
}

bool screen_layout_remove(ScreenLayout *l, int index)
{
    if (index < 0 || index >= l->count) return false;
    /* The parts after it, each one place down. (size_t): a count of bytes. */
    SDL_memmove(&l->parts[index], &l->parts[index + 1], (size_t)(l->count - index - 1) * sizeof l->parts[0]);
    l->count--;
    SDL_memset(&l->parts[l->count], 0, sizeof l->parts[0]);   /* the freed place: zero again, as in a cleared layout */
    return true;
}

bool screen_layout_move(ScreenLayout *l, int from, int to)
{
    if (from < 0 || from >= l->count || to < 0 || to >= l->count) return false;
    if (from == to) return true;
    ScreenPart moved;   /* a copy on the stack while the others shift over its place */
    SDL_memcpy(&moved, &l->parts[from], sizeof moved);
    if (from < to) {
        SDL_memmove(&l->parts[from], &l->parts[from + 1], (size_t)(to - from) * sizeof l->parts[0]);
    } else {
        SDL_memmove(&l->parts[to + 1], &l->parts[to], (size_t)(from - to) * sizeof l->parts[0]);
    }
    SDL_memcpy(&l->parts[to], &moved, sizeof moved);
    return true;
}

Vec2 screen_part_place(const ScreenPart *part)
{
    const Vec2 at = hud_place(part->anchor, 0.0f, 0.0f);
    return vec2(at.x + part->offset.x, at.y + part->offset.y);
}

ScreenBox screen_part_box(const ScreenPart *part)
{
    if (part->kind == SCREEN_PART_VEIL && (part->width <= 0.0f || part->height <= 0.0f)) {
        const ScreenBox screen = { 0.0f, 0.0f, (float)GAME_WIDTH, (float)GAME_HEIGHT };
        return screen;
    }
    const Vec2 at = screen_part_place(part);
    const ScreenBox box = { at.x - part->width * 0.5f, at.y - part->height * 0.5f, part->width, part->height };
    return box;
}

bool screen_sounds_add(ScreenSounds *s, SfxId id, float volume, float pan)
{
    if (s->count < 0 || s->count >= SCREEN_SOUNDS_MAX || (int)id < 0 || id >= SFX_COUNT) return false;
    ScreenSound *slot = &s->sound[s->count++];   /* the next free entry, inside the caller's struct */
    slot->id     = id;
    slot->volume = SDL_clamp(volume, 0.0f, 1.0f);
    slot->pan    = SDL_clamp(pan, -1.0f, 1.0f);
    return true;
}
