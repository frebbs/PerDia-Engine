/* =============================================================================
 * tests/picture_run.c: a game's views rendered and checked against approved
 * pictures (the ctest <game>.pictures; core/picture_check.h)
 *
 *   perdia_picture_check <views.cfg> <program> <approved folder> <work folder>
 *
 * THE VIEWS FILE (a game's PERDIA_GAME_PICTURES, game.cmake): one view a
 * line, '#' starts a comment:
 *     <name>  <seconds>  [VARIABLE=value ...]
 *     hello   2          PERDIA_SCENE=bot PERDIA_LAB=hello
 * and, optionally, one word the program is not given:
 *     masked_rows=0,8    rows of tiles (0 at the top) left out of the
 *                        check: blanked in both pictures before they are
 *                        compared or approved. For a line of text that
 *                        changes when nothing is wrong (the labs' header
 *                        says "LAB 3/90": a new lab changes it).
 * For each view the program is run once as a STEADY snapshot run
 * (core/snap.h: PERDIA_SNAP_STEADY=1, so <seconds> is game time and the
 * frame is the same on every run), at PICTURE_CHECK_SCALE times the checked
 * size, on a throwaway profile in the work folder (PERDIA_SAVE_DIR: the
 * player's settings, a graphics preset among them, never reach the
 * picture), with the line's variables and no other PERDIA_ variable of the
 * caller's but PERDIA_HIDDEN and PERDIA_DISPLAY (whether the window shows,
 * and where). Its frame is reduced and compared with
 *     <approved folder>/<driver>/<name>.png
 * where <driver> is the GPU backend this machine draws with ("vulkan",
 * "metal"). Different GPUs and drivers of one backend are held to the
 * tolerance; a backend with no folder of approved pictures is SKIPPED
 * (exit 77), not failed: nobody has approved its pictures yet.
 *
 * WHAT IT SAYS. One line a view: same, or CHANGED with how many tiles, the
 * worst tiles (column, row and their three numbers), and the path of the
 * difference picture (<work folder>/<name>_difference.png). The program's
 * own log is kept beside it (<name>.log) and its end printed when it fails.
 * A view whose approved picture is missing FAILS (deleting a picture must
 * not turn a test green), as does a program that crashes or saves nothing.
 *
 * APPROVING IS A DELIBERATE STEP: PERDIA_APPROVE=<name>[,<name>...] (or
 * "all") in the environment writes those views' fresh pictures as approved,
 * instead of comparing them:
 *     PERDIA_APPROVE=hello ctest --test-dir build -R labs.pictures
 * Nothing is ever approved because a check failed.
 *
 * SKIPPED (exit 77, ctest's SKIP_RETURN_CODE) only when no picture can be
 * made here: no GPU, or a build without the snapshot runs (Release without
 * PERDIA_MEDIA), or no approved folder for this backend. Any other trouble
 * is a failure.
 * ============================================================================= */

#include <stdio.h>
#include <SDL3/SDL.h>
#include "core/picture_check.h"
#include "core/png_read.h"
#include "core/png_write.h"

enum { VIEWS_MAX = 32, TOKENS_MAX = 16, LINE_MAX = 512, EXIT_SKIP = 77 };

/* One line of the views file. The strings point into 'line' (owned). */
typedef struct View {
    char        line[LINE_MAX];
    const char *name, *at;
    const char *tokens[TOKENS_MAX];
    int         token_count;
    bool        masked[PICTURE_TILES_Y];   /* masked_rows: tile rows left out */
} View;

static View g_views[VIEWS_MAX];   /* static: about 20 KB */
static int  g_view_count;
static char g_device[256];   /* the GPU's name (gpu_driver), written beside the pictures it approved */

/* Splits 'line' (changed in place) at spaces into 'out'; returns the count. */
static int split(char *line, const char **out, int max)
{
    int n = 0;
    char *save = NULL;
    for (char *t = SDL_strtok_r(line, " \t\r\n", &save); t != NULL && n < max; t = SDL_strtok_r(NULL, " \t\r\n", &save)) out[n++] = t;
    return n;
}

