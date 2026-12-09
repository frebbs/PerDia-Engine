/* =============================================================================
 * render/gpu_ledger.c: an account of every GPU object (see gpu_ledger.h)
 *
 * THE TABLE OF LIVE OBJECTS is an "open addressing" hash table: an array of
 * slots, twice as many as objects it may hold, each slot empty (handle NULL)
 * or one live object. An object's HOME slot comes from its address (the
 * hash); if that slot is taken, the next free one after it is used (linear
 * probing). Looking an address up walks from its home until it finds it or
 * an empty slot. Removing one moves the slots after it back where a lookup
 * would still find them ("backward shift"), so no "deleted" markers pile up.
 *
 * Everything is static memory: no allocation, ever.
 * ============================================================================= */
#include "render/gpu_ledger.h"

#include "render/gpu_budget.h"   /* gpu_budget_allow: weighed before SDL is asked */

#include <stdint.h>   /* uintptr_t: an address as a number */

enum {
    SLOTS = GPU_LEDGER_MAX_LIVE * 2,   /* half full at most: short walks */
    SLOT_MASK = SLOTS - 1,             /* SLOTS is a power of two, so 'i & SLOT_MASK' wraps i round */
    BAD_LOG_LIMIT = 16,                /* bad releases logged one by one; the rest only counted */
};

typedef struct Slot {
    const void *handle;   /* the object's address; NULL: an empty slot */
    Uint64      bytes;
    Uint8       kind;     /* a GpuKind */
    Uint8       tag;      /* index into g.tags */
} Slot;

typedef struct TagLine {
    const char *name;
    Uint32 live;
    Uint64 bytes, peak_bytes;
    Uint64 created, released;
    Uint32 frame_created, last_frame_created;
    Uint32 refused;
} TagLine;

/* The one ledger. 'static' at file level: private to this file, and zeroed
 * before main() runs (so an empty ledger needs no init call). */
static struct {
    Slot    slots[SLOTS];
    TagLine tags[GPU_LEDGER_MAX_TAGS];
    int     tag_count;
    Uint32  live[GPU_KIND_COUNT];
    Uint64  live_bytes[GPU_KIND_COUNT];
    Uint64  bytes, peak_bytes;
    Uint32  count;
    Uint64  created, released;
    Uint32  frame_created, frame_released;   /* this frame, so far */
    Uint64  frame_created_bytes;
    Uint32  last_created, last_released;     /* the last finished frame */
    Uint64  last_created_bytes;
    Uint32  bad_releases, untracked, leaked;
    /* The objects past the table, by kind. No slot remembers one of them,
     * so its bytes and tag are not known when it is released: their bytes
     * are pooled here, and each release takes the pool's average out (the
     * last one takes what is left, so an empty pool is exactly 0 bytes). */
    Uint32  past_live[GPU_KIND_COUNT];
    Uint64  past_bytes[GPU_KIND_COUNT];
    Uint32  refused;                  /* makes the budget refused */
    Uint64  refused_bytes;
    const char *last_refused;         /* the latest one's tag (borrowed: static) */
} g;

static SDL_SpinLock g_lock;   /* 0: unlocked. Guards 'g' (the art stream or a game's thread may make textures) */

/* ---- Pure helpers ---------------------------------------------------------------- */

static Uint32 home_slot(const void *handle)
{
    /* Fibonacci hashing: multiply by 2^64 / golden ratio, keep the top bits.
     * The low 4 bits of an allocation's address are always 0, so they go first. */
    const Uint64 h = ((Uint64)(uintptr_t)handle >> 4) * 0x9E3779B97F4A7C15ull;
    return (Uint32)(h >> 49) & SLOT_MASK;   /* 64 - 49 = 15 bits: 32768 slots */
}

/* The slot holding 'handle', or -1. */
static int find_slot(const void *handle)
{
    for (Uint32 i = home_slot(handle), n = 0; n < SLOTS; i = (i + 1) & SLOT_MASK, n++) {
        if (g.slots[i].handle == handle) return (int)i;
        if (g.slots[i].handle == NULL) return -1;
    }
    return -1;
}

