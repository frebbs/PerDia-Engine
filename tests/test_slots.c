/* =============================================================================
 * tests/test_slots.c: save slots (systems/slots.h), with no window
 *
 * The pure half is tested on strings in memory: named values, labels and
 * ids made safe for the file, the text and back, damaged and newer texts
 * refused whole, summaries and "Continue".
 * The file half is tested in a folder of its own next to the test program
 * (made and emptied here), so the tests never touch a player's saves; and
 * once with no folder at all, as an unattended run has.
 * ============================================================================= */

#include <math.h>   /* NAN */
#include <stdio.h>
#include <string.h>
#include <SDL3/SDL.h>
#include "core/paths.h"
#include "systems/slots.h"
#include "test_common.h"

enum { GAME_VERSION = 2 };

/* Two SlotData are equal if every field is (memcmp would also compare a
 * double's bytes, which two equal numbers need not share: 0.0 and -0.0). */
static bool slots_equal(const SlotData *a, const SlotData *b)
{
    if (a->play_time != b->play_time || a->saved_at != b->saved_at || a->version != b->version ||
        a->act != b->act || a->value_count != b->value_count || a->string_count != b->string_count || strcmp(a->label, b->label) != 0 ||
        strcmp(a->scene, b->scene) != 0 || strcmp(a->checkpoint, b->checkpoint) != 0) {
        return false;
    }
    for (int i = 0; i < a->value_count && i < SLOT_MAX_VALUES; i++) {
        if (strcmp(a->values[i].name, b->values[i].name) != 0 || a->values[i].value != b->values[i].value) return false;
    }
    for (int i = 0; i < a->string_count && i < SLOT_MAX_STRINGS; i++) {
        if (strcmp(a->strings[i].name, b->strings[i].name) != 0 || strcmp(a->strings[i].text, b->strings[i].text) != 0) return false;
    }
    return true;
}

/* A slot with a bit of everything in it. */
static void fill(SlotData *d)
{
    slot_data_clear(d, GAME_VERSION);
    slot_data_set_text(d->label, sizeof d->label, "1.3 THE WARNING");
    CHECK(slot_data_set_id(d->scene, sizeof d->scene, "1.3"));
    CHECK(slot_data_set_id(d->checkpoint, sizeof d->checkpoint, "desk"));
    d->act = 1;
    d->play_time = 245.25;
    d->saved_at = 1764547200LL * 1000LL;   /* a stamp in milliseconds: past 32 bits */
    CHECK(slot_data_set(d, "hex_sent_harshly", 1));
    CHECK(slot_data_set(d, "coins", -12));
    CHECK(slot_data_set(d, "door.east", 0));
}

static void test_values(void)
{
    SlotData d;
    slot_data_clear(&d, GAME_VERSION);
    CHECK(d.version == GAME_VERSION && d.value_count == 0);
    CHECK(slot_data_get(&d, "lamp", 7) == 7);   /* missing: the fallback */
    CHECK(slot_data_set(&d, "lamp", 1));
    CHECK(slot_data_get(&d, "lamp", 7) == 1);
    CHECK(slot_data_set(&d, "lamp", 0) && d.value_count == 1);   /* set again: the same entry */
    CHECK(slot_data_add(&d, "coins", 3) == 3);
    CHECK(slot_data_add(&d, "coins", 2) == 5 && d.value_count == 2);

    /* Names: letters, digits, _ . - only; not empty; not too long. */
    CHECK(slot_name_ok("a.b-c_9"));
    CHECK(!slot_name_ok("") && !slot_name_ok(NULL) && !slot_name_ok("has space") && !slot_name_ok("x=1"));
    char long_name[SLOT_NAME_LEN + 1];
    memset(long_name, 'n', sizeof long_name - 1);
    long_name[SLOT_NAME_LEN] = '\0';
    CHECK(!slot_name_ok(long_name));
    long_name[SLOT_NAME_LEN - 1] = '\0';   /* SLOT_NAME_LEN-1 chars: just fits */
    CHECK(slot_name_ok(long_name));
    CHECK(!slot_data_set(&d, "bad name", 1) && d.value_count == 2);

    /* The table fills up, and then refuses new names but not old ones. */
    for (int i = d.value_count; i < SLOT_MAX_VALUES; i++) {
        char name[16];
        snprintf(name, sizeof name, "v%d", i);
        CHECK(slot_data_set(&d, name, i));
    }
    CHECK(!slot_data_set(&d, "one_more", 1));
    CHECK(slot_data_add(&d, "one_more", 4) == 0);   /* refused: unchanged */
    CHECK(slot_data_set(&d, "lamp", 9) && slot_data_get(&d, "lamp", 0) == 9);

    /* Text fields: control chars become spaces, the ends are trimmed, cut to fit. */
    char label[8];
    slot_data_set_text(label, sizeof label, "  a\nb  ");
    CHECK(strcmp(label, "a b") == 0);
    slot_data_set_text(label, sizeof label, "ABCDEFGHIJ");
    CHECK(strcmp(label, "ABCDEFG") == 0);
    slot_data_set_text(label, sizeof label, NULL);
    CHECK(label[0] == '\0');
}

