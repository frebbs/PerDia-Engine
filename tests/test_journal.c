/* =============================================================================
 * tests/test_journal.c: the journal (systems/journal.h) and its panel
 * (ui/journal_draw.h), headless
 *
 * The list's rules (an entry added once by its key, a full journal refusing
 * or dropping its oldest, newest-first lists, unread counts), the text
 * round trip (tricky characters, long texts in pieces, a journal inside a
 * bigger file, a damaged file), the reader's place in the panel, and the
 * panel drawn into a collecting renderer (render/renderer.h: no window).
 *
 * Journals are big (about 23 KB each), so the ones here are 'static':
 * kept off the stack.
 * ============================================================================= */

#include "test_common.h"

#include <math.h>   /* NAN, INFINITY */
#include <SDL3/SDL.h>
#include "render/renderer.h"
#include "systems/journal.h"
#include "systems/kvfile.h"   /* kv_appendf, KV_MAX_KEY, KV_MAX_VALUE */
#include "ui/journal_draw.h"

enum { CAT_A, CAT_B, CAT_C };

static Journal g_a, g_b;
static char    g_text[160 * 1024];   /* an encoded journal: room for the worst case */

/* An entry is added once: a second add with its key changes nothing. */
static void test_add_once(void)
{
    journal_init(&g_a, JOURNAL_FULL_REFUSE);
    CHECK(journal_add(&g_a, CAT_A, "met-hex", "HEX", "A man in the hall.", 1.0) == JOURNAL_ADDED);
    CHECK(journal_add(&g_a, CAT_A, "met-hex", "SOMEONE ELSE", "Other words.", 2.0) == JOURNAL_KNOWN);
    CHECK(g_a.count == 1);
    const JournalEntry *e = journal_entry(&g_a, journal_find(&g_a, "met-hex"));
    REQUIRE(e != NULL);
    CHECK(SDL_strcmp(e->title, "HEX") == 0 && e->time == 1.0 && !e->read && !e->done);
    CHECK(journal_add(&g_a, CAT_A, "", "X", "", 0.0) == JOURNAL_BAD);
    CHECK(journal_add(&g_a, CAT_A, NULL, "X", "", 0.0) == JOURNAL_BAD);
    CHECK(journal_add(&g_a, -1, "k", "X", "", 0.0) == JOURNAL_BAD);
    CHECK(journal_add(&g_a, JOURNAL_MAX_CATEGORIES, "k", "X", "", 0.0) == JOURNAL_BAD);
    CHECK(journal_add(&g_a, CAT_B, "no-words", NULL, NULL, 3.0) == JOURNAL_ADDED);
    CHECK(journal_find(&g_a, "nobody") == -1 && journal_entry(&g_a, 5) == NULL && journal_entry(&g_a, -1) == NULL);
    /* A key longer than its room is cut, and still found by the long form. */
    const char *longkey = "a-key-much-longer-than-thirty-one-characters-in-all";
    CHECK(journal_add(&g_a, CAT_B, longkey, "LONG", "", 4.0) == JOURNAL_ADDED);
    CHECK(journal_add(&g_a, CAT_B, longkey, "LONG", "", 4.0) == JOURNAL_KNOWN);
    CHECK(journal_find(&g_a, longkey) == 2);
}

/* Full: refused, or the oldest dropped to make room. */
static void test_full(void)
{
    char key[16];
    journal_init(&g_a, JOURNAL_FULL_REFUSE);
    for (int i = 0; i < JOURNAL_MAX_ENTRIES; i++) {
        SDL_snprintf(key, sizeof key, "e%d", i);
        CHECK(journal_add(&g_a, i % 3, key, key, "", (double)i) == JOURNAL_ADDED);
    }
    CHECK(journal_add(&g_a, CAT_A, "one-more", "", "", 99.0) == JOURNAL_FULL);
    CHECK(g_a.count == JOURNAL_MAX_ENTRIES && journal_find(&g_a, "one-more") == -1 && journal_find(&g_a, "e0") == 0);
    CHECK(journal_add(&g_a, CAT_A, "e5", "", "", 99.0) == JOURNAL_KNOWN);   /* known beats full */

    journal_init(&g_b, JOURNAL_FULL_DROP_OLDEST);
    for (int i = 0; i < JOURNAL_MAX_ENTRIES + 3; i++) {
        SDL_snprintf(key, sizeof key, "e%d", i);
        CHECK(journal_add(&g_b, CAT_A, key, key, "", (double)i) == JOURNAL_ADDED);
    }
    CHECK(g_b.count == JOURNAL_MAX_ENTRIES && g_b.dropped == 3);
    CHECK(journal_find(&g_b, "e0") == -1 && journal_find(&g_b, "e2") == -1 && journal_find(&g_b, "e3") == 0);
    SDL_snprintf(key, sizeof key, "e%d", JOURNAL_MAX_ENTRIES + 2);
    CHECK(journal_find(&g_b, key) == JOURNAL_MAX_ENTRIES - 1);
}