/* Empties slot 'i', moving later slots of the same run back (see the top). */
static void remove_slot(Uint32 i)
{
    Uint32 j = i;
    for (;;) {
        j = (j + 1) & SLOT_MASK;
        if (g.slots[j].handle == NULL) break;
        const Uint32 k = home_slot(g.slots[j].handle);
        /* Slot j's entry may move back to i only if its home is NOT in the
         * stretch (i, j] (going round the end of the array if j < i). */
        const bool home_between = (i <= j) ? (k > i && k <= j) : (k > i || k <= j);
        if (!home_between) {
            g.slots[i] = g.slots[j];
            i = j;
        }
    }
    g.slots[i].handle = NULL;
}

/* The tag's index, added if new (the last one takes every tag past the table). */
static Uint8 tag_index(const char *tag)
{
    if (tag == NULL) tag = "untagged";
    for (int i = 0; i < g.tag_count; i++) {
        /* Usually the same literal: the pointer comparison finds it at once. */
        if (g.tags[i].name == tag || SDL_strcmp(g.tags[i].name, tag) == 0) return (Uint8)i;
    }
    if (g.tag_count < GPU_LEDGER_MAX_TAGS - 1) {
        g.tags[g.tag_count].name = tag;
        return (Uint8)g.tag_count++;
    }
    /* The table is full: the last line takes every new tag. */
    g.tags[GPU_LEDGER_MAX_TAGS - 1].name = "other";
    g.tag_count = GPU_LEDGER_MAX_TAGS;
    return (Uint8)(GPU_LEDGER_MAX_TAGS - 1);
}

Uint64 gpu_ledger_texture_bytes(const SDL_GPUTextureCreateInfo *info)
{
    if (info == NULL) return 0;
    const bool volume = info->type == SDL_GPU_TEXTURETYPE_3D;
    const Uint32 layers = SDL_max(info->layer_count_or_depth, 1u);
    const Uint32 levels = SDL_max(info->num_levels, 1u);
    Uint64 total = 0;
    for (Uint32 l = 0; l < levels; l++) {
        const Uint32 w = SDL_max(info->width >> l, 1u), h = SDL_max(info->height >> l, 1u);
        const Uint32 depth = volume ? SDL_max(layers >> l, 1u) : layers;   /* a 3D texture's depth halves too */
        total += SDL_CalculateGPUTextureFormatSize(info->format, w, h, depth);
    }
    /* SDL_GPUSampleCount counts 1, 2, 4, 8 as 0, 1, 2, 3: one shifted left by it. */
    return total << (Uint32)info->sample_count;
}

/* ---- The core ------------------------------------------------------------------------ */

bool gpu_ledger_note_create(GpuKind kind, const char *tag, Uint64 bytes, const void *handle)
{
    if (handle == NULL || (int)kind < 0 || kind >= GPU_KIND_COUNT) return false;
    bool log_it = false;
    SDL_LockSpinlock(&g_lock);
    bool ok = find_slot(handle) < 0;
    if (ok) {
        const Uint8 t = tag_index(tag);
        TagLine *line = &g.tags[t];
        if (g.count - g.untracked < GPU_LEDGER_MAX_LIVE) {
            Uint32 i = home_slot(handle);
            while (g.slots[i].handle != NULL) i = (i + 1) & SLOT_MASK;
            g.slots[i] = (Slot){ handle, bytes, (Uint8)kind, t };
            line->live++;
            line->bytes += bytes;
            line->peak_bytes = SDL_max(line->peak_bytes, line->bytes);
        } else {
            /* Past the table: in the totals and its kind's pool, but in no
             * tag's live numbers, because its release could not take it out
             * of them again (a tag left above 0 for ever reads as a leak). */
            g.untracked++;
            g.past_live[kind]++;
            g.past_bytes[kind] += bytes;
        }
        line->created++;
        line->frame_created++;
        g.live[kind]++;
        g.live_bytes[kind] += bytes;
        g.count++;
        g.bytes += bytes;
        g.peak_bytes = SDL_max(g.peak_bytes, g.bytes);
        g.created++;
        g.frame_created++;
        g.frame_created_bytes += bytes;
    } else {
        g.bad_releases++;
        log_it = g.bad_releases <= BAD_LOG_LIMIT;
    }
    SDL_UnlockSpinlock(&g_lock);
    if (log_it) SDL_Log("GPU ledger: %s %p written twice (a release was missed?)", gpu_kind_name(kind), handle);
    return ok;
}