/* Whatever text a game hands slot_data_set_text (the label) and
 * slot_data_set_id (scene, checkpoint), the slot it makes can be written
 * and reads back the same: an accent, a space in an id, control characters,
 * a text too long. "CAF\xC3\x89" is CAFE with an acute accent in UTF-8 (two
 * bytes for the last letter), written as escapes so this file stays ASCII. */
static void test_text_fields(void)
{
    static const struct { const char *in, *label, *id; } CASES[] = {
        { "CAF\xC3\x89", "CAF?", "CAF_" },               /* UTF-8: one sign for the two bytes */
        { "CAF\xC9", "CAF?", "CAF_" },                   /* the same letter as one byte (Latin-1) */
        { "the hall", "the hall", "the_hall" },
        { "  two  ends  ", "two  ends", "two__ends" },
        { "\x7f lead", "lead", "lead" },                 /* a control character in front, then a space */
        { "a\tb\nc", "a b c", "a_b_c" },
        { "key=value #x", "key=value #x", "key_value__x" },
        { "\xC3\x89", "?", "_" },
        { "\x80\x80", "", "" },                          /* stray continuation bytes: nothing left */
        { "", "", "" },
        { "   ", "", "" },
        { "1.3", "1.3", "1.3" },
        { "0123456789012345678901234567890123456789012345678901234567890123456789",
          "01234567890123456789012345678901234567890123456", "0123456789012345678901234567890" },
    };
    for (size_t i = 0; i < sizeof CASES / sizeof CASES[0]; i++) {
        SlotData a, b;
        slot_data_clear(&a, GAME_VERSION);
        slot_data_set_text(a.label, sizeof a.label, CASES[i].in);
        const bool same_scene = slot_data_set_id(a.scene, sizeof a.scene, CASES[i].in);
        const bool same_point = slot_data_set_id(a.checkpoint, sizeof a.checkpoint, CASES[i].in);
        if (strcmp(a.label, CASES[i].label) != 0 || strcmp(a.scene, CASES[i].id) != 0) {
            fprintf(stderr, "  text case %zu: label '%s', scene '%s'\n", i, a.label, a.scene);
        }
        CHECK(strcmp(a.label, CASES[i].label) == 0);
        CHECK(strcmp(a.scene, CASES[i].id) == 0 && strcmp(a.checkpoint, CASES[i].id) == 0);
        /* true exactly when the id stored is the text given */
        CHECK(same_scene == (strcmp(CASES[i].in, CASES[i].id) == 0) && same_point == same_scene);
        CHECK(a.scene[0] == '\0' || slot_name_ok(a.scene));
        /* The slot encodes, and decodes to the same fields. */
        char text[SLOT_TEXT_MAX];
        CHECK(slot_encode(&a, text, (int)sizeof text) > 0);
        slot_data_clear(&b, 0);
        CHECK(slot_decode(&b, text, GAME_VERSION) == SLOT_OK && slots_equal(&a, &b));
    }
    /* The unused tail of a field is zeroed (equal slots are equal bytes),
     * NULL gives "", and an id never outgrows a name whatever the array. */
    char wide[SLOT_NAME_LEN + 8];
    memset(wide, 'x', sizeof wide);
    CHECK(!slot_data_set_id(wide, sizeof wide, "0123456789012345678901234567890123456789"));
    CHECK(strlen(wide) == SLOT_NAME_LEN - 1 && slot_name_ok(wide));
    CHECK(slot_data_set_id(wide, sizeof wide, NULL) && wide[0] == '\0' && wide[SLOT_NAME_LEN - 1] == '\0');
    CHECK(!slot_data_set_id(NULL, 4, "x") && !slot_data_set_id(wide, 0, "x"));
}

