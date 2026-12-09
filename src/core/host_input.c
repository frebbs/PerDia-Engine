/* =============================================================================
 * core/host_input.c: a host's raw input and the loop's arithmetic (see host.h)
 *
 * The pure half of the host: no window, no GPU, no clock. Events go in
 * (host_input_event), a tick comes out (host_input_tick), and the fixed
 * step's count of ticks is plain arithmetic (host_ticks_due), so the tests
 * drive all three with made-up events and times. The recorder's arithmetic
 * (the fixed clock, which frames are saved and their names) is here too:
 * also pure.
 *
 * THE BITSETS. A key is one bit: scancode k is bit (k % 64) of word
 * (k / 64) of an array of Uint64. 512 scancodes fit in 8 words, 64 bytes,
 * and "every key that went down" is one OR a word.
 * ============================================================================= */

#include "core/host.h"

/* ---- Bits ---------------------------------------------------------------------------- */

static bool key_in_range(int key)
{
    return key > SDL_SCANCODE_UNKNOWN && key < SDL_SCANCODE_COUNT;
}

/* '1ull << n' is a 64-bit one moved left n places: the word with only bit n set. */
static void bit_set(Uint64 *words, int key, bool on)
{
    if (!key_in_range(key)) return;
    const Uint64 bit = 1ull << (key % 64);
    if (on) {
        words[key / 64] |= bit;
    } else {
        words[key / 64] &= ~bit;   /* '~' flips every bit: all ones but this one */
    }
}

static bool bit_get(const Uint64 *words, int key)
{
    return key_in_range(key) && (words[key / 64] & (1ull << (key % 64))) != 0;
}

/* SDL_BUTTON_MASK(b) is the bit of mouse button b (1 = left). */
static Uint32 button_bit(int button)
{
    return (button >= 1 && button <= 32) ? SDL_BUTTON_MASK(button) : 0u;
}

/* ---- Events -------------------------------------------------------------------------- */

void host_input_event(HostInput *in, const SDL_Event *e)
{
    switch (e->type) {
    case SDL_EVENT_KEY_DOWN:
        /* Every key down, auto-repeats too, in order: what a text field types. */
        if (in->typed_now_count < HOST_TYPED_MAX && key_in_range((int)e->key.scancode)) {
            in->typed_now[in->typed_now_count++] = (Uint16)((unsigned)e->key.scancode | (e->key.repeat ? HOST_TYPED_REPEAT : 0u));
        }
        if (e->key.repeat) break;   /* auto-repeat while a key is held: not a new press */
        bit_set(in->down_now, (int)e->key.scancode, true);
        bit_set(in->latched, (int)e->key.scancode, true);   /* seen by the next tick even if released first */
        break;
    case SDL_EVENT_KEY_UP:
        bit_set(in->down_now, (int)e->key.scancode, false);
        break;
    case SDL_EVENT_MOUSE_BUTTON_DOWN:
        in->buttons_now |= button_bit(e->button.button);
        in->buttons_latched |= button_bit(e->button.button);
        break;
    case SDL_EVENT_MOUSE_BUTTON_UP:
        in->buttons_now &= ~button_bit(e->button.button);
        break;
    case SDL_EVENT_MOUSE_MOTION:
        in->window_x = e->motion.x;
        in->window_y = e->motion.y;
        in->pending_dx += e->motion.xrel;
        in->pending_dy += e->motion.yrel;
        break;
    case SDL_EVENT_MOUSE_WHEEL: {
        /* "Flipped" (natural scrolling) reports the other way round: undone,
         * so > 0 always means away from the user. */
        const float notches = e->wheel.direction == SDL_MOUSEWHEEL_FLIPPED ? -e->wheel.y : e->wheel.y;
        in->pending_wheel += notches;
        break;
    }
    case SDL_EVENT_WINDOW_FOCUS_LOST:
        /* The key-ups now go to another window: let everything go, or a key
         * held while the focus left would stay held for ever. */
        SDL_memset(in->down_now, 0, sizeof in->down_now);
        in->buttons_now = 0;
        break;
    default:
        break;
    }
}