bool gpu_ledger_note_refused(const char *tag, Uint64 bytes)
{
    SDL_LockSpinlock(&g_lock);
    const Uint8 t = tag_index(tag);
    const bool first = g.tags[t].refused == 0;
    g.tags[t].refused++;
    g.refused++;
    g.refused_bytes += bytes;
    g.last_refused = g.tags[t].name;
    SDL_UnlockSpinlock(&g_lock);
    return first;
}

Uint32 gpu_ledger_refused(const char **last_tag)
{
    SDL_LockSpinlock(&g_lock);
    const Uint32 n = g.refused;
    if (last_tag != NULL) *last_tag = g.last_refused;
    SDL_UnlockSpinlock(&g_lock);
    return n;
}

bool gpu_ledger_note_release(GpuKind kind, const void *handle)
{
    if (handle == NULL) return false;
    SDL_LockSpinlock(&g_lock);
    const int i = find_slot(handle);
    bool ok = i >= 0 && g.slots[i].kind == (Uint8)kind;
    bool log_it = false;
    if (ok) {
        const Slot s = g.slots[i];   /* a copy: remove_slot moves the slots */
        remove_slot((Uint32)i);
        TagLine *line = &g.tags[s.tag];
        line->live--;
        line->bytes -= s.bytes;
        line->released++;
        g.live[kind]--;
        g.live_bytes[kind] -= s.bytes;
        g.count--;
        g.bytes -= s.bytes;
        g.released++;
        g.frame_released++;
    } else if (i < 0 && (int)kind >= 0 && kind < GPU_KIND_COUNT && g.past_live[kind] > 0) {
        /* One of the objects past the table (which one cannot be told):
         * its kind's pool gives up its average, or all of it if this is
         * the pool's last. */
        const Uint64 share = g.past_bytes[kind] / g.past_live[kind];
        ok = true;
        g.past_live[kind]--;
        g.past_bytes[kind] -= share;
        g.untracked--;
        g.live[kind]--;
        g.live_bytes[kind] -= share;
        g.count--;
        g.bytes -= share;
        g.released++;
        g.frame_released++;
    } else {
        g.bad_releases++;
        log_it = g.bad_releases <= BAD_LOG_LIMIT;
    }
    SDL_UnlockSpinlock(&g_lock);
    if (log_it) SDL_Log("GPU ledger: release of a %s %p it never saw made (or of another kind)", gpu_kind_name(kind), handle);
    return ok;
}

void gpu_ledger_frame_end(void)
{
    SDL_LockSpinlock(&g_lock);
    g.last_created = g.frame_created;
    g.last_released = g.frame_released;
    g.last_created_bytes = g.frame_created_bytes;
    g.frame_created = g.frame_released = 0;
    g.frame_created_bytes = 0;
    for (int i = 0; i < g.tag_count; i++) {
        g.tags[i].last_frame_created = g.tags[i].frame_created;
        g.tags[i].frame_created = 0;
    }
    SDL_UnlockSpinlock(&g_lock);
}

void gpu_ledger_reset(void)
{
    SDL_LockSpinlock(&g_lock);
    SDL_zero(g);
    SDL_UnlockSpinlock(&g_lock);
}

/* ---- Reading it ---------------------------------------------------------------------- */

