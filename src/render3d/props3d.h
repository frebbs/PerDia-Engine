/* =============================================================================
 * render3d/props3d.h: ready-made things for a 3D world, drawn into the lit pass
 *
 * WHAT. The common things of a 3D game's levels, each a VECTOR SHAPE built
 * from posed solids (render3d/shape3d.h) into a Depth3 pass (render3d/
 * depth3d.h): trees (broadleaf, pine, palm, dead), bushes, grass, mushrooms,
 * rocks, crates, barrels, wall panels, pillars, arches, door slabs, keycards,
 * pickup boxes (health, ammo), lamp posts, and two posed RIGS that walk,
 * attack, flinch and fall: a humanoid and a quadruped. More built things
 * (consoles, pipes, lockers, railings, wreckage) are in
 * render3d/props3d_fittings.h; rigs of rigid parts for machines in
 * render3d/mech3d.h.
 *
 * THE LOOK IS THE GAME'S. Each builder reads a small PARAMS struct (sizes,
 * shares, Paint colours and glows). A *_default function fills the engine's
 * values (a plain, readable look); a game changes what it wants, so two
 * games drawing the same tree look like two games.
 *
 * DETERMINISTIC. Everything a thing's shape varies by (a tree's lean, its
 * branches, a rock's facets) comes from its SEED through props3_hash01: the
 * same seed always draws the same thing, so nothing is stored and nothing is
 * random at draw time. What moves (the wind, a bob, a pose) comes from the
 * caller's clock in the Props3View, or from the arguments.
 *
 * DRAWING ONLY. Nothing here changes a game's state; the rules side of the
 * same things is in systems/ (doors3d.h, pickups3d.h, hazards3d.h,
 * walker3d.h). A thing that should block bodies is a solid of the game's
 * (a brush, a box): props3_tree_trunk_radius says how wide a trunk is drawn.
 *
 * COST. A near tree is about 150 to 350 triangles, a low one (Props3View.low)
 * about a third; a rig is about 40 boxes. Faces go through depth3_polygon:
 * no allocation, a few corners on the stack. They work in a collecting
 * Depth3 (depth3_begin_collect), so a game's drawing can be counted headless.
 *
 * Axes as render3d/math3d.h: x east, y up, z north; yaw 0 faces north. The
 * things placed by a FRAME (crates, barrels, walls, doors, pickups, rigs)
 * stand on the frame's origin with its y up and face its z; the plants and
 * rocks stand at a base point, upright.
 *
 * Recipe in docs/guide/3d-world-toolset.md. USED BY halls/
 * (game/scene_draw.c draws every kind; game/level.c sizes a trunk's solid).
 *
 * THE PATTERN, the same for every thing: a params struct from its *_default
 * (a value, returned by copy: change its fields freely), then a draw call
 * that READS it through a const pointer, adds faces to the Depth3 (BORROWED:
 * between depth3_begin and depth3_end) and keeps nothing. Nothing here
 * allocates, owns memory or has state between calls, so a game may make the
 * params once (a static const) or every frame (cheap: a few floats). No
 * events come out: the rules live in systems/.
 *
 * Example (from halls/game/scene_draw.c):
 *     Props3View view = props3_view_default();
 *     view.time = time;                                // the wind's clock
 *     Props3Tree tree = props3_tree_default(PROPS3_TREE_PINE);
 *     tree.height = 12.0f;                             // the game's change
 *     props3_tree(d, &view, pos, &tree, seed);         // upright at 'pos'
 *     const Frame3 f = frame3_yaw(pos, yaw);           // a built thing: by a frame
 *     Props3Crate crate = props3_crate_default();
 *     crate.skin = props3_skin(3, 4, 0.5f);            // optional: surfaces 3 and 4 ride with it
 *     props3_crate(d, &f, &crate);
 *     const Props3Solid solid = props3_crate_solid(&crate);
 *     props3_solid_box(&f, &solid, &mins, &maxs);      // the box the game's clip brush takes
 *     const Props3Lamp lamp = props3_lamp_default();
 *     scene.lights[scene.light_count++] = props3_lamp_post(d, pos, yaw, &lamp);
 *     Props3Limbs limbs;                               // a rig's frames, to hang a thing on
 *     props3_humanoid_limbs(d, &root, &h, &p, &limbs);
 *     const Frame3 *hand = &limbs.f[PROPS3_LIMB_HAND_R];
 * ============================================================================= */
#pragma once

#include <stdbool.h>
#include <SDL3/SDL_stdinc.h>
#include "render3d/depth3d.h"
#include "render3d/shape3d.h"

/* ---- Common ------------------------------------------------------------------ */

/* A repeatable number 0..1 from a seed and a counter 'k' (an integer hash:
 * a small change to either changes every bit). Pure: a game may use it to
 * scatter its own things. */
float props3_hash01(Uint32 seed, Uint32 k);

