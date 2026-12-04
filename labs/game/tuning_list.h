/* =============================================================================
 * game/tuning_list.h: the NAME, RANGE and MEANING of every number of the game
 *
 * Part of the game manifest: the game's OWN numbers (the engine's, the
 * layout of its menus and screens, are in core/tuning_engine_list.h with
 * defaults; a game changes one by giving it a value in data/tuning.cfg).
 * The VALUES live in data/tuning.cfg: the build bakes that file into the
 * game (tools/bake_tuning.py), and a Debug build re-reads it with F7.
 *
 *     TF(name, min, max, "what it means")   a float
 *     TI(name, min, max, "what it means")   an int
 *     TFA(name, count, min, max, "meaning", "column names")   a row of floats,
 *         one per craft, say: in the file "ship_speed = 1 1.3", in the code
 *         tune.ship_speed[SHIP_FAST]
 *
 * The code reads each as tune.name. min and max are guard rails against
 * typos (the build stops), not design limits. Adding a number: a line here
 * AND a "name = value" line in data/tuning.cfg.
 *
 * An "X-macro": no #pragma once on purpose. The engine includes this file
 * several times with TF and TI defined differently (a struct field each in
 * core/tuning.h, a row of the name and range table in core/tuning.c).
 * ============================================================================= */

#ifndef TSECTION
#define TSECTION(title)
#endif
#ifndef TFA
#define TFA(name, count, lo, hi, doc, cols)
#endif

/* The labs' SHARED numbers: the header strip, the list, the demo. A lab's
 * own numbers are named constants at the top of its game/lab_<name>.c (a
 * lab demonstrates one feature and is not tuned as a game is; this keeps a
 * new lab out of this file and data/tuning.cfg). */

TSECTION("The header strip")
TF(header_height, 20.0f, 300.0f, "height of the dark strip along the top, units")
TF(header_alpha, 0.0f, 1.0f, "how dark the strip is")
TF(header_margin, 0.0f, 200.0f, "space from the screen's left and right edges to the words, units")
TF(header_title_y, 0.0f, 200.0f, "top of the first line (LAB n/m and its title), units")
TF(header_title_size, 4.0f, 100.0f, "size of the first line's letters, units")
TF(header_line_y, 0.0f, 300.0f, "top of the second line (what the lab shows), units")
TF(header_line_size, 4.0f, 100.0f, "size of the second line's letters, units")

TSECTION("The lab list")
TF(list_width, 100.0f, 1920.0f, "width of the list's panel, units")
TF(list_top, 0.0f, 1080.0f, "top of the list's first row, units")
TF(list_row_height, 10.0f, 200.0f, "height of one row, units")
TF(list_text_size, 4.0f, 100.0f, "size of a row's title, units")
TF(list_line_size, 4.0f, 100.0f, "size of a row's line about the lab, units")
TI(list_rows, 1, 40, "rows shown at once (a longer list scrolls with the cursor)")

TSECTION("The demo")
TF(demo_lab_seconds, 1.0f, 600.0f, "seconds the demo shows a lab before it moves on to the next")