/* Newest first, per category; a change keeps an entry's place. */
static void test_order(void)
{
    journal_init(&g_a, JOURNAL_FULL_REFUSE);
    journal_add(&g_a, CAT_A, "a1", "A1", "", 1.0);
    journal_add(&g_a, CAT_B, "b1", "B1", "", 2.0);
    journal_add(&g_a, CAT_A, "a2", "A2", "", 3.0);
    journal_add(&g_a, CAT_A, "a3", "A3", "", 4.0);
    int list[JOURNAL_MAX_ENTRIES];
    CHECK(journal_list(&g_a, CAT_A, list, JOURNAL_MAX_ENTRIES) == 3);
    CHECK(list[0] == journal_find(&g_a, "a3") && list[1] == journal_find(&g_a, "a2") &&
          list[2] == journal_find(&g_a, "a1"));
    CHECK(journal_list(&g_a, JOURNAL_ANY, list, 2) == 4 && list[0] == 3 && list[1] == 2);   /* counts past 'max' */
    CHECK(journal_list(&g_a, CAT_C, list, JOURNAL_MAX_ENTRIES) == 0);
    CHECK(journal_count(&g_a, CAT_A) == 3 && journal_count(&g_a, CAT_B) == 1 && journal_count(&g_a, JOURNAL_ANY) == 4);
    /* Revise: new words, new time, same place. */
    CHECK(journal_revise(&g_a, "a1", NULL, "Changed.", 9.0));
    CHECK(journal_find(&g_a, "a1") == 0 && SDL_strcmp(g_a.entries[0].title, "A1") == 0);
    CHECK(SDL_strcmp(g_a.entries[0].text, "Changed.") == 0 && g_a.entries[0].time == 9.0);
    CHECK(!journal_revise(&g_a, "nobody", "X", "Y", 0.0));
    /* Complete: done once. */
    CHECK(journal_complete(&g_a, "a2", 10.0));
    CHECK(!journal_complete(&g_a, "a2", 11.0) && g_a.entries[2].done && g_a.entries[2].time == 10.0);
    CHECK(!journal_complete(&g_a, "nobody", 0.0));
}

/* Unread counts, read marks, and changes that make an entry news again. */
static void test_unread(void)
{
    journal_init(&g_a, JOURNAL_FULL_REFUSE);
    journal_add(&g_a, CAT_A, "a1", "A1", "", 1.0);
    journal_add(&g_a, CAT_A, "a2", "A2", "", 2.0);
    journal_add(&g_a, CAT_B, "b1", "B1", "", 3.0);
    CHECK(journal_unread(&g_a, CAT_A) == 2 && journal_unread(&g_a, CAT_B) == 1 && journal_unread(&g_a, JOURNAL_ANY) == 3);
    journal_mark_read(&g_a, journal_find(&g_a, "a2"));
    journal_mark_read(&g_a, 99);   /* ignored */
    CHECK(journal_unread(&g_a, CAT_A) == 1 && journal_unread(&g_a, JOURNAL_ANY) == 2);
    journal_mark_all_read(&g_a, CAT_A);
    CHECK(journal_unread(&g_a, CAT_A) == 0 && journal_unread(&g_a, CAT_B) == 1);
    CHECK(journal_complete(&g_a, "a1", 4.0) && journal_unread(&g_a, CAT_A) == 1);
    journal_mark_all_read(&g_a, JOURNAL_ANY);
    CHECK(journal_unread(&g_a, JOURNAL_ANY) == 0);
    CHECK(journal_revise(&g_a, "b1", "B1 AGAIN", NULL, 5.0) && journal_unread(&g_a, CAT_B) == 1);
    CHECK(journal_add(&g_a, CAT_B, "b1", "X", "", 6.0) == JOURNAL_KNOWN && journal_unread(&g_a, CAT_B) == 1);
}