/* How the props are drawn this frame: the wind, the detail, the clock. */
typedef struct Props3View {
    float time;              /* seconds: the wind's clock (and anything that pulses) */
    Vec3  wind;              /* flat: the way the wind pushes; its length is how far a top sways, metres per
                              * metre of height, at a full gust (0: still air) */
    float flutter;           /* metres a leaf bobs per metre out from its stem (0: none) */
    bool  low;               /* fewer faces: a far thing */
    int   detail;            /* the depth3 detail picture (1..) bark, caps and stones wear; 0: none */
    float detail_strength;   /* its strength (depth3_set_detail) */
} Props3View;

/* Time 0, a light wind from the south-west, a little flutter, full faces, no
 * detail picture (strength 1 ready for one). A value: set .time each frame. */
Props3View props3_view_default(void);

/* A Paint 'c' with glow 'g' (a short way to write one). */
Paint props3_paint(Color c, float glow);

/* 'c' as a thing hurt 'flash' ago shows it (1 just hit .. 0 none, clamped):
 * white-hot for a moment, then fading through red; 'glow' is its own glow.
 * The barrels and rigs apply it themselves through their 'hurt' field. */
Paint props3_hurt_paint(float flash, Color c, float glow);

/* A SKIN: the textured SURFACES (render3d/depth3d_surface.h) a built thing
 * wears instead of its flat colours, and how their pictures are laid. The
 * pictures RIDE WITH the thing: they are placed in its own frame, not the
 * world's (render3d/depth3d_space.h: one more draw call a skinned thing),
 * so a crate turned 30 degrees, a door sliding open and a barrel knocked
 * over keep their planks and plating. All zero (what every *_default
 * gives): no skin, the thing as it was drawn before skins. A skinned part
 * is drawn in 'tint' (white when its alpha is 0: the pictures as painted),
 * still flashed by 'hurt' and keeping its paint's glow; parts that glow or
 * signal (a door's strips, a health box's cross, a hazard band) are never
 * skinned. Until the surface is loaded a skinned part keeps its Paint
 * (depth3_surface_usable), not the tint's white. */
typedef struct Props3Skin {
    int   body;              /* the surface (1..DEPTH3_MAX_SURFACES) of the main part: a crate's box, a barrel's
                              * drum, a door's slab, a pillar's shaft; 0: its Paint */
    int   trim;              /* ... of the second part: a crate's boards, a barrel's rims, a pillar's plinth and
                              * capital, a panel's frame; 0: its Paint */
    float size;              /* metres of the thing one metre of the pictures covers (0 counts as 1; 0.5: twice
                              * as fine as on a wall); a scaled frame scales it too */
    Vec3  shift;             /* moves the pictures over the thing, in their metres (two crates, two patches) */
    Color tint;              /* the skinned parts' colour over the pictures (alpha 0: white) */
} Props3Skin;

/* A skin of two surfaces at 'size' (no shift, white). Pure. */
Props3Skin props3_skin(int body, int trim, float size);

/* A thing's SOLID: the box that blocks, in the thing's own frame ('centre'
 * in the frame's coordinates, 'half' its half sizes along the frame's x, y
 * and z), taken from the same numbers its shape is drawn from, so what is
 * seen is what blocks. Each prop that blocks has a props3_<thing>_solid. */
typedef struct Props3Solid {
    Vec3 centre, half;
} Props3Solid;

/* The box round solid 's' of a thing drawn in frame 'f', square to the
 * world's axes, into '*mins' and '*maxs' (out, not NULL): what a game gives
 * its clip brush or its box of solids. A turned thing's box is the box
 * round the turned solid (larger: a crate at 45 degrees). 'f' and 's' are
 * read only; the frame's scale counts. */
void props3_solid_box(const Frame3 *f, const Props3Solid *s, Vec3 *mins, Vec3 *maxs);
/* The same for a thing drawn upright at 'base' with no frame (a rock, a lamp post). */
void props3_solid_box_at(Vec3 base, const Props3Solid *s, Vec3 *mins, Vec3 *maxs);

/* ---- Plants and rocks (upright at 'base', shaped by 'seed') ------------------ */

/* The kinds of tree props3_tree draws (PROPS3_TREE_KINDS: how many). */
typedef enum Props3TreeKind {
    PROPS3_TREE_BROADLEAF,   /* a trunk splitting into a few boughs under round clumps of leaves */
    PROPS3_TREE_PINE,        /* a straight trunk under stacked tiers of needles, narrowing to a point */
    PROPS3_TREE_PALM,        /* a tall curving trunk under a crown of drooping fronds */
    PROPS3_TREE_DEAD,        /* bare: a trunk and branches splitting into twigs */
    PROPS3_TREE_KINDS
} Props3TreeKind;

/* A TREE's look (props3_tree_default). Its height and seed set its size and
 * shape; the shares scale with the height. */
typedef struct Props3Tree {
    Props3TreeKind kind;     /* which builder draws it */
    float height;            /* metres, foot to top */
    float trunk_share;       /* the trunk's radius at its foot, as a share of the height */
    float lean;              /* radians: the most a seed leans it */
    float crown_share;       /* the crown's radius as a share of the height (broadleaf, pine) */
    int   crown;             /* clumps, tiers, fronds or branches (0: the kind's own) */
    Paint bark;              /* trunk and branches: the rock pattern, wearing the view's detail picture */
    Paint leaf;              /* the crown near the trunk ... */
    Paint leaf_tip;          /* ... and towards its tips (a glow here makes them glow) */
} Props3Tree;