void gpu_ledger_totals(GpuLedgerTotals *out)
{
    SDL_LockSpinlock(&g_lock);
    for (int k = 0; k < GPU_KIND_COUNT; k++) {
        out->live[k] = g.live[k];
        out->live_bytes[k] = g.live_bytes[k];
    }
    out->bytes = g.bytes;
    out->peak_bytes = g.peak_bytes;
    out->count = g.count;
    out->created = g.created;
    out->released = g.released;
    out->frame_created = g.last_created;
    out->frame_released = g.last_released;
    out->frame_created_bytes = g.last_created_bytes;
    out->bad_releases = g.bad_releases;
    out->untracked = g.untracked;
    out->refused = g.refused;
    out->refused_bytes = g.refused_bytes;
    SDL_UnlockSpinlock(&g_lock);
}

Uint64 gpu_ledger_live_bytes(void)
{
    SDL_LockSpinlock(&g_lock);
    const Uint64 bytes = g.bytes;
    SDL_UnlockSpinlock(&g_lock);
    return bytes;
}

Uint32 gpu_ledger_live_count(void)
{
    SDL_LockSpinlock(&g_lock);
    const Uint32 count = g.count;
    SDL_UnlockSpinlock(&g_lock);
    return count;
}

int gpu_ledger_tag_count(void)
{
    SDL_LockSpinlock(&g_lock);
    const int n = g.tag_count;
    SDL_UnlockSpinlock(&g_lock);
    return n;
}

bool gpu_ledger_tag(int i, GpuLedgerTag *out)
{
    SDL_LockSpinlock(&g_lock);
    const bool ok = i >= 0 && i < g.tag_count;
    if (ok) {
        const TagLine *t = &g.tags[i];
        *out = (GpuLedgerTag){ t->name, t->live, t->bytes, t->peak_bytes, t->created, t->released, t->last_frame_created,
                               t->refused };
    }
    SDL_UnlockSpinlock(&g_lock);
    return ok;
}

const char *gpu_kind_name(GpuKind kind)
{
    switch (kind) {
    case GPU_KIND_BUFFER:   return "buffer";
    case GPU_KIND_TEXTURE:  return "texture";
    case GPU_KIND_TRANSFER: return "transfer buffer";
    case GPU_KIND_SAMPLER:  return "sampler";
    case GPU_KIND_PIPELINE: return "pipeline";
    case GPU_KIND_SHADER:   return "shader";
    case GPU_KIND_COMPUTE:  return "compute pipeline";
    case GPU_KIND_COUNT:    break;
    }
    return "?";
}

void gpu_ledger_format(char *out, size_t size)
{
    if (size == 0) return;
    GpuLedgerTotals t;
    gpu_ledger_totals(&t);
    const double mb = 1024.0 * 1024.0;
    SDL_snprintf(out, size,
                 "gpu memory: %.1f MB in %u buffers / %u textures / %u transfer (%.1f MB), %u samplers, %u pipelines, %u compute, %u shaders "
                 "(peak %.1f MB) | created last frame %u",
                 (double)t.bytes / mb, t.live[GPU_KIND_BUFFER], t.live[GPU_KIND_TEXTURE], t.live[GPU_KIND_TRANSFER],
                 (double)t.live_bytes[GPU_KIND_TRANSFER] / mb, t.live[GPU_KIND_SAMPLER], t.live[GPU_KIND_PIPELINE],
                 t.live[GPU_KIND_COMPUTE], t.live[GPU_KIND_SHADER], (double)t.peak_bytes / mb, t.frame_created);
    if (t.refused > 0) {
        /* Refusals by the budget (render/gpu_budget.h), only when there were
         * any: added after what is already written ('used' characters). */
        const size_t used = SDL_strlen(out);
        SDL_snprintf(out + used, size - used, " | REFUSED %u (%.1f MB)", t.refused, (double)t.refused_bytes / mb);
    }
}

