/* =============================================================================
 * render/shader.c: SPIR-V shader loading (see shader.h)
 * ============================================================================= */

#include "render/shader.h"
#include "render/gpu_ledger.h"   /* gpu_create_... / gpu_release_...: every GPU object counted */

#include "core/paths.h"
#include "core/startup.h"   /* a missing shader is a missing file, said plainly */

SDL_GPUShader *shader_load(SDL_GPUDevice *gpu, const char *filename, SDL_GPUShaderStage stage,
                           Uint32 num_samplers, Uint32 num_uniform_buffers)
{
    return shader_load_storage(gpu, filename, stage, num_samplers, 0, num_uniform_buffers);
}

void *shader_read(SDL_GPUDevice *gpu, const char *filename, size_t *out_size, bool *out_msl)
{
    *out_size = 0;
    *out_msl = false;
    /* Which compiled form to read. Callers always name the SPIR-V file
     * ("x.spv"); a device that takes no SPIR-V but takes MSL (Metal, on
     * macOS) reads "x.msl" instead, made from the .spv by the build
     * (CMakeLists.txt, perdia_add_shader). SPIRV-Cross, which writes the MSL,
     * renames the GLSL 'main' to 'main0' (Metal reserves 'main'). */
    const bool use_msl = (SDL_GetGPUShaderFormats(gpu) & SDL_GPU_SHADERFORMAT_SPIRV) == 0 &&
                         (SDL_GetGPUShaderFormats(gpu) & SDL_GPU_SHADERFORMAT_MSL) != 0;
    size_t name_len = SDL_strlen(filename);
    const bool is_spv = name_len > 4 && SDL_strcmp(filename + name_len - 4, ".spv") == 0;

    /* Build "<folder of the executable>/shaders/<filename>" in two steps,
     * each into a fixed-size buffer on the stack (see core/paths.h). For MSL
     * the ".spv" ending is swapped for ".msl": '%.*s' prints only the first
     * name_len - 4 characters of filename (its length must be an int). */
    char relative[256];
    int len = (use_msl && is_spv)
                  ? SDL_snprintf(relative, sizeof relative, "shaders/%.*s.msl", (int)(name_len - 4), filename)
                  : SDL_snprintf(relative, sizeof relative, "shaders/%s", filename);
    char path[1024];
    if (len < 0 || (size_t)len >= sizeof relative || !asset_path(path, sizeof path, relative)) {
        SDL_Log("Shader path too long: %s", filename);
        return NULL;
    }

    /* SDL_LoadFile reads the whole file into memory that SDL allocates on
     * the HEAP. Unlike stack memory, heap memory isn't freed automatically,
     * so the CALLER must SDL_free it once the GPU has its copy. */
    void *code = SDL_LoadFile(path, out_size);
    if (code == NULL) {
        SDL_Log("Failed to load shader '%s': %s", path, SDL_GetError());
        startup_fail(STARTUP_FILES, path);
        return NULL;
    }
    *out_msl = use_msl;
    return code;
}

SDL_GPUShader *shader_load_storage(SDL_GPUDevice *gpu, const char *filename, SDL_GPUShaderStage stage,
                                   Uint32 num_samplers, Uint32 num_storage_buffers, Uint32 num_uniform_buffers)
{
    size_t size = 0;
    bool msl = false;
    void *code = shader_read(gpu, filename, &size, &msl);   /* OWNED here: freed below */
    if (code == NULL) return NULL;

    SDL_GPUShaderCreateInfo info = {
        .code                = code,
        .code_size           = size,
        .entrypoint          = msl ? "main0" : "main",
        .format              = msl ? SDL_GPU_SHADERFORMAT_MSL : SDL_GPU_SHADERFORMAT_SPIRV,
        .stage               = stage,
        .num_samplers        = num_samplers,
        .num_storage_buffers = num_storage_buffers,
        .num_uniform_buffers = num_uniform_buffers,
    };
    SDL_GPUShader *shader = gpu_create_shader(gpu, &info, "shader");   /* render/gpu_ledger.h: counted */

    /* The GPU driver has copied what it needs, so our copy can go. Freeing
     * here (whether or not creation succeeded) means there's only one exit
     * path to get right. */
    SDL_free(code);

    if (shader == NULL) {
        SDL_Log("SDL_CreateGPUShader('%s') failed: %s", filename, SDL_GetError());
    }
    return shader;
}