/* The engine's tree of that kind (a broadleaf 8 m, a pine 10 m, a palm 9 m,
 * a dead tree 6 m; plain temperate colours). An unknown kind: a broadleaf. */
Props3Tree props3_tree_default(Props3TreeKind kind);
/* Draws a tree upright at 'base' (its foot) into 'd', swaying in the view's
 * wind; 'seed' picks its lean, branches and clumps (the same seed, the same
 * tree). 'v' and 't' are read only. Leaves the detail picture off after it. */
void props3_tree(Depth3 *d, const Props3View *v, Vec3 base, const Props3Tree *t, Uint32 seed);
/* The trunk's radius at its foot, metres: for the game's solid round it. */
float props3_tree_trunk_radius(const Props3Tree *t);

/* A BUSH's look (props3_bush_default): round clumps of leaves, some with berries. */
typedef struct Props3Bush {
    float size;              /* metres across, about as tall */
    int   clumps;            /* round clumps of leaves (0: from the seed, 4..7) */
    Paint leaf, leaf_tip;    /* the first clump's colour ... the last's */
    Paint berry;             /* small fruit or flowers on some clumps (glow 0 and black: none) */
    float berry_share;       /* the share of clumps with them */
} Props3Bush;

/* The engine's bush: 1.2 m, clumps from the seed, red berries on 40 %. */
Props3Bush props3_bush_default(void);
/* Draws a bush at 'base' into 'd' (it sways more than a tree; no berries
 * when the view is low). 'v' and 'b' are read only; 'seed' shapes it. */
void props3_bush(Depth3 *d, const Props3View *v, Vec3 base, const Props3Bush *b, Uint32 seed);

/* A GRASS TUFT's look (props3_grass_default): blades leaning out from its foot. */
typedef struct Props3Grass {
    float height;            /* metres, the tallest blade */
    int   blades;            /* (0: 10, or 5 when low) */
    float width;             /* a blade's half width at its foot, metres */
    Paint blade, tip;        /* the lower half of a blade, and (mixed 60 % to 'tip') its point */
} Props3Grass;

/* The engine's grass: 0.7 m, 10 blades (5 when low), two greens. */
Props3Grass props3_grass_default(void);
/* Draws a tuft at 'base' into 'd', swaying most of all the plants. 'v' and
 * 'g' are read only; 'seed' sets each blade's way, height and lean. */
void props3_grass(Depth3 *d, const Props3View *v, Vec3 base, const Props3Grass *g, Uint32 seed);

/* A MUSHROOM cluster's look (props3_mushroom_default): stalks under domed caps. */
typedef struct Props3Mushroom {
    float height;            /* metres to the top of its cap */
    float cap_share;         /* the cap's radius as a share of the height */
    int   count;             /* mushrooms in the cluster (1: one; 0: from the seed, 1..4) */
    Paint stalk, cap, gills; /* give the gills a glow for a glowing fungus */
    Paint spots;             /* spots on the cap (glow 0 and black: none) */
} Props3Mushroom;

/* The engine's mushroom: 0.35 m, a red cap with white spots, 1..4 from the seed. */
Props3Mushroom props3_mushroom_default(void);
/* Draws a cluster at 'base' into 'd': the first mushroom full height at the
 * base, the others smaller round it (no spots when low). 'v' and 'm' are
 * read only; 'seed' places them. */
void props3_mushroom(Depth3 *d, const Props3View *v, Vec3 base, const Props3Mushroom *m, Uint32 seed);

/* A ROCK's look (props3_rock_default): a faceted boulder with pebbles round it. */
typedef struct Props3Rock {
    float size;              /* metres across */
    float height_share;      /* its height as a share of the size */
    float roughness;         /* 0 smooth .. 1 jagged: how much the seed moves its facets */
    int   pebbles;           /* stones round its foot */
    Paint rock, pebble;      /* the boulder, the stones at its foot */
    Depth3Pattern pattern;   /* DEPTH3_PATTERN_ROCK: the shader's noisy stone */
    Props3Skin skin;         /* body: the boulder and its pebbles (the pictures laid upright at its base) */
} Props3Rock;

/* The engine's rock: 1.4 m across, 0.6 as tall, half rough, 3 pebbles, grey. */
Props3Rock props3_rock_default(void);
/* Draws a rock at 'base' into 'd'; it never sways. Its faces wear the view's
 * detail picture when the pattern is DEPTH3_PATTERN_ROCK. 'v' and 'r' are
 * read only; 'seed' moves its facets. Leaves the detail picture off after it. */
void props3_rock(Depth3 *d, const Props3View *v, Vec3 base, const Props3Rock *r, Uint32 seed);
/* The boulder's solid (upright at its base: props3_solid_box_at): a little
 * inside its widest facets, as high as its shoulder. Pure. */
Props3Solid props3_rock_solid(const Props3Rock *r);

/* ---- Built things (placed by a frame: standing on its origin, facing its z) - */