/* Reads masked_rows' list ("0,8") into 'masked'. False (said why) on a
 * number outside the grid. */
static bool read_masked(const char *list, bool *masked, const char *path, int number)
{
    for (const char *p = list; *p != '\0';) {
        char *end = NULL;
        const long row = SDL_strtol(p, &end, 10);
        if (end == p || row < 0 || row >= PICTURE_TILES_Y) {
            printf("%s:%d: masked_rows takes rows 0..%d, a comma between\n", path, number, PICTURE_TILES_Y - 1);
            return false;
        }
        masked[row] = true;
        p = (*end == ',') ? end + 1 : end;
        if (*end != ',' && *end != '\0') return false;
    }
    return true;
}

/* Blanks the tile rows 'masked' says of 'p' (a mid grey), as the compare
 * cuts them (picture_check.h: row r is r * h / PICTURE_TILES_Y onwards). */
static void mask_rows(Picture *p, const bool *masked)
{
    for (int r = 0; r < PICTURE_TILES_Y; r++) {
        if (!masked[r]) continue;
        const int y0 = r * p->height / PICTURE_TILES_Y, y1 = (r + 1) * p->height / PICTURE_TILES_Y;
        SDL_memset(p->rgb + (size_t)y0 * (size_t)p->width * 3u, 128, (size_t)(y1 - y0) * (size_t)p->width * 3u);
    }
}

/* Reads the views file into g_views. False (said why) on a wrong line. */
static bool read_views(const char *path)
{
    size_t size = 0;
    char *text = SDL_LoadFile(path, &size);   /* OWNED: freed below; SDL adds a 0 after the end */
    if (text == NULL) {
        printf("cannot read the views file %s: %s\n", path, SDL_GetError());
        return false;
    }
    bool ok = true;
    int number = 0;
    char *save = NULL;
    for (char *line = SDL_strtok_r(text, "\n", &save); line != NULL && ok; line = SDL_strtok_r(NULL, "\n", &save)) {
        number++;
        char *hash = SDL_strchr(line, '#');
        if (hash != NULL) *hash = '\0';
        View *v = &g_views[g_view_count];
        SDL_strlcpy(v->line, line, sizeof v->line);
        const char *words[TOKENS_MAX + 2];
        const int n = split(v->line, words, TOKENS_MAX + 2);
        if (n == 0) continue;   /* blank or a comment */
        if (n < 2 || g_view_count == VIEWS_MAX || SDL_strtod(words[1], NULL) <= 0.0) {
            printf("%s:%d: a view is '<name> <seconds> [VARIABLE=value ...]' (at most %d views)\n", path, number, VIEWS_MAX);
            ok = false;
            break;
        }
        v->name = words[0];
        v->at = words[1];
        v->token_count = 0;
        SDL_zeroa(v->masked);
        for (int i = 2; i < n; i++) {
            if (SDL_strncmp(words[i], "masked_rows=", 12) == 0) {
                ok = ok && read_masked(words[i] + 12, v->masked, path, number);
                continue;
            }
            v->tokens[v->token_count++] = words[i];
            if (SDL_strchr(words[i], '=') == NULL) {
                printf("%s:%d: '%s' is not VARIABLE=value\n", path, number, words[i]);
                ok = false;
            }
        }
        g_view_count++;
    }
    SDL_free(text);
    if (ok && g_view_count == 0) printf("%s names no view\n", path);
    return ok && g_view_count > 0;
}

/* The GPU backend this machine draws with ("vulkan", "metal"), copied into
 * 'driver'; the device's name too when SDL tells it. False: no GPU. */
