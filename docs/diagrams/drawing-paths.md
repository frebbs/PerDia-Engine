# The three drawing paths

The three kinds of game differ in how the world reaches the screen. Choosing one is choosing a path; the
[contents](../MAKING_A_GAME.md#what-kind-of-game) compares their costs.

```mermaid
flowchart LR
    subgraph flat["2D"]
        a1["world units"] --> a2["render/camera.h: camera_begin"] --> a3["neon_line, neon_poly, shape_draw, renderer_sprite"]
    end
    subgraph projected["3D projected"]
        b1["Vec3 points"] --> b2["View3 / View3R: view3_project, depth"] --> b3["Painter3: add, sort far to near"] --> b4["mesh3_draw_oriented, view3_line, view3_triangle (clipped)"]
    end
    subgraph depth["3D depth"]
        c1["Vec3 solids: brushes, shape3d, props3d"] --> c2["Depth3: depth3_polygon, shape_box_in..."] --> c3["GPU: shadow pass, lit pass with a depth buffer"] --> c4["one HDR picture"]
    end
    a3 --> batch["the 2D batch, then post effects"]
    b4 --> batch
    c4 --> batch
```

- **2D** draws in the screen's 1920 x 1080 units, or world units through a camera. Cheapest; no sorting.
- **Projected** turns each 3D point into a screen point on the CPU and draws lines and flat triangles into the same
  batch. No depth buffer, so things are sorted far to near; best for things in open space seen from outside (craft, rocks,
  a land of tiles). The batch holds 65536 vertices a frame (`renderer_stats`).
- **Depth** records its own GPU passes with a depth buffer, a sun with shadows, 16 lights of the scene's own and up to 4,096 more a frame, clustered (`render3d/depth3d_lights.h`); order no
  longer matters, so rooms seen from inside work. It costs GPU objects (`depth3_init`, released by `GAME_GPU_SHUTDOWN`).