void host_input_tick(HostInput *in)
{
    for (int w = 0; w < HOST_KEY_WORDS; w++) {
        const Uint64 was = in->held[w];
        in->held[w] = in->down_now[w] | in->latched[w];
        /* Pressed: latched (a tap between two ticks counts, even when let go
         * already, and a key released and pressed again too), or held now and
         * not last tick. */
        in->pressed[w] = in->latched[w] | (in->held[w] & ~was);
        in->latched[w] = 0;
    }
    const Uint32 was = in->buttons_held;
    in->buttons_held = in->buttons_now | in->buttons_latched;
    in->buttons_pressed = in->buttons_latched | (in->buttons_held & ~was);
    in->buttons_latched = 0;
    in->mouse_x = in->window_x;
    in->mouse_y = in->window_y;
    in->mouse_dx = in->pending_dx;
    in->mouse_dy = in->pending_dy;
    in->wheel = in->pending_wheel;
    in->pending_dx = in->pending_dy = in->pending_wheel = 0.0f;
    SDL_memcpy(in->typed, in->typed_now, sizeof in->typed);
    in->typed_count = in->typed_now_count;
    in->typed_now_count = 0;
}

bool host_key(const HostInput *in, SDL_Scancode key)
{
    return bit_get(in->held, (int)key);
}

bool host_pressed(const HostInput *in, SDL_Scancode key)
{
    return bit_get(in->pressed, (int)key);
}

bool host_button(const HostInput *in, int button)
{
    return (in->buttons_held & button_bit(button)) != 0;
}

bool host_button_pressed(const HostInput *in, int button)
{
    return (in->buttons_pressed & button_bit(button)) != 0;
}

/* ---- The fixed step -------------------------------------------------------------------- */

int host_ticks_due(double *accumulator, double frame_seconds, double tick_seconds)
{
    if (tick_seconds <= 0.0) return 0;
    if (frame_seconds > HOST_FRAME_MAX_SECONDS) frame_seconds = HOST_FRAME_MAX_SECONDS;
    if (frame_seconds < 0.0) frame_seconds = 0.0;
    *accumulator += frame_seconds;
    int ticks = 0;
    while (*accumulator >= tick_seconds) {   /* one at a time, as the App's loop: the same remainder */
        *accumulator -= tick_seconds;
        ticks++;
    }
    return ticks;
}

/* ---- The recorder's arithmetic ----------------------------------------------------------- */

/* In whole numbers: frame * tick_rate / fps with no fraction ever stored,
 * so frame 9000 is exactly where 9000 frames of a double's 1/30 might not
 * be. Uint64 holds a frame count times a tick rate for ever (2^64 / 1000
 * ticks a second is 584 million years of frames). */
Uint64 host_fixed_ticks_before(Uint64 frame, int tick_rate, int fps)
{
    if (tick_rate <= 0 || fps <= 0) return 0;
    return frame * (Uint64)tick_rate / (Uint64)fps;
}

float host_fixed_alpha(Uint64 frame, int tick_rate, int fps)
{
    if (tick_rate <= 0 || fps <= 0) return 0.0f;
    /* What the division above threw away, as a share of one tick: the
     * remainder is in 1/fps of a tick. */
    return (float)(frame * (Uint64)tick_rate % (Uint64)fps) / (float)fps;
}

bool host_rec_number(const HostDesc *d, Uint64 frame, int *number)
{
    if (d->rec_path == NULL || d->rec_start_frame < 0 || frame < (Uint64)d->rec_start_frame) return false;
    const Uint64 n = frame - (Uint64)d->rec_start_frame;
    if (n >= (Uint64)SDL_max(d->rec_frames, 1)) return false;   /* (0 frames asked for: one) */
    *number = (int)n;
    return true;
}

bool host_rec_file(char *out, size_t size, const char *prefix, int number)
{
    /* SDL_snprintf returns the length the whole name needs (like C's
     * snprintf), so a result of 'size' or more means it was cut. */
    const int need = SDL_snprintf(out, size, "%s_%05d.bmp", prefix, number);
    return need >= 0 && (size_t)need < size;
}