static void test_round_trip(void)
{
    SlotData a, b;
    fill(&a);
    char text[SLOT_TEXT_MAX];
    const int len = slot_encode(&a, text, (int)sizeof text);
    CHECK(len > 0 && (size_t)len == strlen(text));
    CHECK(strstr(text, "label = 1.3 THE WARNING\n") != NULL);
    CHECK(strstr(text, "play_time = 245.25\n") != NULL);
    CHECK(strstr(text, "value.coins = -12\n") != NULL);
    CHECK(strstr(text, "saved_at = 1764547200000\n") != NULL);
    slot_data_clear(&b, 0);
    CHECK(slot_decode(&b, text, GAME_VERSION) == SLOT_OK);
    CHECK(slots_equal(&a, &b));   /* every field read back as written */

    /* A slot full of values still fits SLOT_TEXT_MAX. */
    for (int i = a.value_count; i < SLOT_MAX_VALUES; i++) {
        char name[SLOT_NAME_LEN];
        /* snprintf returns the length it WANTED: as long as the array or more means the name was cut. */
        const int wanted = snprintf(name, sizeof name, "a_long_flag_name_number_%04d", i);
        CHECK(wanted > 0 && wanted < (int)sizeof name);
        CHECK(slot_data_set(&a, name, -2000000000));
    }
    slot_data_set_text(a.label, sizeof a.label, "A LABEL AS LONG AS THE FIELD ALLOWS IT TO BE OK");
    CHECK(slot_encode(&a, text, (int)sizeof text) > 0);
    CHECK(slot_decode(&b, text, GAME_VERSION) == SLOT_OK && slots_equal(&a, &b));

    /* Too small a buffer: -1 and "". */
    char tiny[32] = "junk";
    CHECK(slot_encode(&a, tiny, (int)sizeof tiny) == -1 && tiny[0] == '\0');

    /* What the text cannot carry is refused, not written wrongly. */
    fill(&a);
    a.label[0] = ' ';
    CHECK(slot_encode(&a, text, (int)sizeof text) == -1);
    fill(&a);
    a.label[3] = '\n';
    CHECK(slot_encode(&a, text, (int)sizeof text) == -1);
    fill(&a);
    a.play_time = -1.0;
    CHECK(slot_encode(&a, text, (int)sizeof text) == -1);
    fill(&a);
    SDL_strlcpy(a.scene, "a b", sizeof a.scene);
    CHECK(slot_encode(&a, text, (int)sizeof text) == -1);
    fill(&a);
    a.label[2] = (char)0xC9;   /* a byte past ASCII put there by hand, not by slot_data_set_text */
    CHECK(slot_encode(&a, text, (int)sizeof text) == -1);
    fill(&a);
    a.saved_at = -1;           /* a stamp out of range */
    CHECK(slot_encode(&a, text, (int)sizeof text) == -1);
    a.saved_at = 4000000000000000001LL;
    CHECK(slot_encode(&a, text, (int)sizeof text) == -1);
    a.saved_at = 4000000000000000000LL;   /* the largest stamp goes out and back */
    CHECK(slot_encode(&a, text, (int)sizeof text) > 0);
    CHECK(slot_decode(&b, text, GAME_VERSION) == SLOT_OK && b.saved_at == a.saved_at);
    fill(&a);
    SDL_strlcpy(a.values[1].name, a.values[0].name, sizeof a.values[1].name);   /* the same name twice */
    CHECK(slot_encode(&a, text, (int)sizeof text) == -1);
}

/* Decodes 'text' into a slot that already holds something; checks the
 * status, and that a refusal left the slot alone. */