/* Fills 'j' with entries whose words are as awkward as text gets. */
static void fill_tricky(Journal *j)
{
    char longtext[JOURNAL_MAX_TEXT];
    for (int i = 0; i < JOURNAL_MAX_TEXT - 1; i++) longtext[i] = (char)((i % 7 == 6) ? ' ' : 'a' + i % 26);
    longtext[JOURNAL_MAX_TEXT - 1] = '\0';
    char spaces[JOURNAL_MAX_TEXT];   /* all spaces: every piece starts and ends with one */
    SDL_memset(spaces, ' ', sizeof spaces - 1);
    spaces[sizeof spaces - 1] = '\0';
    char backslashes[JOURNAL_MAX_TEXT];   /* each escaped to two: pieces cut between escapes */
    SDL_memset(backslashes, '\\', sizeof backslashes - 1);
    backslashes[sizeof backslashes - 1] = '\0';
    char controls[40];
    for (int i = 0; i < 31; i++) controls[i] = (char)(i + 1);   /* bytes 1 .. 31 */
    controls[31] = 0x7f;
    controls[32] = ' ';
    controls[33] = '\0';
    journal_init(j, JOURNAL_FULL_REFUSE);
    journal_add(j, CAT_A, "plain", "A TITLE", "Some words.", 0.1);
    journal_add(j, CAT_B, "edges", "  spaces round  ", "  leading and trailing  ", -3.25);
    journal_add(j, CAT_C, "signs", "# not = a [comment]", "a\\b\nnew line\ttab\rcr = # [x]", 1e300);
    journal_add(j, CAT_A, "utf8", "caf\xc3\xa9", "\xe2\x86\x92 arrow \xf0\x9f\x9a\x80", 123456.789);
    journal_add(j, CAT_A, "long", "L", longtext, 2.0 / 3.0);
    journal_add(j, CAT_B, "spaces", " ", spaces, 0.0);
    journal_add(j, CAT_B, "slashes", "\\", backslashes, 5e-324);
    journal_add(j, CAT_C, "controls", controls, controls, 7.0);
    journal_add(j, CAT_C, "key with = and spaces", "", "", 8.0);
    journal_complete(j, "signs", 1e300);
    journal_mark_read(j, journal_find(j, "plain"));
    journal_mark_read(j, journal_find(j, "spaces"));
}

/* Out and back through text: the same journal, byte for byte. */
static void test_round_trip(void)
{
    fill_tricky(&g_a);
    size_t used = 0;
    REQUIRE(journal_encode(&g_a, "log", g_text, sizeof g_text, &used));
    CHECK(used == SDL_strlen(g_text));
    journal_decode(&g_b, "log", g_text, JOURNAL_FULL_REFUSE);
    CHECK(g_b.count == g_a.count);
    CHECK(journal_equal(&g_a, &g_b));
    /* Field by field is the rule; the bytes match too (set_string zeroes the
     * rest of every string, and both were zeroed at init). */
    CHECK(same_bytes(g_a.entries, g_b.entries, sizeof g_a.entries));
    /* Every line is a kvfile line: no value is cut by kv_parse. */
    for (const char *line = g_text; *line != '\0';) {
        const char *eol = SDL_strchr(line, '\n');
        REQUIRE(eol != NULL);   /* every line ends with a new line */
        const char *eq = SDL_strstr(line, " = ");
        CHECK(eq != NULL && eq < eol && eol - (eq + 3) < KV_MAX_VALUE && eq - line < KV_MAX_KEY);
        line = eol + 1;
    }
    /* An empty journal goes out and back empty. */
    journal_init(&g_a, JOURNAL_FULL_REFUSE);
    used = 0;
    CHECK(journal_encode(&g_a, "log", g_text, sizeof g_text, &used));
    journal_decode(&g_b, "log", g_text, JOURNAL_FULL_REFUSE);
    CHECK(g_b.count == 0);
}

/* Time stamps: awkward doubles read back exactly (written and read by one
 * family of functions); one that is not a finite number is never written
 * and never read. */