/* A CRATE's look (props3_crate_default): a box with boards along its edges. */
typedef struct Props3Crate {
    Vec3  half;              /* half its size along the frame's x, y, z */
    float frame_width;       /* the edge boards' width, metres */
    bool  brace;             /* a diagonal board across each side */
    Paint body, frame;       /* the box, the boards */
    Props3Skin skin;         /* body: the box; trim: the boards */
} Props3Crate;

/* The engine's crate: 1 m cube of brown wood, braced. */
Props3Crate props3_crate_default(void);
/* Draws a crate standing on frame 'f' (its foot at the origin) into 'd'.
 * 'f' and 'c' are read only. Its solid, if any, is the game's (a box of 'half'). */
void props3_crate(Depth3 *d, const Frame3 *f, const Props3Crate *c);
/* The crate's solid: its box. Pure. */
Props3Solid props3_crate_solid(const Props3Crate *c);

/* A BARREL's look (props3_barrel_default): a drum with rims, a band and a bung. */
typedef struct Props3Barrel {
    float radius, height;    /* metres */
    int   sides;             /* 6..12 */
    bool  hazard;            /* a band of hazard stripes (the shader's DEPTH3_PATTERN_STRIPES) and a glowing cap */
    float hurt;              /* 0..1: a hit's flash (props3_hurt_paint) */
    Paint body, rim, band, cap;   /* the drum, its two rims, the middle band, the bung (and a hazard's glowing lid) */
    Props3Skin skin;         /* body: the drum (and a plain barrel's band); trim: the rims and the bung */
} Props3Barrel;

/* The engine's barrel, 0.34 m radius, 1 m tall: steel blue, or with 'hazard'
 * red with a glowing yellow striped band and an orange cap. */
Props3Barrel props3_barrel_default(bool hazard);
/* Draws a barrel standing on frame 'f' into 'd', its body and band flashed
 * by 'hurt' (systems/hazards3d.h keeps the barrel's state). 'f' and 'b' are
 * read only. */
void props3_barrel(Depth3 *d, const Frame3 *f, const Props3Barrel *b);
/* The barrel's solid: the box round its drum. Pure. */
Props3Solid props3_barrel_solid(const Props3Barrel *b);

/* A WALL PANEL's look (props3_panel_default): a slab with a framed front face
 * (its +z side), seams between rows and a glowing strip. */
typedef struct Props3Panel {
    Vec3  half;              /* across (x), up (y: half the height), thickness (z) */
    float inset;             /* the panel's frame width, metres */
    int   rows;              /* panels up the wall (seams between them) */
    bool  light;             /* a glowing strip along it */
    float light_height;      /* the strip's height, as a share of the wall's */
    Paint body, frame, seam, strip;   /* the slab, its front frame, the seams, the glowing strip */
    Depth3Pattern pattern;   /* the face's shader pattern (DEPTH3_PATTERN_PANELS ...) */
    Props3Skin skin;         /* body: the slab; trim: its front frame */
} Props3Panel;

/* The engine's panel: 2 m wide, 3 m tall, 0.2 m thick, grey, 2 rows, a cyan strip. */
Props3Panel props3_panel_default(void);
/* Draws a wall panel standing on frame 'f' into 'd', its front facing the
 * frame's z. 'f' and 'p' are read only. (The draw function is named
 * props3_wall_panel, its params Props3Panel.) */
void props3_wall_panel(Depth3 *d, const Frame3 *f, const Props3Panel *p);
/* The panel's solid: its slab. Pure. */
Props3Solid props3_panel_solid(const Props3Panel *p);

/* A PILLAR's look (props3_pillar_default): a plinth, a shaft, a capital, a ring. */
typedef struct Props3Pillar {
    float radius, height;    /* the shaft's radius; the whole height, metres */
    int   sides;             /* faces round it */
    float base_height, cap_height;   /* the plinth and the capital, metres (wider by a share of the radius) */
    float flare;                     /* how much wider they are, a share of the radius */
    Paint body, trim;                /* the shaft; the plinth and capital */
    Paint ring;                      /* a glowing ring round the shaft (glow 0 and black: none) */
    Props3Skin skin;                 /* body: the shaft; trim: the plinth and the capital */
} Props3Pillar;

/* The engine's pillar: 3.5 m, 8 sides, pale stone, a cyan glowing ring. */
Props3Pillar props3_pillar_default(void);
/* Draws a pillar standing on frame 'f' into 'd'. The ring is drawn only if
 * its glow is above 0 (its colour alone does not count, unlike the plants'
 * berries and spots). 'f' and 'p' are read only. */
void props3_pillar(Depth3 *d, const Frame3 *f, const Props3Pillar *p);
/* The pillar's solid: the box round its plinth and capital (the widest part), its whole height. Pure. */
Props3Solid props3_pillar_solid(const Props3Pillar *p);

/* An ARCH's look (props3_arch_default): two posts and a half circle of blocks. */
typedef struct Props3Arch {
    float width;             /* the opening, metres between the posts */
    float height;            /* to the top of the posts (the arch springs from there) */
    float post;              /* a post's half width */
    float depth;             /* half its thickness along z */
    int   segments;          /* blocks round the curve */
    Paint body, keystone;    /* the blocks; the middle one, a little bigger */
    Props3Skin skin;         /* body: the posts and the blocks; trim: the keystone */
} Props3Arch;