static void expect(const char *text, SlotStatus want)
{
    SlotData before, d;
    fill(&before);
    fill(&d);
    const SlotStatus got = slot_decode(&d, text, GAME_VERSION);
    if (got != want) fprintf(stderr, "  decoding gave %d, not %d, for:\n%s\n", (int)got, (int)want, text);
    CHECK(got == want);
    if (want != SLOT_OK) CHECK(slots_equal(&before, &d));
}

/* The good text with 'from' replaced by 'to' (once). */
static void expect_edit(const char *good, const char *from, const char *to, SlotStatus want)
{
    char text[SLOT_TEXT_MAX];
    const char *at = strstr(good, from);
    REQUIRE(at != NULL);
    const size_t head = (size_t)(at - good);
    snprintf(text, sizeof text, "%.*s%s%s", (int)head, good, to, at + strlen(from));
    expect(text, want);
}

static void test_damage(void)
{
    SlotData a;
    fill(&a);
    char good[SLOT_TEXT_MAX];
    REQUIRE(slot_encode(&a, good, (int)sizeof good) > 0);
    expect(good, SLOT_OK);

    expect("", SLOT_DAMAGED);
    expect("garbage\n\x01\x02 nothing = here\n", SLOT_DAMAGED);
    CHECK(slot_decode(&a, NULL, GAME_VERSION) == SLOT_DAMAGED);

    /* Cut short anywhere: "end = 1" (or another key) is missing. */
    for (size_t cut = 0; cut + 2 < strlen(good); cut += 7) {
        char text[SLOT_TEXT_MAX];
        snprintf(text, sizeof text, "%.*s", (int)cut, good);
        expect(text, SLOT_DAMAGED);
    }
    expect_edit(good, "end = 1", "end = 0", SLOT_DAMAGED);
    expect_edit(good, "act = 1", "act = one", SLOT_DAMAGED);
    expect_edit(good, "play_time = 245.25", "play_time = nan", SLOT_DAMAGED);
    expect_edit(good, "play_time = 245.25", "play_time = 1e300", SLOT_DAMAGED);
    expect_edit(good, "play_time = 245.25", "play_time = -3", SLOT_DAMAGED);
    expect_edit(good, "saved_at = 1764547200000", "saved_at = soon", SLOT_DAMAGED);
    expect_edit(good, "saved_at = 1764547200000", "saved_at = -5", SLOT_DAMAGED);
    expect_edit(good, "saved_at = 1764547200000", "saved_at = 4000000000000000001", SLOT_DAMAGED);
    expect_edit(good, "saved_at = 1764547200000", "saved_at = 99999999999999999999999999", SLOT_DAMAGED);   /* past 64 bits */
    /* Lines that are not "key = value" between sound ones: kv_parse skips
     * them, and a slot counts each as damage. */
    expect_edit(good, "act = 1", "act = 1\ngarbage", SLOT_DAMAGED);
    expect_edit(good, "act = 1", "\x01\x02\x03\nact = 1", SLOT_DAMAGED);
    expect_edit(good, "act = 1", "act = 1\n= 5", SLOT_DAMAGED);            /* no key */
    expect_edit(good, "act = 1", "act = 1\n[half a section", SLOT_DAMAGED);
    expect_edit(good, "end = 1\n", "end = 1\ntrailing junk\n", SLOT_DAMAGED);
    /* A value too long to be read whole (kv_parse cuts it at KV_MAX_VALUE-1
     * characters): here the cut would leave a sound number, 159 zeros and
     * then nothing of the "7" after them. */
    char long_act[400];
    snprintf(long_act, sizeof long_act, "act = %0*d7", 200, 0);   /* "act = ", 200 zeros (a 0 printed 200 wide), "7" */
    expect_edit(good, "act = 1", long_act, SLOT_DAMAGED);
    /* Empty lines and comments are not damage. */
    expect_edit(good, "act = 1", "\n   \n# a note\r\nact = 1", SLOT_OK);
    expect_edit(good, "value.coins = -12", "value.coins = 99999999999", SLOT_DAMAGED);
    expect_edit(good, "value.coins = -12", "value.lamp = 1\nvalue.lamp = 2", SLOT_DAMAGED);   /* a name twice */
    expect_edit(good, "act = 1", "act = 1\nact = 2", SLOT_DAMAGED);                         /* a key twice */
    expect_edit(good, "act = 1", "act = 1\nmystery = 4", SLOT_DAMAGED);                     /* a key never written */
    expect_edit(good, "act = 1", "[section]\nact = 1", SLOT_DAMAGED);
    expect_edit(good, "scene = 1.3", "scene = a b", SLOT_DAMAGED);
    expect_edit(good, "version = 2", "version = -1", SLOT_DAMAGED);
    expect_edit(good, "format = 1", "format = 0", SLOT_DAMAGED);

    /* Newer: reported as such, never read. Older game version: read. */
    expect_edit(good, "format = 1", "format = 3", SLOT_TOO_NEW);
    expect_edit(good, "format = 1", "format = 3\nnew_key = 5", SLOT_TOO_NEW);
    expect_edit(good, "format = 1", "format = 2", SLOT_OK);                          /* the newest this build reads, with no words in it */
    expect_edit(good, "act = 1", "act = 1\ntext.name = KEY", SLOT_DAMAGED);          /* words in a file that says "format = 1" */
    expect_edit(good, "version = 2", "version = 3", SLOT_TOO_NEW);
    SlotData old;
    char text[SLOT_TEXT_MAX];
    fill(&a);
    a.version = 1;
    REQUIRE(slot_encode(&a, text, (int)sizeof text) > 0);
    CHECK(slot_decode(&old, text, GAME_VERSION) == SLOT_OK && old.version == 1);

    /* Lines in another order, and comments, are fine. */
    expect("# hand-written\nend = 1\nversion = 0\nformat = 1\nact = 0\nlabel = \nscene = \ncheckpoint = \n"
           "play_time = 0\nsaved_at = 0\n", SLOT_OK);
}