static void test_times(void)
{
    static const double TIMES[] = { 0.1, 1.0 / 3.0, 1.0e-7, 123456789.12345679, -2.5, 1.0e15 + 0.5 };
    const int n = (int)SDL_arraysize(TIMES);   /* SDL_arraysize: sizeof the array / sizeof one element */
    journal_init(&g_a, JOURNAL_FULL_REFUSE);
    for (int i = 0; i < n; i++) {
        char key[16];
        SDL_snprintf(key, sizeof key, "t%d", i);
        CHECK(journal_add(&g_a, CAT_A, key, "T", "", TIMES[i]) == JOURNAL_ADDED);
    }
    CHECK(journal_add(&g_a, CAT_A, "nan", "T", "", (double)NAN) == JOURNAL_ADDED);
    CHECK(journal_add(&g_a, CAT_A, "inf", "T", "", (double)INFINITY) == JOURNAL_ADDED);
    size_t used = 0;
    REQUIRE(journal_encode(&g_a, "log", g_text, sizeof g_text, &used));
    /* Written as 0, never as the words a printf has for them. */
    CHECK(SDL_strstr(g_text, "log.6.time = 0\n") != NULL && SDL_strstr(g_text, "log.7.time = 0\n") != NULL);
    CHECK(SDL_strstr(g_text, "time = nan") == NULL && SDL_strstr(g_text, "time = inf") == NULL);
    CHECK(SDL_strchr(g_text, ',') == NULL);   /* a decimal POINT, whatever the computer's language */
    journal_decode(&g_b, "log", g_text, JOURNAL_FULL_REFUSE);
    REQUIRE(g_b.count == n + 2);
    for (int i = 0; i < n; i++) CHECK(g_b.entries[i].time == TIMES[i]);
    CHECK(g_b.entries[n].time == 0.0 && g_b.entries[n + 1].time == 0.0);

    /* Read: "nan", "inf" and a number with junk after it leave the stamp 0. */
    const char *text = "log.0.key = a\nlog.0.cat = 0\nlog.0.time = nan\n"
                       "log.1.key = b\nlog.1.cat = 0\nlog.1.time = -inf\n"
                       "log.2.key = c\nlog.2.cat = 0\nlog.2.time = 12x\n"
                       "log.3.key = d\nlog.3.cat = 0\nlog.3.time = 1e999\n"
                       "log.4.key = e\nlog.4.cat = 0\nlog.4.time = 7.25\n";
    journal_decode(&g_b, "log", text, JOURNAL_FULL_REFUSE);
    REQUIRE(g_b.count == 5);
    for (int i = 0; i < 4; i++) CHECK(g_b.entries[i].time == 0.0);
    CHECK(g_b.entries[4].time == 7.25);
}

/* A journal inside a bigger file, next to another journal and other lines;
 * a buffer too small. */
static void test_in_a_save(void)
{
    fill_tricky(&g_a);
    journal_init(&g_b, JOURNAL_FULL_REFUSE);
    journal_add(&g_b, CAT_A, "other", "OTHER", "The second journal.", 1.0);
    size_t used = 0;
    CHECK(kv_appendf(g_text, sizeof g_text, &used, "# a save\nscore = 10\n[settings]\nvolume = 3\n"));
    CHECK(journal_encode(&g_a, "log", g_text, sizeof g_text, &used));
    CHECK(kv_appendf(g_text, sizeof g_text, &used, "[more]\nlogbook = 1\nlog = 2\nlog.x.title = no\n"));
    CHECK(journal_encode(&g_b, "log2", g_text, sizeof g_text, &used));
    static Journal back;
    journal_decode(&back, "log", g_text, JOURNAL_FULL_REFUSE);
    CHECK(journal_equal(&back, &g_a));
    journal_decode(&back, "log2", g_text, JOURNAL_FULL_REFUSE);
    CHECK(journal_equal(&back, &g_b));
    /* Too small: false, and the caller writes nothing. */
    char small[200];
    used = 0;
    CHECK(!journal_encode(&g_a, "log", small, sizeof small, &used));
    CHECK(!journal_encode(&g_a, "", g_text, sizeof g_text, &used));
    /* The worst case fits the size the header gives: a full journal of
     * long titles and texts. */
    char key[16], words[JOURNAL_MAX_TEXT];
    SDL_memset(words, 'w', sizeof words - 1);
    words[sizeof words - 1] = '\0';
    journal_init(&g_a, JOURNAL_FULL_REFUSE);
    for (int i = 0; i < JOURNAL_MAX_ENTRIES; i++) {
        SDL_snprintf(key, sizeof key, "entry-%d", i);
        journal_add(&g_a, CAT_A, key, words, words, (double)i * 0.1);
    }
    used = 0;
    CHECK(journal_encode(&g_a, "log", g_text, sizeof g_text, &used));
    CHECK(used < 32 * 1024);   /* about 29.6 KB */
}

