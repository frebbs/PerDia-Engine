/* =============================================================================
 * game/labs_gpu.h: the labs' one lit 3D pass, and the GPU objects labs make
 *
 * A lab's draw is handed the 2D Renderer only. A lab that shows a feature
 * of the lit depth pass (render3d/depth3d.h: depth-buffered lit triangles,
 * retained meshes, shadows) asks for the labs' shared pass here:
 *
 *     Depth3 *d = lab_depth3(r);            // NULL: no GPU (the tests), or the pass could not be made
 *     if (d != NULL && depth3_begin(d, r)) {
 *         ... depth3_polygon, depth3_mesh_draw ...
 *         depth3_end(d, r, &scene);
 *     }
 *     ... the lab's 2D text, drawn AFTER depth3_end so it lies on top ...
 *
 * WHY ONE PASS FOR ALL THE LABS. A Depth3 owns GPU objects (pipelines,
 * buffers, render targets: megabytes), so the program keeps ONE, as a game
 * does (docs/guide/3d-lit-pass.md): made the first time a frame with a GPU
 * asks for it, released by the program's GPU shutdown hook
 * (labs_gpu_shutdown, named GAME_GPU_SHUTDOWN in game/game_info.h). Only
 * one lab is drawn a frame, so the labs take turns with it. lab_depth3
 * gives the pass back with the engine's own look and culling on every
 * call, so what one lab changed never shows in the next.
 *
 * GPU OBJECTS OF A LAB'S OWN (meshes, shared indices, a terrain). They are
 * drawing state, so they live on the draw side of the lab's .c file
 * (file-scope 'static's, never in the lab's state struct, which owns no
 * pointer and is compared byte for byte). They borrow the pass's device,
 * so they must be released BEFORE the pass is: a lab that makes some
 * hands a release function to lab_gpu_on_release when it makes them, and
 * labs_gpu_shutdown calls every such function (the last registered
 * first), then shuts the pass down. A release function zeroes what it
 * released and the lab's "made" flag, so a new pass (after a GPU reset)
 * makes them again.
 *
 * THE LIST GROWS. Every lab with GPU objects registers its function the
 * first time it is drawn with a GPU, and keeps its objects until the
 * program ends; the attract demo and NEXT LAB open every lab in turn, so
 * the list holds one function for each such lab that was seen. It is a
 * heap array that doubles when full (registration is rare: once a lab, not
 * a frame), freed by labs_gpu_shutdown. Decided 2026-12-08: it replaced a
 * fixed 16, which the labs outgrew; a function that found no room was never
 * called, so its lab's GPU objects outlived the device (the ledger's GPU
 * LEAK lines at the end).
 * ============================================================================= */
#pragma once

#include <stdbool.h>
#include "render/renderer.h"
#include "render3d/depth3d.h"

/* A lab's function that releases the GPU objects it made on the shared
 * pass (meshes before the indices they draw through) and forgets them. */
typedef void (*LabGpuRelease)(void);

/* The labs' shared lit pass for a frame drawn by 'r' (BORROWED for the
 * call), with the engine's look and culling on: made the first time a
 * renderer with a GPU asks. NULL when 'r' has no GPU (a collecting
 * renderer: the tests) or the pass could not be made (logged once). The
 * pass belongs to the labs: never shut it down from a lab. */
Depth3 *lab_depth3(Renderer *r);

/* Asks labs_gpu_shutdown to call 'release' before it shuts the pass down.
 * Call it when the lab makes its GPU objects; the same function given
 * twice is kept once. False (logged) only for a NULL 'release' or when the
 * list could not grow (out of memory). */
bool lab_gpu_on_release(LabGpuRelease release);

/* The program's GPU shutdown hook (GAME_GPU_SHUTDOWN, game/game_info.h):
 * the open lab's leave function (lab_leave: the program is ending), then
 * every registered release function, the last first, then the pass; the
 * list is emptied and its memory freed. The engine calls it once the GPU
 * is idle; afterwards lab_depth3 would make a new pass. 'gpu' is unused
 * (the pass keeps its own device). Safe with no GPU (the tests). */
struct SDL_GPUDevice;
void labs_gpu_shutdown(struct SDL_GPUDevice *gpu);