/* The engine's arch: a 2.4 m opening, posts 2.6 m, 9 blocks, a glinting keystone. */
Props3Arch props3_arch_default(void);
/* Draws an arch standing on frame 'f' into 'd', the opening across the
 * frame's x, centred on its origin. 'f' and 'a' are read only. */
void props3_arch(Depth3 *d, const Frame3 *f, const Props3Arch *a);
/* One POST's solid ('side' below 0: the left one, on -x; else the right):
 * the opening between them is walked through. Pure. */
Props3Solid props3_arch_post_solid(const Props3Arch *a, int side);

/* A DOOR SLAB: its body, light strips in its key's colour on both faces (a
 * band across, one up each side), a thin glowing trim round each face's
 * edge, dark seams that split it into panels, and on a locked door a glowing
 * plate in the middle. The frame stands at the middle of the slab's foot, x
 * across the doorway, z through the slab; 'half' its half sizes in it. */
typedef struct Props3Door {
    Paint body;              /* the slab (a faint glow keeps it from reading as a hole in the dark) */
    Color key;               /* the strips' and trim's colour: the key's, or the plain door's */
    float strip_glow;        /* the strips' glow (props3_door_strip_glow) */
    float trim_glow;         /* the trim's, at a strip glow of 1.4 */
    bool  locked;            /* the plate in the middle */
    Color seam;
    Props3Skin skin;         /* body: the slab (its pictures slide with it); the strips, trim and seams stay */
} Props3Door;

/* The engine's door slab in 'key' (copied into the strips and trim): grey, a
 * strip glow of 0.7 if 'locked' (the pulse's low end), 1.4 if not. A game
 * sets strip_glow each frame from props3_door_strip_glow. */
Props3Door props3_door_default(Color key, bool locked);
/* Draws a slab on frame 'f' with half sizes 'half' (both from
 * props3_door_frame) into 'd'. Unlike the other built things its size is an
 * argument, not a params field. 'f' and 'p' are read only. */
void props3_door(Depth3 *d, const Frame3 *f, Vec3 half, const Props3Door *p);
/* The slab's solid for half sizes 'half' (it is the slab: a door's brush
 * moves with it, systems/doors3d.h). Pure. */
Props3Solid props3_door_solid(Vec3 half);
/* The frame and half sizes for a slab filling the box mins..maxs moved by
 * 'offset' (how far it has slid open, systems/doors3d.h): the thin side is
 * its z. Returns the frame; writes the half sizes to '*half' (out, not NULL). */
Frame3 props3_door_frame(Vec3 mins, Vec3 maxs, Vec3 offset, Vec3 *half);
/* The strips' glow: steady for a plain door (1.4) and for a locked one whose
 * key is held (1.8), pulsing at 'time' for one that cannot be opened
 * (0.7 .. 2.0). Pure. */
float props3_door_strip_glow(bool locked, bool may_pass, float time);

/* A KEYCARD hovering and turning over its spot: a flat glowing card with a
 * dark stripe and a chip. */
typedef struct Props3Keycard {
    float hover, bob, bob_rate;   /* metres over the spot, metres up and down, radians a second */
    float spin_rate;              /* radians a second */
    float tilt;                   /* radians it leans, to catch the light */
    float glow;                   /* the card's own glow (its colour is the key's, an argument) */
    Paint stripe, chip;
} Props3Keycard;

/* The engine's card: 0.8 m over its spot, bobbing 8 cm, turning, glowing 1.6. */
Props3Keycard props3_keycard_default(void);
/* Draws a card in colour 'key' over 'spot' at 'time' (seconds) into 'd'.
 * Unlike the pickups it places itself (no frame): the bob and spin come
 * from 'time' and the params, its bob's phase from spot.x. 'k' is read only. */
void props3_keycard(Depth3 *d, Vec3 spot, Color key, float time, const Props3Keycard *k);

/* PICKUP BOXES, standing on the frame (props3_pickup_frame bobs and turns one).
 * A HEALTH box: a white case with a red cross on its top and four sides. */
typedef struct Props3Health {
    Vec3  half;              /* half its size along the frame's x, y, z */
    Paint body, cross, handle;
    Props3Skin skin;         /* body: the case */
} Props3Health;

/* An AMMO box: a case with a band, rounds standing in it, its lid open. */
typedef struct Props3Ammo {
    Vec3  half;              /* half its size along the frame's x, y, z */
    int   rounds;            /* round tips standing in the open top */
    Paint body, band, rounds_paint, lid;
    Props3Skin skin;         /* body: the case; trim: its lid */
} Props3Ammo;

/* An ARMOUR pickup: a breastplate standing on its base, two shoulder plates
 * and a glowing badge, all boxes and tapers (no pictures). */
typedef struct Props3Armour {
    Vec3  half;              /* half its size along the frame's x, y, z: the plate's width, height and depth */
    Paint plate, trim, badge;
    Props3Skin skin;         /* plate: the breastplate; trim: the shoulder plates and the rim */
} Props3Armour;