/* Named words: set, read back, made safe, encoded as "format = 2" with "text." lines, refused when damaged. */
static void test_strings(void)
{
    SlotData a, b;
    fill(&a);
    char text[SLOT_TEXT_MAX];
    REQUIRE(slot_encode(&a, text, (int)sizeof text) > 0);
    CHECK(strstr(text, "format = 1") != NULL && strstr(text, "text.") == NULL);   /* no words: the old format, for an older build */

    CHECK(slot_data_set_str(&a, "pack.5.name", "POWER CELL") && a.string_count == 1);
    CHECK(strcmp(slot_data_get_str(&a, "pack.5.name", "?"), "POWER CELL") == 0);
    CHECK(strcmp(slot_data_get_str(&a, "pack.6.name", "none"), "none") == 0 && slot_data_get_str(&a, NULL, NULL) == NULL);
    CHECK(slot_data_set_str(&a, "pack.5.name", "  CAF\xC3\x89\tKEY  ") && a.string_count == 1);   /* the same name: replaced, and made safe */
    CHECK(strcmp(slot_data_get_str(&a, "pack.5.name", NULL), "CAF? KEY") == 0);
    CHECK(slot_data_set_str(&a, "empty", NULL) && slot_data_get_str(&a, "empty", "x")[0] == '\0');
    CHECK(slot_data_set_str(&a, "long", "0123456789012345678901234567890123456789") && strlen(slot_data_get_str(&a, "long", "")) == SLOT_STR_LEN - 1);
    CHECK(!slot_data_set_str(&a, "bad name", "x") && !slot_data_set_str(&a, "", "x") && a.string_count == 3);
    CHECK(slot_data_set(&a, "pack.5.name", 7) && slot_data_get(&a, "pack.5.name", 0) == 7);   /* a number and a word may share a name */

    REQUIRE(slot_encode(&a, text, (int)sizeof text) > 0);
    CHECK(strstr(text, "format = 2") != NULL && strstr(text, "text.pack.5.name = CAF? KEY\n") != NULL);
    slot_data_clear(&b, 0);
    CHECK(slot_decode(&b, text, GAME_VERSION) == SLOT_OK && slots_equal(&a, &b));
    CHECK(slot_decode(&b, text, GAME_VERSION) == SLOT_OK && same_bytes(&a, &b, sizeof a));   /* equal byte for byte: the tails are zeroed */

    expect_edit(text, "text.empty = \n", "text.empty = \ntext.empty = again\n", SLOT_DAMAGED);   /* a word twice */
    expect_edit(text, "text.long = ", "text.long =  ", SLOT_OK);   /* kv_parse trims the space */
    expect_edit(text, "text.pack.5.name = CAF? KEY", "text.bad name = KEY", SLOT_DAMAGED);
    expect_edit(text, "text.pack.5.name = CAF? KEY", "text.pack.5.name = 0123456789012345678901234567890123", SLOT_DAMAGED);   /* too long to be one */

    /* A full table: the sixteenth word fits, the seventeenth does not (and changes nothing). */
    slot_data_clear(&b, GAME_VERSION);
    for (int i = 0; i < SLOT_MAX_STRINGS; i++) {
        char name[16];
        snprintf(name, sizeof name, "w%d", i);
        CHECK(slot_data_set_str(&b, name, "x"));
    }
    CHECK(!slot_data_set_str(&b, "one_more", "x") && b.string_count == SLOT_MAX_STRINGS && slot_data_get_str(&b, "one_more", NULL) == NULL);
    CHECK(slot_data_set_str(&b, "w3", "again"));   /* an existing name still changes */
    for (int i = 0; i < SLOT_MAX_VALUES; i++) {
        char name[16];
        snprintf(name, sizeof name, "v%d", i);
        CHECK(slot_data_set(&b, name, 1000000 + i));
    }
    CHECK(slot_encode(&b, text, (int)sizeof text) > 0);   /* the fullest slot still fits SLOT_TEXT_MAX */
    SlotData c;
    CHECK(slot_decode(&c, text, GAME_VERSION) == SLOT_OK && slots_equal(&b, &c));
}