/* A damaged file: gaps, a key twice, an entry with no key, a bad category,
 * numbers past the end, junk; the rest is kept, in order. */
static void test_damaged(void)
{
    const char *text = "log.version = 1\n"
                       "log.0.key = first\nlog.0.cat = 1\nlog.0.title = ONE\n"
                       "log.3.key = second\nlog.3.cat = 0\nlog.3.text = two\nlog.3.text+ =  more\n"
                       "log.4.title = no key\n"
                       "log.5.key = first\nlog.5.cat = 2\n"
                       "log.6.key = badcat\nlog.6.cat = 99\n"
                       "log.900.key = far\nlog.-1.key = neg\nlog.junk = 1\nlog.7.key\nlog.7.unknown = 3\n"
                       "log.8.key = third\nlog.8.time = 2.5\nlog.8.read = 1\nlog.8.done = 1\nlog.8.text = a\\qb\\x4\\\n";
    journal_decode(&g_a, "log", text, JOURNAL_FULL_REFUSE);
    REQUIRE(g_a.count == 3);
    CHECK(SDL_strcmp(g_a.entries[0].key, "first") == 0 && g_a.entries[0].category == 1);
    CHECK(SDL_strcmp(g_a.entries[1].key, "second") == 0 && SDL_strcmp(g_a.entries[1].text, "twomore") == 0);
    CHECK(SDL_strcmp(g_a.entries[2].key, "third") == 0 && g_a.entries[2].time == 2.5);
    CHECK(g_a.entries[2].read && g_a.entries[2].done && SDL_strcmp(g_a.entries[2].text, "aqbx4\\") == 0);
    CHECK(journal_add(&g_a, CAT_A, "fourth", "", "", 0.0) == JOURNAL_ADDED && g_a.count == 4);
    journal_decode(&g_a, "log", NULL, JOURNAL_FULL_REFUSE);
    CHECK(g_a.count == 0);
    CHECK(!journal_decode_kv(&g_a, "log", "logbook", "1") && !journal_decode_kv(&g_a, "log", "other.0.key", "x"));
    CHECK(journal_decode_kv(&g_a, "log", "log.0.key", "x"));
}

/* The reader's place: tabs wrap, the choice stays in the list, the scroll
 * follows it. */
static void test_view(void)
{
    static const JournalTab tabs[] = { { "A", CAT_A }, { "B", CAT_B }, { "ALL", JOURNAL_ANY } };
    char key[16];
    journal_init(&g_a, JOURNAL_FULL_REFUSE);
    for (int i = 0; i < 10; i++) {
        SDL_snprintf(key, sizeof key, "a%d", i);
        journal_add(&g_a, CAT_A, key, key, "", (double)i);
    }
    journal_add(&g_a, CAT_B, "b0", "B0", "", 20.0);
    JournalView v = { 0, 0, 0 };
    journal_view_move(&v, &g_a, tabs, 3, 0, 0, 4);
    CHECK(v.tab == 0 && v.selected == 0 && v.scroll == 0);
    CHECK(journal_view_selected(&v, &g_a, tabs, 3) == journal_find(&g_a, "a9"));   /* the newest */
    journal_view_move(&v, &g_a, tabs, 3, 0, 5, 4);
    CHECK(v.selected == 5 && v.scroll == 2);
    CHECK(journal_view_selected(&v, &g_a, tabs, 3) == journal_find(&g_a, "a4"));
    journal_view_move(&v, &g_a, tabs, 3, 0, 50, 4);
    CHECK(v.selected == 9 && v.scroll == 6);
    journal_view_move(&v, &g_a, tabs, 3, 0, -8, 4);
    CHECK(v.selected == 1 && v.scroll == 1);
    journal_view_move(&v, &g_a, tabs, 3, -1, 0, 4);   /* left from the first: the last tab */
    CHECK(v.tab == 2 && v.selected == 0 && v.scroll == 0);
    CHECK(journal_view_selected(&v, &g_a, tabs, 3) == journal_find(&g_a, "b0"));
    journal_view_move(&v, &g_a, tabs, 3, 2, 3, 4);   /* two right: tab B, one entry */
    CHECK(v.tab == 1 && v.selected == 0);
    v.tab = 7;   /* out of range: put back */
    journal_view_move(&v, &g_a, tabs, 3, 0, 0, 4);
    CHECK(v.tab == 0);
    journal_init(&g_b, JOURNAL_FULL_REFUSE);
    journal_view_move(&v, &g_b, tabs, 3, 0, 1, 4);
    CHECK(v.selected == 0 && journal_view_selected(&v, &g_b, tabs, 3) == -1);
    journal_view_move(&v, &g_b, NULL, 0, 1, 1, 4);
    CHECK(v.tab == 0 && v.selected == 0 && v.scroll == 0);
    const JournalPanelStyle st = journal_panel_style_default();
    CHECK(journal_panel_rows(&st, vec2(1200.0f, 600.0f)) >= 5 && journal_panel_rows(&st, vec2(100.0f, 10.0f)) == 1);
}