/* The engine's boxes: a white health case with a glowing red cross; an olive
 * ammo case with a yellow band and 6 rounds; a steel-blue breastplate with a
 * glowing cyan badge. */
Props3Health props3_health_default(void);
Props3Ammo   props3_ammo_default(void);
Props3Armour props3_armour_default(void);
/* Draw a box standing on frame 'f' (props3_pickup_frame) into 'd'. 'f' and
 * the params are read only. Whether it is still there is the rules' (systems/pickups3d.h). */
void props3_health(Depth3 *d, const Frame3 *f, const Props3Health *h);
void props3_ammo(Depth3 *d, const Frame3 *f, const Props3Ammo *a);
void props3_armour(Depth3 *d, const Frame3 *f, const Props3Armour *a);
/* The frame of a pickup on 'spot': lifted by 'lift' (systems/pickups3d.h's
 * pickups3_bob gives it) and turned by 'yaw' (pickups3_spin). Pure; no time
 * argument: the caller's lift and yaw carry it. */
Frame3 props3_pickup_frame(Vec3 spot, float lift, float yaw);

/* A LAMP POST: a pole, an arm (or none) and a glowing lamp. It returns the
 * light it gives, for the caller to add to the scene (Depth3Scene.lights). */
typedef struct Props3Lamp {
    float height, pole_radius;   /* metres */
    float arm;               /* metres the lamp hangs out from the pole (0: on top) */
    Paint pole;              /* the pole, the arm and the lamp's housing */
    Color light;             /* the lamp's colour (HDR) */
    float glow;              /* the lamp's own glow */
    float light_radius;      /* the light's reach, metres */
    float light_strength;    /* x 'light' for the scene's light */
    Props3Skin skin;         /* body: the pole, the arm and the housing */
} Props3Lamp;

/* The engine's lamp: 3.2 m, a 0.6 m arm, a warm light reaching 9 m. */
Props3Lamp props3_lamp_default(void);
/* Draws a lamp post at 'base' turned by 'yaw' (the arm hangs out along its
 * z) into 'd', and RETURNS its light (a value: a point just under the lamp,
 * the reach, the colour x strength). The caller adds it to its Depth3Scene's
 * lights if there is room; this function does not. 'l' is read only. */
Depth3Light props3_lamp_post(Depth3 *d, Vec3 base, float yaw, const Props3Lamp *l);
/* The pole's solid (the lamp and its arm hang overhead and block nothing). Pure. */
Props3Solid props3_lamp_solid(const Props3Lamp *l);

/* ---- Rigs (render3d/props3d_rig.c) ---------------------------------------------
 *
 * A POSE is a short list of joint angles (radians; a limb's pitch is
 * positive BACK, forward negative) and two lengths. A game makes one from
 * what its creature is doing (props3_pose_walk...), may MIX two (so one
 * action flows into the next), and draws the rig in it. The rig is a tree of
 * frames from the root (at the feet, facing its z): the hips, the spine, the
 * shoulders and the neck from it, each limb from its joint. The _limbs forms
 * hand those frames back (Props3Limbs), so a game hangs its own things on a
 * limb; the example under "Example" at the top shows a lamp in a hand. */

/* The joints a Props3Pose holds, as indices into its v[] (PROPS3_JOINTS: how
 * many). Angles in radians; _L and _R are the rig's left and right. */
typedef enum Props3Joint {
    PROPS3_HUNCH,            /* the torso bent forward at the waist */
    PROPS3_FALL,             /* the whole body tipped back about the feet (pi/2: lying) */
    PROPS3_LEG_L, PROPS3_LEG_R, PROPS3_KNEE_L, PROPS3_KNEE_R,
    PROPS3_ARM_L, PROPS3_ARM_R, PROPS3_ELBOW_L, PROPS3_ELBOW_R,
    PROPS3_SPLAY,            /* the arms turned out to the sides */
    PROPS3_HEAD_ROLL, PROPS3_HEAD_PITCH, PROPS3_JAW,   /* the jaw: open by this */
    PROPS3_SWAY,             /* a lean from side to side */
    PROPS3_BOB,              /* metres up or down */
    PROPS3_JOINTS
} Props3Joint;

/* A HUMANOID's pose: one number a joint. A struct round the array, so a pose
 * is copied and returned by value (a bare array cannot be). */
typedef struct Props3Pose {
    float v[PROPS3_JOINTS];  /* indexed by Props3Joint */
} Props3Pose;

/* The pose makers: pure, a pose returned by value. In the attack, hurt and
 * dead poses 'phase' is the walk phase of the rest pose they start from.
 * Walking: 'phase' the walk cycle (radians: a full turn is two steps),
 * 'stride' 0 standing (an idle sway, breathing with the phase) .. 1 a full stride. */
Props3Pose props3_pose_walk(float phase, float stride);
/* An attack, 't' 0..1 through it: the arms raised through the wind-up (to
 * 'windup'), brought down hard, then back. */