/* Filters for slot_latest: a slot whose second number is 0, and one that always refuses. */
static bool not_finished(const SlotSummary *s, void *user)
{
    (void)user;
    return s->number[1] == 0;
}
static bool only_number_0(const SlotSummary *s, void *user)
{
    (void)s;
    (void)user;
    return false;
}

static void test_summaries(void)
{
    SlotData d;
    fill(&d);
    SlotSummary list[4];
    SlotSummaryKeys keys = { 0 };
    SDL_strlcpy(keys.name[0], "coins", sizeof keys.name[0]);   /* the game's two numbers in the summary */
    SDL_strlcpy(keys.name[1], "door.east", sizeof keys.name[1]);
    slot_summary_make(&list[0], SLOT_EMPTY, NULL, &keys);
    slot_summary_make(&list[1], SLOT_OK, &d, &keys);
    d.saved_at += 10;
    slot_summary_make(&list[2], SLOT_OK, &d, &keys);
    d.saved_at += 10;
    slot_summary_make(&list[3], SLOT_DAMAGED, &d, &keys);   /* newest, but damaged: never Continue */
    CHECK(list[0].status == SLOT_EMPTY && list[0].label[0] == '\0' && list[0].play_time == 0.0);
    CHECK(list[3].saved_at == 0 && list[3].label[0] == '\0');
    CHECK(strcmp(list[1].label, "1.3 THE WARNING") == 0 && strcmp(list[1].scene, "1.3") == 0 && list[1].act == 1);
    CHECK(slot_latest(list, 4, NULL, NULL) == 2);
    CHECK(slot_latest(list, 2, NULL, NULL) == 1);
    CHECK(slot_latest(list, 1, NULL, NULL) == -1);
    CHECK(list[1].number[0] == -12 && list[1].number[1] == 0 && list[0].number[0] == 0);   /* named values; EMPTY: none */
    list[2].number[1] = 1;   /* a filter passes a "finished" slot by: Continue then opens the one before it */
    CHECK(slot_latest(list, 4, not_finished, NULL) == 1 && slot_latest(list, 4, only_number_0, &keys) == -1);
    list[1].saved_at = list[2].saved_at;   /* a tie: the lower index */
    CHECK(slot_latest(list, 4, NULL, NULL) == 1);

    char t[16];
    slot_time_text(245.9, t, sizeof t);
    CHECK(strcmp(t, "4:05") == 0);
    slot_time_text(3725.0, t, sizeof t);
    CHECK(strcmp(t, "1:02:05") == 0);
    slot_time_text(-4.0, t, sizeof t);
    CHECK(strcmp(t, "0:00") == 0);
    slot_time_text((double)NAN, t, sizeof t);
    CHECK(strcmp(t, "0:00") == 0);
}

