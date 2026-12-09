/* =============================================================================
 * game/labs_gpu.c: the labs' one lit 3D pass and the list of lab GPU
 * releases (see labs_gpu.h)
 *
 * Three file-scope variables hold it all, for the whole run:
 *   g_pass     the Depth3 (a big struct: static, never on the stack);
 *   g_tried    whether depth3_init has been tried (so a GPU that lacks what
 *              the pass needs is asked once, not every frame), and g_ok
 *              whether it worked;
 *   g_releases the labs' release functions: a heap array (OWNED here, NULL
 *              until the first registration), its count and its capacity,
 *              doubled when full and freed by labs_gpu_shutdown.
 * ============================================================================= */

#include "game/labs_gpu.h"

#include <SDL3/SDL.h>
#include "game/lab.h"   /* lab_leave */
#include "render3d/depth3d_cull.h"   /* depth3_set_culling */

static Depth3 g_pass;
static bool g_tried, g_ok;
static LabGpuRelease *g_releases;
static int g_release_count, g_release_room;

/* The first room the list is given: about the number of labs with GPU
 * objects, so a run usually grows it once at most. */
enum { RELEASES_FIRST_ROOM = 32 };

Depth3 *lab_depth3(Renderer *r)
{
    SDL_GPUDevice *gpu = renderer_gpu(r);   /* NULL for a collecting renderer (the tests) */
    if (gpu == NULL) return NULL;
    if (!g_tried) {
        g_tried = true;
        g_ok = depth3_init(&g_pass, gpu);   /* false: logged by depth3_init, the pass left zeroed */
    }
    if (!g_ok) return NULL;
    /* Every lab starts from the engine's look with culling on: whatever the
     * lab drawn last changed goes. A Depth3Look is a plain value, copied by
     * depth3_set_look, so the local may go when this returns. */
    Depth3Look look;
    depth3_look_default(&look);
    depth3_set_look(&g_pass, &look);
    depth3_set_culling(&g_pass, true);
    return &g_pass;
}

bool lab_gpu_on_release(LabGpuRelease release)
{
    for (int i = 0; i < g_release_count; i++) {
        if (g_releases[i] == release) return true;   /* already on the list */
    }
    if (release == NULL) {
        SDL_Log("labs: a NULL GPU release was given (lab_gpu_on_release)");
        return false;
    }
    if (g_release_count == g_release_room) {
        /* Full (or not made yet): twice the room. SDL_realloc keeps the
         * functions already listed; on failure the old array is still
         * ours and still listed, so nothing registered so far is lost.
         * 'sizeof *grown' is the size of one function pointer. */
        const int room = g_release_room > 0 ? 2 * g_release_room : RELEASES_FIRST_ROOM;
        LabGpuRelease *grown = SDL_realloc(g_releases, (size_t)room * sizeof *grown);
        if (grown == NULL) {
            SDL_Log("labs: no memory for another GPU release (%d listed)", g_release_count);
            return false;
        }
        g_releases = grown;
        g_release_room = room;
    }
    g_releases[g_release_count++] = release;
    return true;
}

void labs_gpu_shutdown(struct SDL_GPUDevice *gpu)
{
    (void)gpu;
    lab_leave();   /* the open lab's non-GPU things (a job queue's threads): the program is ending */
    /* The labs' meshes borrow the pass's device: they go first, the last
     * made first (as a stack unwinds). */
    for (int i = g_release_count - 1; i >= 0; i--) g_releases[i]();
    SDL_free(g_releases);   /* SDL_free(NULL) does nothing: no lab registered */
    g_releases = NULL;
    g_release_count = g_release_room = 0;
    depth3_shutdown(&g_pass);   /* safe on a zeroed pass: one never made, or one that failed */
    g_tried = g_ok = false;
}