Props3Pose props3_pose_attack(float phase, float t, float windup);
/* A flinch, 't' 0..1 through it: thrown back and recovering. */
Props3Pose props3_pose_hurt(float phase, float t);
/* Going down, 't' 0..1: the knees buckle, then over onto its back. */
Props3Pose props3_pose_dead(float phase, float t);
/* 'a' to 'b' by 'k' (0: a, 1: b; clamped to 0..1, so a 'k' a little past
 * either end gives that end, never a pose beyond it), joint by joint. 'a'
 * and 'b' are read only; the mix is returned. */
Props3Pose props3_pose_mix(const Props3Pose *a, const Props3Pose *b, float k);

/* A humanoid's PROPORTIONS: each a factor on that part of the standard
 * figure, so a game draws a lanky or a squat one from the same rig. 0 (a
 * zeroed field) and 1 both mean "as the standard figure": a struct left
 * zeroed draws exactly what the rig drew before it had proportions. Lengths
 * move the joints below them too (a longer thigh carries the knee, shin and
 * foot lower, and the pelvis rises so the feet still stand on the ground), so
 * the limb frames of props3_humanoid_limbs follow. Widths scale a part's
 * thickness (its x and z) about its own axis. */
typedef struct Props3Proportions {
    float upper_arm, forearm;    /* lengths: shoulder to elbow, elbow to wrist */
    float thigh, shin;           /* lengths: hip to knee, knee to ankle */
    float torso;                 /* length of the waist and chest together */
    float head;                  /* the head, jaw and neck, all dimensions (neck's foot stays) */
    float arm_width, leg_width;  /* thickness of both arm / both leg limbs */
    float torso_width;           /* thickness of the waist and chest */
    float shoulders;             /* the chest's width and the distance between the shoulders */
    float hips;                  /* the pelvis's width and the distance between the hips */
} Props3Proportions;

/* A HUMANOID's look (props3_humanoid_default): about 40 boxes on a tree of
 * frames, the size of a pmove3 body; its pose is a separate argument. */
typedef struct Props3Humanoid {
    float scale;             /* 1: about 1.8 m tall */
    float hunch;             /* added to the pose's (a stoop) */
    float reach;             /* added to both arms' (negative: held out ahead, a sleepwalker's reach) */
    float glow;              /* a faint glow of its own on every part, so it reads in the dark */
    float hurt;              /* 0..1: a hit's flash */
    Paint skin, shirt, trousers, shoes, eyes;   /* shoes: the hair too */
    Props3Proportions build;   /* zeroed (as the default): the standard figure */
} Props3Humanoid;

/* The engine's humanoid: 1.8 m, upright, a blue shirt, a faint glow, bright eyes. */
Props3Humanoid props3_humanoid_default(void);
/* Draws the humanoid standing on 'root' (at its feet, facing its z) in
 * 'pose' into 'd', every part flashed by 'hurt'. 'root', 'h' and 'pose' are
 * read only. A scale of 0 or less counts as 1; so does
 * any proportion of 0 or less (Props3Proportions). */
void props3_humanoid(Depth3 *d, const Frame3 *root, const Props3Humanoid *h, const Props3Pose *pose);

/* The humanoid's parts, as indices into a Props3Limbs (PROPS3_LIMBS: how
 * many). Each limb's frame has its origin at the joint it turns about (the
 * hip, the knee, the shoulder, the elbow, the wrist, the ankle, the neck's
 * foot) and its y along the limb AWAY from the hand or foot (so the hand
 * hangs down its -y: its palm about (0, -0.05, 0), the fingers' ends at
 * (0, -0.11, 0)); its z faces where the figure faces when the limb hangs
 * straight down, its x to the figure's right (the _R limbs are on +x). The pelvis's origin is the hips' centre, the head's the top of the
 * neck. A frame carries the figure's scale (Frame3.s), so a point given in
 * it is placed at the figure's size. _R follows its _L in each pair. */
typedef enum Props3Limb {
    PROPS3_LIMB_PELVIS, PROPS3_LIMB_WAIST, PROPS3_LIMB_CHEST,
    PROPS3_LIMB_NECK, PROPS3_LIMB_HEAD, PROPS3_LIMB_JAW,
    PROPS3_LIMB_UPPER_ARM_L, PROPS3_LIMB_UPPER_ARM_R, PROPS3_LIMB_FOREARM_L, PROPS3_LIMB_FOREARM_R,
    PROPS3_LIMB_HAND_L, PROPS3_LIMB_HAND_R,
    PROPS3_LIMB_THIGH_L, PROPS3_LIMB_THIGH_R, PROPS3_LIMB_SHIN_L, PROPS3_LIMB_SHIN_R,
    PROPS3_LIMB_FOOT_L, PROPS3_LIMB_FOOT_R,
    PROPS3_LIMBS
} Props3Limb;

/* Every part's frame of one posed humanoid, indexed by Props3Limb. A struct
 * round the array, as Props3Pose: a value the caller owns (about 900 bytes,
 * fine on the stack: sizeof(Frame3) is 13 floats). */
typedef struct Props3Limbs {
    Frame3 f[PROPS3_LIMBS];
} Props3Limbs;