/* Writes 'text' as slot 'slot's file by hand (a damaged one, say). */
static void write_raw(const SaveSlots *s, int slot, const char *text)
{
    char path[SAVE_SLOTS_PATH + 64];
    snprintf(path, sizeof path, "%s%s_%d.cfg", s->folder, s->prefix, slot);
    CHECK(SDL_SaveFile(path, text, strlen(text)));
}

static void test_files(void)
{
    char folder[1024];
    REQUIRE(asset_path(folder, sizeof folder, "test_slots_folder"));
    REQUIRE(SDL_CreateDirectory(folder));   /* true if it is already there too */

    SaveSlots s;
    save_slots_init(&s, folder, "story", 0, 3, GAME_VERSION);
    CHECK(s.count == 3 && s.folder[strlen(s.folder) - 1] == '/');
    for (int i = 0; i < 3; i++) CHECK(save_slots_delete(&s, i));   /* left over from an earlier run */
    CHECK(save_slots_scan(&s) == 0 && save_slots_continue(&s, NULL, NULL) == -1);

    SlotData a, b;
    fill(&a);
    CHECK(save_slots_save(&s, 0, &a));
    a.saved_at += 5;
    CHECK(slot_data_set(&a, "coins", 40));
    CHECK(save_slots_save(&s, 2, &a));
    CHECK(!save_slots_save(&s, 3, &a));    /* out of range */
    CHECK(!save_slots_save(&s, -1, &a));
    CHECK(save_slots_continue(&s, NULL, NULL) == 2);

    /* A new SaveSlots on the same folder finds them. */
    SaveSlots again;
    save_slots_init(&again, folder, "story", 0, 3, GAME_VERSION);
    CHECK(save_slots_scan(&again) == 2);
    CHECK(again.summary[1].status == SLOT_EMPTY && again.summary[2].status == SLOT_OK);
    CHECK(save_slots_continue(&again, NULL, NULL) == 2);
    CHECK(save_slots_load(&again, 2, &b) == SLOT_OK && slots_equal(&a, &b));
    CHECK(save_slots_load(&again, 1, &b) == SLOT_EMPTY && slots_equal(&a, &b));   /* untouched */

    /* A damaged file and a newer one are reported, not loaded. */
    write_raw(&again, 1, "format = 1\nversion = 1\n");   /* cut short */
    write_raw(&again, 2, "format = 9\n");
    CHECK(save_slots_scan(&again) == 1);
    CHECK(again.summary[1].status == SLOT_DAMAGED && again.summary[2].status == SLOT_TOO_NEW);
    CHECK(save_slots_continue(&again, NULL, NULL) == 0);
    CHECK(save_slots_load(&again, 1, &b) == SLOT_DAMAGED && slots_equal(&a, &b));

    /* No .tmp is left behind by a save (kv_write_file renames it). */
    char tmp[1200];
    snprintf(tmp, sizeof tmp, "%sstory_0.cfg.tmp", again.folder);
    CHECK(!SDL_GetPathInfo(tmp, NULL));

    for (int i = 0; i < 3; i++) CHECK(save_slots_delete(&again, i));
    CHECK(save_slots_scan(&again) == 0);
    CHECK(SDL_RemovePath(folder));   /* empty now: the folder goes too */
}