Uint32 gpu_ledger_report_leaks(void)
{
    /* Kinds per tag, counted from the live table (shutdown only: a walk over every slot). */
    static Uint32 kinds[GPU_LEDGER_MAX_TAGS][GPU_KIND_COUNT];   /* static: 2 KB off the stack */
    SDL_LockSpinlock(&g_lock);
    SDL_zero(kinds);
    for (int i = 0; i < SLOTS; i++) {
        if (g.slots[i].handle != NULL) kinds[g.slots[i].tag][g.slots[i].kind]++;
    }
    const Uint32 leaked = g.count, bad = g.bad_releases, untracked = g.untracked;
    Uint64 past_bytes = 0;
    for (int k = 0; k < GPU_KIND_COUNT; k++) past_bytes += g.past_bytes[k];
    const int tag_count = g.tag_count;
    g.leaked = leaked;
    SDL_UnlockSpinlock(&g_lock);
    for (int t = 0; t < tag_count; t++) {
        GpuLedgerTag line;
        if (!gpu_ledger_tag(t, &line) || line.live == 0) continue;
        char what[160] = "";
        size_t at = 0;
        for (int k = 0; k < GPU_KIND_COUNT && at < sizeof what; k++) {
            if (kinds[t][k] == 0) continue;
            at += (size_t)SDL_snprintf(what + at, sizeof what - at, "%s%u %s", at > 0 ? ", " : "", kinds[t][k], gpu_kind_name((GpuKind)k));
        }
        SDL_Log("GPU LEAK | %-22s %u alive, %.2f MB (%s)", line.tag, line.live, (double)line.bytes / (1024.0 * 1024.0), what);
    }
    if (untracked > 0) {
        SDL_Log("GPU LEAK | %u objects past the ledger's table, %.2f MB, their tags not known", untracked,
                (double)past_bytes / (1024.0 * 1024.0));
    }
    if (bad > 0) SDL_Log("GPU ledger: %u releases of objects it never saw made", bad);
    if (leaked == 0) SDL_Log("GPU ledger: every GPU object was released");
    return leaked;
}

Uint32 gpu_ledger_leaked(void)
{
    SDL_LockSpinlock(&g_lock);
    const Uint32 n = g.leaked;
    SDL_UnlockSpinlock(&g_lock);
    return n;
}

/* ---- The wrappers -------------------------------------------------------------------- */

SDL_GPUBuffer *gpu_create_buffer(SDL_GPUDevice *gpu, const SDL_GPUBufferCreateInfo *info, const char *tag)
{
    if (!gpu_budget_allow(tag, info->size)) return NULL;   /* refused: counted and logged, SDL not asked */
    SDL_GPUBuffer *b = SDL_CreateGPUBuffer(gpu, info);
    if (b != NULL) (void)gpu_ledger_note_create(GPU_KIND_BUFFER, tag, info->size, b);
    return b;
}

void gpu_release_buffer(SDL_GPUDevice *gpu, SDL_GPUBuffer *buffer)
{
    if (gpu == NULL || buffer == NULL) return;
    (void)gpu_ledger_note_release(GPU_KIND_BUFFER, buffer);
    SDL_ReleaseGPUBuffer(gpu, buffer);   /* freed by SDL when the GPU is done with it */
}

SDL_GPUTexture *gpu_create_texture(SDL_GPUDevice *gpu, const SDL_GPUTextureCreateInfo *info, const char *tag)
{
    if (!gpu_budget_allow(tag, gpu_ledger_texture_bytes(info))) return NULL;
    SDL_GPUTexture *t = SDL_CreateGPUTexture(gpu, info);
    if (t != NULL) (void)gpu_ledger_note_create(GPU_KIND_TEXTURE, tag, gpu_ledger_texture_bytes(info), t);
    return t;
}

void gpu_release_texture(SDL_GPUDevice *gpu, SDL_GPUTexture *texture)
{
    if (gpu == NULL || texture == NULL) return;
    (void)gpu_ledger_note_release(GPU_KIND_TEXTURE, texture);
    SDL_ReleaseGPUTexture(gpu, texture);
}

