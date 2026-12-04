/* =============================================================================
 * game/labs_gpu.c: the labs' one lit 3D pass and the list of lab GPU
 * releases (see labs_gpu.h)
 *
 * Three file-scope variables hold it all, for the whole run:
 *   g_pass     the Depth3 (a big struct: static, never on the stack);
 *   g_tried    whether depth3_init has been tried (so a GPU that lacks what
 *              the pass needs is asked once, not every frame), and g_ok
 *              whether it worked;
 *   g_releases the labs' release functions, a fixed array and its count.
 * ============================================================================= */

#include "game/labs_gpu.h"

#include <SDL3/SDL.h>
#include "game/lab.h"   /* lab_leave */
#include "render3d/depth3d_cull.h"   /* depth3_set_culling */

static Depth3 g_pass;
static bool g_tried, g_ok;
static LabGpuRelease g_releases[LAB_GPU_MAX_RELEASES];
static int g_release_count;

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
    if (release == NULL || g_release_count >= LAB_GPU_MAX_RELEASES) {
        SDL_Log("labs: no room for another GPU release (LAB_GPU_MAX_RELEASES is %d)", LAB_GPU_MAX_RELEASES);
        return false;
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
    g_release_count = 0;
    depth3_shutdown(&g_pass);   /* safe on a zeroed pass: one never made, or one that failed */
    g_tried = g_ok = false;
}