static bool gpu_driver(char *driver, size_t size, char *device, size_t device_size)
{
    SDL_SetHint(SDL_HINT_VIDEO_DRIVER, "offscreen");   /* nothing is shown: the probe opens no window */
    if (!SDL_Init(SDL_INIT_VIDEO)) return false;
    SDL_GPUDevice *gpu = SDL_CreateGPUDevice(SDL_GPU_SHADERFORMAT_SPIRV | SDL_GPU_SHADERFORMAT_MSL, false, NULL);   /* as core/host.c asks */
    if (gpu == NULL) return false;
    SDL_strlcpy(driver, SDL_GetGPUDeviceDriver(gpu), size);
    SDL_strlcpy(device, "(not told)", device_size);
#ifdef SDL_PROP_GPU_DEVICE_NAME_STRING   /* SDL 3.4 and later */
    const char *name = SDL_GetStringProperty(SDL_GetGPUDeviceProperties(gpu), SDL_PROP_GPU_DEVICE_NAME_STRING, NULL);
    if (name != NULL) SDL_strlcpy(device, name, device_size);
#endif
    SDL_DestroyGPUDevice(gpu);
    return true;
}

/* True when PERDIA_APPROVE names 'name' (or is "all"). */
static bool approving(const char *name)
{
    const char *list = SDL_getenv("PERDIA_APPROVE");   /* borrowed: the environment's */
    if (list == NULL || list[0] == '\0') return false;
    if (SDL_strcmp(list, "all") == 0) return true;
    const size_t n = SDL_strlen(name);
    for (const char *p = list; p != NULL; p = SDL_strchr(p, ',')) {
        if (*p == ',') p++;
        if (SDL_strncmp(p, name, n) == 0 && (p[n] == ',' || p[n] == '\0')) return true;
    }
    return false;
}

/* The environment of the view's run: the caller's without its PERDIA_
 * variables (but PERDIA_HIDDEN and PERDIA_DISPLAY), the snapshot run's, and
 * the view's. OWNED by the caller: SDL_DestroyEnvironment. */
static SDL_Environment *view_environment(const View *v, const char *prefix, const char *profile)
{
    SDL_Environment *env = SDL_CreateEnvironment(true);
    if (env == NULL) return NULL;
    char **all = SDL_GetEnvironmentVariables(env);   /* OWNED: one SDL_free frees the array and its strings */
    for (int i = 0; all != NULL && all[i] != NULL; i++) {
        if (SDL_strncmp(all[i], "PERDIA_", 7) != 0) continue;
        if (SDL_strncmp(all[i], "PERDIA_HIDDEN=", 14) == 0 || SDL_strncmp(all[i], "PERDIA_DISPLAY=", 15) == 0) continue;
        char *eq = SDL_strchr(all[i], '=');
        if (eq != NULL) *eq = '\0';
        SDL_UnsetEnvironmentVariable(env, all[i]);
    }
    SDL_free(all);
    char size[32];
    SDL_snprintf(size, sizeof size, "%dx%d", PICTURE_CHECK_WIDTH * PICTURE_CHECK_SCALE, PICTURE_CHECK_HEIGHT * PICTURE_CHECK_SCALE);
    SDL_SetEnvironmentVariable(env, "PERDIA_SNAP", prefix, true);
    SDL_SetEnvironmentVariable(env, "PERDIA_SNAP_AT", v->at, true);
    SDL_SetEnvironmentVariable(env, "PERDIA_SNAP_SIZE", size, true);
    SDL_SetEnvironmentVariable(env, "PERDIA_SNAP_STEADY", "1", true);
    SDL_SetEnvironmentVariable(env, "PERDIA_SAVE_DIR", profile, true);
    SDL_SetEnvironmentVariable(env, "XDG_DATA_HOME", profile, true);
    for (int i = 0; i < v->token_count; i++) {
        char pair[LINE_MAX];
        SDL_strlcpy(pair, v->tokens[i], sizeof pair);
        char *eq = SDL_strchr(pair, '=');   /* read_views checked there is one */
        *eq = '\0';
        SDL_SetEnvironmentVariable(env, pair, eq + 1, true);
    }
    return env;
}

/* Prints the last 'lines' lines of 'text'. */
static void print_tail(const char *text, size_t size, int lines)
{
    size_t at = size;
    while (at > 0 && lines >= 0) {
        at--;
        if (text[at] == '\n') lines--;
    }
    printf("  ... the program's log ends:\n%s\n", text + at);
}

/* Runs 'program' for view 'v'; its frame is then at '<prefix>_<at>.png'.
 * The log goes to <prefix>.log. True when it ran and exited with 0. */
