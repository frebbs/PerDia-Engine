/* =============================================================================
 * physics/blocks.h: solid boxes placed in the world
 *
 * The basic building block for THINGS in a world: a Block is a solid box at
 * a place, with a 'kind' that only the game gives a meaning to (a crate, a
 * floating platform, a wall, a door...). A few blocks side by side or
 * stacked make a bigger object. Bodies (physics/ground.h) stand on blocks,
 * bump their heads on them and are stopped by their sides; shots are
 * stopped by them (blocks_on_path).
 *
 * A game changes its world by adding and removing blocks: blocks_add puts
 * one in, blocks_remove takes one out (a crate shot to pieces, a door
 * opened). How a block LOOKS is the game's: it draws each active block by
 * its kind, from a vector shape (render/shape.h) or a sprite.
 *
 * Everything here is a pure function of its arguments. Memory: one fixed
 * array inside the struct; embed a Blocks in the game's World. It is a
 * fixed pool with 'active' flags: blocks_add takes the first free place.
 * No events go out: the caller sees what was hit from the returned index.
 *
 * Example (from arena/game/world_objects.c and world.c):
 *     blocks_clear(&w->objects);
 *     blocks_add(&w->objects, vec2(x, ground_y_at(g, x) - half), vec2(half, half), OBJECT_CRATE, chunk);
 *     // each tick, straight after ground_body_step:
 *     blocks_collide(&w->objects, &p->body, height * 0.18f, height * 0.5f, height * 0.5f);
 *     const int object = blocks_on_path(&w->objects, s->prev_pos, s->pos);
 *     if (object >= 0 && w->objects.items[object].kind == OBJECT_CRATE) blocks_remove(&w->objects, object);
 * ============================================================================= */
#pragma once

#include <stdbool.h>
#include "core/math.h"
#include "physics/ground.h"

/* How many blocks a Blocks holds at once. */
enum { BLOCK_MAX = 96 };

/* One solid, axis-aligned box. Read it (items[i]) to draw it; change it
 * through blocks_add and blocks_remove. */
typedef struct Block {
    Vec2 pos;      /* its middle */
    Vec2 half;     /* half its width and half its height */
    int  kind;     /* the game's own number for what it is */
    long tag;      /* the game's own note on it (which chunk of the world it came with, say); 0 if unused */
    bool active;   /* in use; a place with false is free for blocks_add */
} Block;

/* The pool: BLOCK_MAX places, all inside the struct (sizeof(Blocks) is
 * about 4 KB, nothing to free). A zeroed Blocks (blocks_clear) is empty. */
typedef struct Blocks {
    Block items[BLOCK_MAX];
} Blocks;

/* Takes every block out. */
void blocks_clear(Blocks *b);

/* Puts a block in the first free place: 'pos' its middle, 'half' half its
 * size. Returns its index (for blocks_remove and items[]), or -1 if all
 * BLOCK_MAX places are taken. An index is reused once its block is removed. */
int blocks_add(Blocks *b, Vec2 pos, Vec2 half, int kind, long tag);

/* Takes block 'index' out (nothing happens for an index that is not in use). */
void blocks_remove(Blocks *b, int index);

/* How many blocks are in. */
int blocks_count(const Blocks *b);

/* Call straight AFTER ground_body_step: keeps the body out of the blocks. Its box
 * reaches 'half_width' to each side of its middle, 'head' above it and
 * 'feet' below it. Coming down onto a block it lands on it (on_ground);
 * going up into one it bumps its head; walking into one it is stopped.
 * The side is judged from body->prev_pos; '*body' is changed in place. */
void blocks_collide(const Blocks *b, GroundBody *body, float half_width, float head, float feet);

/* The index of a block that the straight path from 'a' to 'c' crosses (the
 * one it reaches first), or -1. A shot's path of one tick, or a line of sight. */
int blocks_on_path(const Blocks *b, Vec2 a, Vec2 c);

/* The index of the block that point 'p' is inside, or -1. */
int blocks_at(const Blocks *b, Vec2 p);