SDL_GPUTransferBuffer *gpu_create_transfer(SDL_GPUDevice *gpu, const SDL_GPUTransferBufferCreateInfo *info, const char *tag)
{
    if (!gpu_budget_allow(tag, info->size)) return NULL;
    SDL_GPUTransferBuffer *t = SDL_CreateGPUTransferBuffer(gpu, info);
    if (t != NULL) (void)gpu_ledger_note_create(GPU_KIND_TRANSFER, tag, info->size, t);
    return t;
}

void gpu_release_transfer(SDL_GPUDevice *gpu, SDL_GPUTransferBuffer *transfer)
{
    if (gpu == NULL || transfer == NULL) return;
    (void)gpu_ledger_note_release(GPU_KIND_TRANSFER, transfer);
    SDL_ReleaseGPUTransferBuffer(gpu, transfer);
}

SDL_GPUSampler *gpu_create_sampler(SDL_GPUDevice *gpu, const SDL_GPUSamplerCreateInfo *info, const char *tag)
{
    SDL_GPUSampler *s = SDL_CreateGPUSampler(gpu, info);
    if (s != NULL) (void)gpu_ledger_note_create(GPU_KIND_SAMPLER, tag, 0, s);
    return s;
}

void gpu_release_sampler(SDL_GPUDevice *gpu, SDL_GPUSampler *sampler)
{
    if (gpu == NULL || sampler == NULL) return;
    (void)gpu_ledger_note_release(GPU_KIND_SAMPLER, sampler);
    SDL_ReleaseGPUSampler(gpu, sampler);
}

SDL_GPUGraphicsPipeline *gpu_create_pipeline(SDL_GPUDevice *gpu, const SDL_GPUGraphicsPipelineCreateInfo *info, const char *tag)
{
    SDL_GPUGraphicsPipeline *p = SDL_CreateGPUGraphicsPipeline(gpu, info);
    if (p != NULL) (void)gpu_ledger_note_create(GPU_KIND_PIPELINE, tag, 0, p);
    return p;
}

void gpu_release_pipeline(SDL_GPUDevice *gpu, SDL_GPUGraphicsPipeline *pipeline)
{
    if (gpu == NULL || pipeline == NULL) return;
    (void)gpu_ledger_note_release(GPU_KIND_PIPELINE, pipeline);
    SDL_ReleaseGPUGraphicsPipeline(gpu, pipeline);
}

SDL_GPUComputePipeline *gpu_create_compute_pipeline(SDL_GPUDevice *gpu, const SDL_GPUComputePipelineCreateInfo *info, const char *tag)
{
    SDL_GPUComputePipeline *p = SDL_CreateGPUComputePipeline(gpu, info);
    if (p != NULL) (void)gpu_ledger_note_create(GPU_KIND_COMPUTE, tag, 0, p);
    return p;
}

void gpu_release_compute_pipeline(SDL_GPUDevice *gpu, SDL_GPUComputePipeline *pipeline)
{
    if (gpu == NULL || pipeline == NULL) return;
    (void)gpu_ledger_note_release(GPU_KIND_COMPUTE, pipeline);
    SDL_ReleaseGPUComputePipeline(gpu, pipeline);
}

SDL_GPUShader *gpu_create_shader(SDL_GPUDevice *gpu, const SDL_GPUShaderCreateInfo *info, const char *tag)
{
    SDL_GPUShader *s = SDL_CreateGPUShader(gpu, info);
    if (s != NULL) (void)gpu_ledger_note_create(GPU_KIND_SHADER, tag, 0, s);
    return s;
}

void gpu_release_shader(SDL_GPUDevice *gpu, SDL_GPUShader *shader)
{
    if (gpu == NULL || shader == NULL) return;
    (void)gpu_ledger_note_release(GPU_KIND_SHADER, shader);
    SDL_ReleaseGPUShader(gpu, shader);
}