static bool run_view(const char *program, const View *v, const char *prefix, const char *profile)
{
    SDL_Environment *env = view_environment(v, prefix, profile);   /* OWNED: destroyed below */
    if (env == NULL) return false;
    const char *args[] = { program, NULL };
    SDL_PropertiesID props = SDL_CreateProperties();
    SDL_SetPointerProperty(props, SDL_PROP_PROCESS_CREATE_ARGS_POINTER, (void *)args);   /* SDL only reads them */
    SDL_SetPointerProperty(props, SDL_PROP_PROCESS_CREATE_ENVIRONMENT_POINTER, env);
    SDL_SetNumberProperty(props, SDL_PROP_PROCESS_CREATE_STDOUT_NUMBER, SDL_PROCESS_STDIO_APP);
    SDL_SetBooleanProperty(props, SDL_PROP_PROCESS_CREATE_STDERR_TO_STDOUT_BOOLEAN, true);
    SDL_Process *proc = SDL_CreateProcessWithProperties(props);
    SDL_DestroyProperties(props);
    SDL_DestroyEnvironment(env);
    if (proc == NULL) {
        printf("  cannot start %s: %s\n", program, SDL_GetError());
        return false;
    }
    size_t size = 0;
    int code = -1;
    char *log = SDL_ReadProcess(proc, &size, &code);   /* OWNED: waits for the end; everything it printed */
    SDL_DestroyProcess(proc);
    char path[1024];
    SDL_snprintf(path, sizeof path, "%s.log", prefix);
    if (log != NULL) SDL_SaveFile(path, log, size);
    if (code != 0) {
        printf("  the program exited with %d (log: %s)\n", code, path);
        if (log != NULL) print_tail(log, size, 20);
    }
    SDL_free(log);
    return code == 0;
}

/* Prints a verdict that is not 'same': the changed tiles among the worst. */
static void print_changed(const PictureVerdict *v, const char *diff)
{
    printf("  CHANGED: %d of %d tiles (a %dx%d grid; column, row from the top left):\n", v->changed,
           PICTURE_TILES_X * PICTURE_TILES_Y, PICTURE_TILES_X, PICTURE_TILES_Y);
    for (int i = 0; i < v->worst_count && v->worst[i].score > 1.0f; i++) {
        const PictureTile *t = &v->worst[i];
        printf("    tile (%2d,%d) score %5.2f: structure %.3f, light %.2f, colour %.2f\n", t->col, t->row, (double)t->score,
               (double)t->structure, (double)t->light, (double)t->colour);
    }
    printf("  the difference (approved | fresh, changed tiles in red | difference): %s\n", diff);
}

/* Writes 'p' (3 bytes a pixel) as a PNG through png_write's 4-byte input. */
static bool save_picture(const char *path, const Picture *p)
{
    const size_t n = (size_t)p->width * (size_t)p->height;
    Uint8 *rgba = SDL_malloc(n * 4u);   /* OWNED: freed below */
    if (rgba == NULL) return false;
    for (size_t i = 0; i < n; i++) {
        SDL_memcpy(rgba + i * 4u, p->rgb + i * 3u, 3);
        rgba[i * 4u + 3u] = 255;
    }
    const bool ok = png_write_file(path, rgba, p->width, p->height, (size_t)p->width * 4u, PNG_RGBA);
    SDL_free(rgba);
    return ok;
}