/* Slots numbered from 1 (a game whose players count so), with the summary's numbers and a filter. */
static void test_first_number(void)
{
    char folder[1024];
    REQUIRE(asset_path(folder, sizeof folder, "test_slots_first"));
    REQUIRE(SDL_CreateDirectory(folder));
    SaveSlots s;
    save_slots_init(&s, folder, "story", 1, 3, GAME_VERSION);
    save_slots_summary_keys(&s, "coins", "door.east");
    CHECK(s.first == 1 && s.count == 3 && strcmp(s.keys.name[0], "coins") == 0);
    for (int n = 1; n <= 3; n++) CHECK(save_slots_delete(&s, n));
    CHECK(!save_slots_delete(&s, 0) && !save_slots_delete(&s, 4));   /* 0 and 4 are not slots here */

    SlotData a, b;
    fill(&a);
    CHECK(save_slots_save(&s, 1, &a));
    a.saved_at += 5;
    CHECK(slot_data_set(&a, "door.east", 1) && slot_data_set(&a, "coins", 40));   /* the newest is "finished" */
    CHECK(save_slots_save(&s, 3, &a));
    CHECK(!save_slots_save(&s, 0, &a) && !save_slots_save(&s, 4, &a));
    CHECK(s.summary[0].status == SLOT_OK && s.summary[0].number[0] == -12 && s.summary[2].number[0] == 40 && s.summary[2].number[1] == 1);
    char path[1200];
    snprintf(path, sizeof path, "%sstory_1.cfg", s.folder);   /* the files carry the numbers the player sees */
    CHECK(SDL_GetPathInfo(path, NULL));
    snprintf(path, sizeof path, "%sstory_0.cfg", s.folder);
    CHECK(!SDL_GetPathInfo(path, NULL));
    CHECK(save_slots_continue(&s, NULL, NULL) == 3);               /* a NUMBER, not an index */
    CHECK(save_slots_continue(&s, not_finished, NULL) == 1);        /* the finished one passed by */

    SaveSlots again;
    save_slots_init(&again, folder, "story", 1, 3, GAME_VERSION);
    save_slots_summary_keys(&again, "coins", "door.east");
    CHECK(save_slots_scan(&again) == 2 && again.summary[1].status == SLOT_EMPTY && again.summary[2].number[0] == 40);
    CHECK(save_slots_load(&again, 3, &b) == SLOT_OK && slots_equal(&a, &b) && save_slots_load(&again, 0, &b) == SLOT_EMPTY);
    save_slots_summary_keys(&again, "", "no good name");   /* nothing asked for: the numbers stay 0 */
    CHECK(save_slots_scan(&again) == 2 && again.summary[0].number[0] == 0 && again.summary[2].number[1] == 0);
    for (int n = 1; n <= 3; n++) CHECK(save_slots_delete(&again, n));
    CHECK(SDL_RemovePath(folder));
}

/* An unattended run (NULL folder): nothing is read or written, quietly. */
static void test_unattended(void)
{
    SaveSlots s;
    save_slots_init(&s, NULL, NULL, 0, 99, GAME_VERSION);
    CHECK(s.count == SAVE_SLOTS_MAX && s.folder[0] == '\0' && strcmp(s.prefix, "slot") == 0);
    SlotData d;
    fill(&d);
    CHECK(!save_slots_save(&s, 0, &d));
    CHECK(save_slots_scan(&s) == 0);
    CHECK(save_slots_load(&s, 0, &d) == SLOT_EMPTY);
    CHECK(!save_slots_delete(&s, 0));
    CHECK(save_slots_continue(&s, NULL, NULL) == -1);
}

/* A read-only set of slots reads the folder but writes and removes nothing. */
static void test_read_only(void)
{
    char folder[1024];
    REQUIRE(asset_path(folder, sizeof folder, "test_slots_folder"));
    REQUIRE(SDL_CreateDirectory(folder));
    SaveSlots s;
    save_slots_init(&s, folder, "ro", 1, 2, GAME_VERSION);
    SlotData d;
    fill(&d);
    CHECK(save_slots_save(&s, 1, &d));                 /* writable by default */
    save_slots_set_writable(&s, false);
    CHECK(!save_slots_save(&s, 2, &d));
    char path[SAVE_SLOTS_PATH + 64];
    snprintf(path, sizeof path, "%sro_2.cfg", s.folder);
    CHECK(!SDL_GetPathInfo(path, NULL));               /* nothing was written */
    CHECK(save_slots_scan(&s) == 1 && s.summary[1].status == SLOT_EMPTY);
    CHECK(!save_slots_delete(&s, 1));
    CHECK(save_slots_load(&s, 1, &d) == SLOT_OK);      /* still readable: the file is there */
    save_slots_set_writable(&s, true);
    CHECK(save_slots_delete(&s, 1));
}

int main(void)
{
    printf("test_slots\n");
    test_values();
    test_text_fields();
    test_round_trip();
    test_damage();
    test_strings();
    test_summaries();
    test_files();
    test_first_number();
    test_unattended();
    test_read_only();
    return test_finish();
}