/* Draws the panel into a collecting renderer; returns how many vertices. */
static Uint32 draw_panel(const Journal *j, const JournalView *v, Vec2 *lo, Vec2 *hi)
{
    static Renderer r;
    static Vertex buffer[RENDERER_MAX_VERTICES];
    static const JournalTab tabs[] = { { "OBJECTIVES", CAT_A }, { "STORY", CAT_B }, { "PEOPLE", CAT_C } };
    const JournalPanelStyle st = journal_panel_style_default();
    renderer_begin_collect(&r, buffer, RENDERER_MAX_VERTICES);
    journal_panel_draw(&r, j, v, tabs, 3, vec2(960.0f, 600.0f), vec2(1400.0f, 700.0f), &st);
    Uint32 count = 0;
    renderer_collected(&r, &count);
    CHECK(renderer_stats(&r).dropped == 0);
    renderer_vertex_bounds(&r, 0, count, lo, hi);
    return count;
}

/* The panel draws inside its rectangle (with its glow), more with more to say. */
static void test_draw(void)
{
    Vec2 lo, hi;
    journal_init(&g_a, JOURNAL_FULL_REFUSE);
    const JournalView v = { 0, 0, 0 };
    const Uint32 empty = draw_panel(&g_a, &v, &lo, &hi);
    CHECK(empty > 0);
    fill_tricky(&g_a);
    char key[16];
    for (int i = 0; i < 30; i++) {   /* more than fit: the list scrolls */
        SDL_snprintf(key, sizeof key, "extra-%d", i);
        journal_add(&g_a, CAT_A, key, "AN ENTRY WITH A TITLE LONGER THAN THE LIST IS WIDE", "WORDS", (double)i);
    }
    const Uint32 full = draw_panel(&g_a, &v, &lo, &hi);
    CHECK(full > empty);
    const float margin = 40.0f;   /* the neon glow reaches a little past a line */
    CHECK(lo.x >= 960.0f - 700.0f - margin && hi.x <= 960.0f + 700.0f + margin);
    CHECK(lo.y >= 600.0f - 350.0f - margin && hi.y <= 600.0f + 350.0f + margin);
    /* The long text of entry "long" wraps inside the panel too. */
    JournalView at_long = { 0, 0, 0 };
    int list[JOURNAL_MAX_ENTRIES];
    const int n = journal_list(&g_a, CAT_A, list, JOURNAL_MAX_ENTRIES);
    for (int k = 0; k < n; k++) {
        if (list[k] == journal_find(&g_a, "long")) at_long.selected = k;
    }
    at_long.scroll = at_long.selected;
    CHECK(draw_panel(&g_a, &at_long, &lo, &hi) > empty);
    CHECK(hi.x <= 960.0f + 700.0f + margin && hi.y <= 600.0f + 350.0f + margin);
}

int main(void)
{
    test_add_once();
    test_full();
    test_order();
    test_unread();
    test_round_trip();
    test_times();
    test_in_a_save();
    test_damaged();
    test_view();
    test_draw();
    return test_finish();
}