/* Checks (or approves) one view. 'approved' is the backend's folder. */
static bool check_view(const View *v, const char *program, const char *approved, const char *work)
{
    char prefix[1024], frame[1100], path[1100], diff[1100], profile[1100];
    SDL_snprintf(prefix, sizeof prefix, "%s/%s", work, v->name);
    SDL_snprintf(frame, sizeof frame, "%s_%g.png", prefix, SDL_strtod(v->at, NULL));   /* the name snap.c gives it */
    SDL_snprintf(path, sizeof path, "%s/%s.png", approved, v->name);
    SDL_snprintf(diff, sizeof diff, "%s_difference.png", prefix);
    SDL_snprintf(profile, sizeof profile, "%s/profile_%s", work, v->name);
    printf("%s (%s s):\n", v->name, v->at);
    SDL_RemovePath(frame);   /* an old frame must not pass for this run's */
    SDL_RemovePath(diff);
    SDL_CreateDirectory(profile);
    if (!run_view(program, v, prefix, profile)) return false;
    Picture full = { 0 }, fresh = { 0 }, old = { 0 };
    full.rgb = png_read_file(frame, &full.width, &full.height);   /* OWNED by 'full' */
    bool ok = full.rgb != NULL && picture_reduce(&full, PICTURE_CHECK_WIDTH, PICTURE_CHECK_HEIGHT, &fresh);
    if (!ok) printf("  no frame to check (%s): %s\n", frame, SDL_GetError());
    if (ok) mask_rows(&fresh, v->masked);
    if (ok && approving(v->name)) {
        ok = save_picture(path, &fresh);
        printf(ok ? "  APPROVED: %s\n" : "  could not write %s\n", path);
        char note[1100];   /* which GPU approved the set: for when another GPU of the backend disagrees */
        SDL_snprintf(note, sizeof note, "%s/approved_on.txt", approved);
        if (ok) ok = SDL_SaveFile(note, g_device, SDL_strlen(g_device));
    } else if (ok) {
        old.rgb = png_read_file(path, &old.width, &old.height);
        PictureVerdict verdict;
        if (old.rgb != NULL) mask_rows(&old, v->masked);
        ok = old.rgb != NULL && picture_compare(&old, &fresh, NULL, &verdict);
        if (!ok) {
            printf("  no approved picture to compare with (%s): %s\n", path, SDL_GetError());
            printf("  approve it after looking at %s_fresh.png: PERDIA_APPROVE=%s ctest -R pictures\n", prefix, v->name);
        } else if (!verdict.same) {
            ok = false;
            picture_write_difference(diff, &old, &fresh, &verdict);
            print_changed(&verdict, diff);
        } else {
            printf("  same (the worst tile scores %.2f of 1)\n", (double)verdict.worst[0].score);
        }
        char fresh_path[1100];
        SDL_snprintf(fresh_path, sizeof fresh_path, "%s_fresh.png", prefix);
        if (fresh.rgb != NULL) save_picture(fresh_path, &fresh);
    }
    picture_free(&full);
    picture_free(&fresh);
    picture_free(&old);
    return ok;
}

int main(int argc, char **argv)
{
    if (argc != 5) {
        printf("usage: perdia_picture_check <views.cfg> <program> <approved folder> <work folder>\n");
        return 2;
    }
#if defined(NDEBUG) && !defined(PERDIA_MEDIA)
    printf("SKIPPED: this build has no snapshot runs (a Release build without PERDIA_MEDIA)\n");
    return EXIT_SKIP;
#else
    if (!read_views(argv[1])) return 1;
    char driver[64], approved[1024];
    if (!gpu_driver(driver, sizeof driver, g_device, sizeof g_device)) {
        printf("SKIPPED: no GPU to draw with (%s)\n", SDL_GetError());
        return EXIT_SKIP;
    }
    SDL_Quit();   /* the probe's device is gone; the views' programs make their own */
    SDL_snprintf(approved, sizeof approved, "%s/%s", argv[3], driver);
    printf("GPU: %s, %s; approved pictures: %s\n", driver, g_device, approved);
    const char *approve = SDL_getenv("PERDIA_APPROVE");
    if (approve != NULL && approve[0] != '\0') {
        SDL_CreateDirectory(approved);
    } else if (SDL_GetPathInfo(approved, NULL) == false) {
        printf("SKIPPED: no pictures approved for %s yet; look at the views, then: PERDIA_APPROVE=all ctest -R pictures\n", driver);
        return EXIT_SKIP;
    }
    SDL_CreateDirectory(argv[4]);
    int failed = 0;
    for (int i = 0; i < g_view_count; i++) {
        if (!check_view(&g_views[i], argv[2], approved, argv[4])) failed++;
    }
    if (failed > 0) {
        printf("%d of %d views FAILED\n", failed, g_view_count);
        return 1;
    }
    printf("all %d views as approved\n", g_view_count);
    return 0;
#endif
}
