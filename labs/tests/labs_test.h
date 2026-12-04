/* =============================================================================
 * tests/labs_test.h: what the labs' test files share
 *
 * The helpers that play one lab headless (a LabRun, run_lab, draw_lab: a lab
 * as the World would play it, drawn into a collecting renderer with no
 * window and no GPU) are the program's own, game/labs_run.h, because a lab's
 * self-check lives in the lab's file and uses them too. This header includes
 * test_common.h FIRST, so that CHECK is the test's (counted in g_failures)
 * and not the program's.
 * ============================================================================= */
#pragma once

#include "test_common.h"
#include "game/labs_run.h"
