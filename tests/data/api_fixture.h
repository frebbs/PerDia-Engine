/* =============================================================================
 * core/api_fixture.h: a made-up header for the API reference's own test
 *
 * Not part of the engine: tests/check_api_index.py reads it with
 * tools/api_index.py and checks what the parser finds. Each piece below is one
 * case the parser must handle; the comment on it says which.
 *
 * Example:
 *     Widget w;
 *     widget_init(&w, 3);
 *
 *     if (widget_ready(&w)) { widget_poke(&w); }
 *
 * A paragraph after the Example is prose again.
 * ============================================================================= */
#ifndef API_FIXTURE_H
#define API_FIXTURE_H

#include <stdbool.h>

/* A forward declaration, defined further down: shown once, with this comment. */
typedef struct Widget Widget;

/* How many widgets a pool holds. */
enum { WIDGET_MAX = 8, WIDGET_NAME_MAX = 16 };   /* both fixed: no malloc */

/* What a widget does when poked. */
typedef void (*WidgetPoke)(Widget *w, int how);

struct Widget {
    int   size;      /* in cells,
                        never 0 */
    bool  active;    /* the pool's flag */
    /* A comment on its own line inside the struct,
     * over two lines. */
    struct {
        float x, y;
    } spot[WIDGET_MAX];
    WidgetPoke poke;   /* BORROWED */
};

/* A comment a blank line away from what follows: it belongs to nothing. */

int widget_orphan(void);

// ---- Making widgets ----

/* Sets a widget up. The first of a group: the two below share this comment. */
void widget_init(Widget *w, int size);
bool widget_ready(const Widget *w);   /* true once it has a size */
void widget_poke(Widget *w);

// Two line comments
// make one comment.
int widget_count(const Widget *pool,
                 int capacity,
                 bool active_only);

/* A static inline function: its body has braces and a ';' in a string. */
static inline const char *widget_label(const Widget *w)
{
    if (w->size > 0) { return "big; {really}"; }
    return "small";
}

#ifdef WIDGET_DEBUG
/* Only in debug builds. */
void widget_dump(const Widget *w);
#else
/* The other branch. */
void widget_quiet(void);
#endif

/* The widgets everyone shares. */
extern Widget widget_pool[WIDGET_MAX];

/* A tuning value as a macro. */
#define WIDGET_SPEED 2.5f   /* cells per second */
#define WIDGET_TEMP(x) ((x) + 1)
#undef WIDGET_TEMP

/* An X-macro list: each line makes an enum constant. */
typedef enum WidgetKind {
#define KIND(id) WIDGET_KIND_##id,
    KIND(ROUND)
    KIND(SQUARE)
#undef KIND
    WIDGET_KIND_COUNT
} WidgetKind;

#endif
