# One frame

Each drawn frame (`states/play.c`, `play_draw`) the engine calls the game's `GAME_FRAME_INPUT` hook if it has one, then
`world_draw(world, renderer, art, ui_tick, alpha)`, with `alpha` how far the frame lies between the last tick and the
next. What `world_draw` does depends on the kind of game; all three end in the same 2D batch. Every run of the batch
remembers a layer (`render/layer.h`): the scene's runs are drawn into an HDR picture, then bloom, tone mapping and
the CRT filter (`render/postfx.h`), and the interface's runs are drawn last, over the finished picture.

```mermaid
flowchart TD
    begin["renderer_begin_frame (the engine)"] --> fi["GAME_FRAME_INPUT (optional)"] --> wd["world_draw(world, r, art, ui_tick, alpha)"]
    wd --> k2d["2D: camera_begin, neon lines, shapes, sprites, particles_draw, camera_end"]
    wd --> kproj["projected: View3 / View3R, painter3_clear, painter3_add per thing, painter3_sort, draw far to near"]
    wd --> kdepth["depth: depth3_begin, solids and props, depth3_end_casters, gun, depth3_end(scene)"]
    k2d --> hud["then the HUD, still in world_draw: screen units, last so it lies on top. In the scene (ui/hud.h, render/font.h), or in the interface's layer (ui/ui.h in the clean style, renderer_set_layer)"]
    kproj --> hud
    kdepth -- "own GPU passes: copy, sun shadow, lit HDR pass with depth and MSAA; the result goes in as one picture" --> hud
    hud --> batch["the 2D batch (render/renderer.h): everything above, in the order drawn"]
    batch --> scene["renderer_end_frame: the scene's runs into the HDR scene"]
    scene --> post["bloom, tone mapping, CRT, out to the window (render/postfx.h)"]
    post --> ui["the interface's runs over the finished picture, at the window's own pixels: RENDER_LAYER_UI, then RENDER_LAYER_SHOW"]
    post -. "a captured frame: the finished picture alone, unless PERDIA_SNAP_HUD or HostDesc.capture_layers adds layers" .-> cap["core/snap.h, the host's recorder"]
```

The HUD is drawn by the game's `world_draw` too (after `camera_end` in a 2D game), into the same batch: after the
world, so it lies on top and does not shake. A HUD drawn without naming a layer is in the scene and blooms with it;
one drawn after `renderer_set_layer(r, RENDER_LAYER_UI)`, or by the interface's pieces in the clean style, is drawn
after the post-effects, whatever the order of the calls. The screens round the game
(menus, pause) are drawn by the engine through the same renderer, in the scene.
