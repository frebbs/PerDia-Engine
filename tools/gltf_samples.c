/* =============================================================================
 * tools/gltf_samples.c: writes the engine's five glTF samples into a folder
 *
 *     perdia_gltf_samples FOLDER     writes FOLDER/box.glb, FOLDER/bar.glb, FOLDER/figure.glb, FOLDER/face.glb
 *                                    and FOLDER/materials.glb
 *
 * The models are systems/gltf_samples.h's: a textured box, a bar of two
 * joints with three short clips, a walking figure of sixteen joints, a
 * face with three morph targets, and the materials (balls by metalness and
 * roughness, a normal-mapped panel, a glowing strip, a leaf, a pane),
 * written from code by systems/gltf_write.h. The build runs this into the
 * labs' folder (<build>/labs/models/), where the GLTF, ANIMATION, MORPH and
 * PBR labs read them. Exit code 0 when all five were written.
 * ============================================================================= */

#include <SDL3/SDL.h>
#include "systems/gltf_samples.h"

int main(int argc, char **argv)
{
    if (argc != 2) {
        SDL_Log("usage: perdia_gltf_samples FOLDER");
        return 2;
    }
    if (!SDL_CreateDirectory(argv[1])) {   /* (true when it is there already) */
        SDL_Log("perdia_gltf_samples: cannot make %s: %s", argv[1], SDL_GetError());
        return 1;
    }
    char box[1024], bar[1024], figure[1024], face[1024], materials[1024];
    SDL_snprintf(box, sizeof box, "%s/box.glb", argv[1]);
    SDL_snprintf(bar, sizeof bar, "%s/bar.glb", argv[1]);
    SDL_snprintf(figure, sizeof figure, "%s/figure.glb", argv[1]);
    SDL_snprintf(face, sizeof face, "%s/face.glb", argv[1]);
    SDL_snprintf(materials, sizeof materials, "%s/materials.glb", argv[1]);
    const bool ok = gltf_sample_box(box) && gltf_sample_bar(bar) && gltf_sample_figure(figure) && gltf_sample_face(face) &&
                    gltf_sample_materials(materials);
    SDL_Quit();
    return ok ? 0 : 1;
}