/* props3_humanoid that also hands back where every part was put: each
 * frame of 'out' is written as the rig builds it, the same frames its boxes
 * were drawn in, so a thing placed in out->f[PROPS3_LIMB_HAND_R] moves with
 * the hand (a lamp, a weapon, a torn sleeve). 'd' may be NULL: then nothing
 * is drawn and only the frames are worked out (a hit test on the head, a
 * sound at a foot). 'out' may be NULL: then it is props3_humanoid. 'root',
 * 'h' and 'pose' are read only; 'out' is the caller's, written whole. */
void props3_humanoid_limbs(Depth3 *d, const Frame3 *root, const Props3Humanoid *h, const Props3Pose *pose,
                           Props3Limbs *out);

/* A four-legged creature: a body along its z, a neck and head, four legs and a tail.
 * Its POSE is its own small struct (not a Props3Pose): made by the makers
 * below (as the humanoid's are) or filled directly (zeroed: standing). */
typedef struct Props3QuadPose {
    float phase;             /* the gait's cycle, radians */
    float stride;            /* 0 standing .. 1 a full trot */
    float lunge;             /* 0..1: a bite, the head thrust forward and down */
    float fall;              /* 0 standing .. 1 lying on its side */
    float head_pitch;        /* radians, positive down */
} Props3QuadPose;

/* The quadruped's pose makers: pure, a pose returned by value, the same
 * moves the halls example's hound makes (its game/scene_draw.c). 'phase' is
 * the gait's cycle (radians), as in the pose. Trotting: 'stride' 0
 * standing .. 1 a full trot. */
Props3QuadPose props3_quad_pose_walk(float phase, float stride);
/* A bite, 't' 0..1 through it: the head thrust forward and down and back
 * (lunge = sin(pi t)), trotting on at 'stride' (halls' hound bites on the run). */
Props3QuadPose props3_quad_pose_attack(float phase, float stride, float t);
/* A flinch, 't' 0..1 through it: standing, the head thrown up and back. */
Props3QuadPose props3_quad_pose_hurt(float phase, float t);
/* Going down, 't' 0..1 (clamped): standing to lying on its side. */
Props3QuadPose props3_quad_pose_dead(float phase, float t);
/* 'a' to 'b' by 'k' (0: a, 1: b; not clamped), field by field (the phase
 * too). 'a' and 'b' are read only; the mix is returned. */
Props3QuadPose props3_quad_pose_mix(const Props3QuadPose *a, const Props3QuadPose *b, float k);

/* A QUADRUPED's look (props3_quadruped_default). */
typedef struct Props3Quadruped {
    float length;            /* the body, metres */
    float height;            /* to the top of the back */
    float glow, hurt;        /* a faint glow on every part; 0..1 a hit's flash */
    Paint body, belly, legs, eyes, teeth;   /* belly: the muzzle and jaw too */
} Props3Quadruped;

/* The engine's quadruped: a brown hound 1.1 m long, 0.75 m tall, amber eyes. */
Props3Quadruped props3_quadruped_default(void);
/* Draws the quadruped standing on 'root' (at its feet, facing its z) in
 * 'pose' into 'd' (a trot: diagonal legs together). 'root', 'q' and 'pose'
 * are read only. */
void props3_quadruped(Depth3 *d, const Frame3 *root, const Props3Quadruped *q, const Props3QuadPose *pose);

/* The quadruped's parts, as indices into a Props3QuadLimbs. The four legs
 * run left back, right back, left front, right front (LB, RB, LF, RF); a
 * LEG frame sits at the hip, its SHIN at the knee (the paw hangs at about
 * (0, -0.46 x the leg's length, 0) in it). The body's origin is its middle,
 * its z along the back to the head; the neck's at its foot on the chest,
 * the head's at the top of the neck, the jaw's at its hinge; TAIL_1 to
 * TAIL_3 run out from the rump. Axes as the humanoid's: y up the part. */
typedef enum Props3QuadLimb {
    PROPS3_QUAD_BODY, PROPS3_QUAD_NECK, PROPS3_QUAD_HEAD, PROPS3_QUAD_JAW,
    PROPS3_QUAD_LEG_LB, PROPS3_QUAD_LEG_RB, PROPS3_QUAD_LEG_LF, PROPS3_QUAD_LEG_RF,
    PROPS3_QUAD_SHIN_LB, PROPS3_QUAD_SHIN_RB, PROPS3_QUAD_SHIN_LF, PROPS3_QUAD_SHIN_RF,
    PROPS3_QUAD_TAIL_1, PROPS3_QUAD_TAIL_2, PROPS3_QUAD_TAIL_3,
    PROPS3_QUAD_LIMBS
} Props3QuadLimb;

/* Every part's frame of one posed quadruped, indexed by Props3QuadLimb (a value, as Props3Limbs). */
typedef struct Props3QuadLimbs {
    Frame3 f[PROPS3_QUAD_LIMBS];
} Props3QuadLimbs;

/* props3_quadruped that also hands back every part's frame, as
 * props3_humanoid_limbs: 'd' NULL draws nothing, 'out' NULL keeps nothing. */
void props3_quadruped_limbs(Depth3 *d, const Frame3 *root, const Props3Quadruped *q, const Props3QuadPose *pose,
                            Props3QuadLimbs *out);
