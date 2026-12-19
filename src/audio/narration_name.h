/* =============================================================================
 * audio/narration_name.h: which spoken clip belongs to a text on the screen
 *
 * A program that reads its words aloud (an intro, a tour's steps, a story's
 * chapters) keeps one clip a text. The clips are made OFFLINE (the engine's
 * tools/narration_bake.py: a speech model, then ffmpeg) and kept in a folder
 * of the program's. This module is the small part the program and that tool
 * must agree on: THE NAME OF A CLIP. It plays nothing (audio/narration.h
 * plays a clip; audio/host_audio.h is a host's voice channel).
 *
 * THE RULE: the text on the screen is the single source of truth. A clip's
 * file name is a HASH of the exact bytes the person reads:
 *
 *     <folder>/<16 hex digits of FNV-1a 64 of the text>.ogg
 *
 * so nothing has to be numbered or listed by hand:
 *   - a sentence that was changed simply has no clip until it is baked again
 *     (the old file is no longer asked for: the tool's --prune removes it);
 *   - a step put in the middle of a tour renames nothing;
 *   - a text many screens share is one file.
 *
 * FNV-1a (Fowler, Noll, Vo): start from a fixed 64-bit number; for every
 * byte, XOR it in and multiply by a fixed prime (wrapping at 64 bits). Not a
 * secret-keeping hash, only a well-spread one: with a few hundred texts the
 * chance that two share a name is about one in 10^14, and the tool's check
 * fails if it ever happens. tools/narration_bake.py has the same function,
 * and tests/data/narration_hashes.txt holds strings both must agree on.
 *
 * WHAT IS SPOKEN is not always what is written ("3:1" is said "three to
 * one"): the tool's pronunciation list makes the speech text, and a program
 * may hand its own for one text. The file name stays the SCREEN text's hash
 * either way.
 *
 * Ownership: nothing is kept; every function writes into the caller's memory.
 *
 * Example:
 *     char name[NARRATION_NAME];
 *     narration_file_name(step_text, name);                      // "9f3a...c1.ogg"
 *     char path[256];
 *     SDL_snprintf(path, sizeof path, "assets/narration/%s", name);
 *     host_audio_voice_play(&host->audio, path);                 // false and silence when not baked yet
 * ============================================================================= */
#pragma once

#include <stdint.h>

/* What a clip's file name ends in. */
#define NARRATION_EXT ".ogg"

/* A clip's file name with its ending NUL: 16 hex digits, ".ogg". */
enum { NARRATION_NAME = 16 + 4 + 1 };

/* The FNV-1a 64-bit hash of the text's bytes (up to its NUL; NULL counts as ""). */
uint64_t narration_hash(const char *text);

/* The file name (no folder) of the clip that reads 'text' aloud: "9f3a...c1.ogg". */
void narration_file_name(const char *text, char out[NARRATION_NAME]);
