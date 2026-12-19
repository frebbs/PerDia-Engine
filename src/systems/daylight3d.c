/* =============================================================================
 * systems/daylight3d.c: a DayLight into a Depth3Scene (systems/daylight3d.h)
 *
 * Field by field, each part behind its bit, so a test can hold the call to
 * "nothing else changes" by comparing every other byte of the scene.
 * ============================================================================= */

#include "systems/daylight3d.h"

void day3_apply(const DayLight *light, Depth3Scene *scene, unsigned what)
{
    if (what & DAY3_LIGHT) {
        scene->sun_dir = light->sun_dir;
        scene->sun = light->sun;
        scene->ambient = light->ambient;
        scene->sky_up = light->sky_up;
    }
    if (what & DAY3_SKY) {
        scene->sky_zenith = light->zenith;
        scene->fog = light->horizon;
    }
    if (what & DAY3_MOON) {
        scene->planet_dir = light->moon_dir;
        scene->planet_radius = light->moon_size;   /* 0 with no moon: none drawn */
        scene->planet_color = light->moon_disc;
    }
    if ((what & DAY3_EXPOSURE) && scene->lens.exposure == DEPTH3_EXPOSURE_MANUAL) {
        scene->lens.ev = light->ev;
    }
}
