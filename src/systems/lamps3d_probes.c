/* =============================================================================
 * systems/lamps3d_probes.c: a pool's lamps as layers of a probe bake (see
 * systems/lamps3d_probes.h)
 *
 * lamps3_probe_layers gives each lamp a GROUP number first (the rules in
 * the header), then each group a layer: the first 13 their own, every one
 * after merged into the kept group nearest it. A group's centre is its
 * lamps' places averaged with their powers as weights.
 * ============================================================================= */
#include "systems/lamps3d_probes.h"

#include <SDL3/SDL.h>
#include "render3d/depth3d_probes.h"
#include "systems/links3d_level.h"   /* LAMPS3_KEY_GROUP */

enum {
    NOT_BAKED = -1,
    STATIC = -2,                                                  /* (a group number for the static layer) */
    MAX_GROUP_LAYERS = PROBE3_MAX_LAYERS - PROBE3_LAYER_LAMPS,   /* 13 */
};

/* The light lamp 'l' sends out, as a weight: its colour's mean x its radius squared. */
static float lamp_power(const Lamp3 *l)
{
    const Color c = l->lamp.light.color;
    const float r = SDL_max(l->lamp.light.radius, 0.0f);
    return SDL_max((c.r + c.g + c.b) / 3.0f, 0.0f) * r * r;
}

/* The group of lamp 'k' (0, 1, ... in the order groups are first met), STATIC or NOT_BAKED.
 * 'names' holds each group's level text group name ("" for a group of one lamp). */
static int group_of(const Lamps3 *ls, const Level3 *level, int k, const char *names[LAMPS3_MAX], int *groups)
{
    const Lamp3 *l = &ls->items[k];
    if (!l->active) return NOT_BAKED;
    const Level3Light *light = level != NULL && k < level->light_count ? &level->lights[k] : NULL;
    const char *group = light != NULL ? level3_value_text(light->values, light->value_count, LAMPS3_KEY_GROUP) : "";
    const bool own = light == NULL || l->pattern != LAMP3_STEADY || light->name[0] != '\0';
    if (!own && group[0] == '\0') return l->on || l->level > 0.0f ? STATIC : NOT_BAKED;
    if (!own) {
        for (int g = 0; g < *groups; g++) {
            if (names[g][0] != '\0' && SDL_strcmp(names[g], group) == 0) return g;
        }
    }
    names[*groups] = own ? "" : group;
    return (*groups)++;
}

/* Each group's centre (power-weighted) into 'centre'. */
static void group_centres(const Lamps3 *ls, const int *group, const float *power, int groups, Vec3 *centre)
{
    float sum[LAMPS3_MAX] = { 0 };
    for (int g = 0; g < groups; g++) centre[g] = vec3(0.0f, 0.0f, 0.0f);
    for (int k = 0; k < ls->count; k++) {
        const int g = group[k];
        if (g < 0) continue;
        const float w = SDL_max(power[k], 1e-6f);   /* a black lamp still places its group */
        centre[g] = vec3_add(centre[g], vec3_scale(ls->items[k].lamp.light.pos, w));
        sum[g] += w;
    }
    for (int g = 0; g < groups; g++) centre[g] = vec3_scale(centre[g], 1.0f / SDL_max(sum[g], 1e-6f));
}

void lamps3_probe_layers(const Lamps3 *ls, const Level3 *level, Lamps3Probes *out)
{
    SDL_zerop(out);
    const char *names[LAMPS3_MAX];
    int group[LAMPS3_MAX];
    int groups = 0;
    const int count = SDL_clamp(ls->count, 0, LAMPS3_MAX);
    for (int k = 0; k < count; k++) {
        group[k] = group_of(ls, level, k, names, &groups);
        out->power[k] = lamp_power(&ls->items[k]);
    }
    /* Groups 0 .. 12 keep a layer each; each later one joins the kept group nearest it. */
    int layer_of_group[LAMPS3_MAX];
    Vec3 centre[LAMPS3_MAX];
    group_centres(ls, group, out->power, groups, centre);
    const int kept = SDL_min(groups, MAX_GROUP_LAYERS);
    for (int g = 0; g < groups; g++) {
        if (g < kept) {
            layer_of_group[g] = PROBE3_LAYER_LAMPS + g;
            continue;
        }
        int best = 0;
        float best_d = 1e30f;
        for (int h = 0; h < kept; h++) {
            const float dist = vec3_length(vec3_sub(centre[g], centre[h]));
            if (dist < best_d) { best = h; best_d = dist; }   /* the first of equals: the same every run */
        }
        layer_of_group[g] = PROBE3_LAYER_LAMPS + best;
        out->merged++;
    }
    for (int k = 0; k < count; k++) {
        const int g = group[k];
        out->layer[k] = (Sint8)(g == NOT_BAKED ? -1 : g == STATIC ? PROBE3_LAYER_STATIC : layer_of_group[g]);
    }
    out->lamps = count;
    out->groups = groups;
    out->layer_count = PROBE3_LAYER_LAMPS + kept;
}

int lamps3_probe_lamps(const Lamps3 *ls, const Lamps3Probes *map, Probe3Lamp *out, int max)
{
    int n = 0;
    for (int k = 0; k < map->lamps && k < ls->count && n < max; k++) {
        if (map->layer[k] < 0) continue;
        out[n++] = probe3_lamp(&ls->items[k].lamp, map->layer[k]);
    }
    return n;
}

void lamps3_probe_weights(const Lamps3 *ls, const Lamps3Probes *map, float alpha, Color *weights)
{
    float lit[PROBE3_MAX_LAYERS] = { 0 }, power[PROBE3_MAX_LAYERS] = { 0 };
    for (int k = 0; k < map->lamps && k < ls->count; k++) {
        const int layer = map->layer[k];
        if (layer < PROBE3_LAYER_LAMPS || layer >= PROBE3_MAX_LAYERS) continue;
        lit[layer] += map->power[k] * lamps3_brightness(ls, k, alpha);
        power[layer] += map->power[k];
    }
    for (int layer = PROBE3_LAYER_LAMPS; layer < map->layer_count && layer < PROBE3_MAX_LAYERS; layer++) {
        const float b = power[layer] > 0.0f ? lit[layer] / power[layer] : 0.0f;
        weights[layer] = (Color){ b, b, b, 1.0f };
    }
}

void lamps3_probes_feed(const Lamps3 *ls, const Lamps3Probes *map, Depth3 *d, float alpha)
{
    if (!depth3_probes_bound(d)) return;
    Color weights[PROBE3_MAX_LAYERS];
    lamps3_probe_weights(ls, map, alpha, weights);
    for (int layer = PROBE3_LAYER_LAMPS; layer < map->layer_count && layer < PROBE3_MAX_LAYERS; layer++) {
        depth3_probes_set_weight(d, layer, weights[layer]);
    }
}
