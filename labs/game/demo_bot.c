/* =============================================================================
 * game/demo_bot.c: the scripted player (see demo_bot.h)
 * ============================================================================= */

#include "game/demo_bot.h"

#include "core/tuning.h"

void demo_bot_input(const World *w, int player, Input *in, Uint64 tick)
{
    (void)player;   /* one player */
    /* The bot's Input is its own, with nothing bound: on its first tick it
     * is given the default bindings, so a lab's key prompts (ui/ui_keys.h)
     * name real keys in the demo too. (Only the tables of keys, buttons
     * and mouse buttons: no device is opened or read.) */
    if (tick <= 1) {
        input_reset_keys(in);
        input_reset_buttons(in);
    }
    lab_input_begin(in);   /* last tick's controls become "was down"; nothing is held */
    if (w->list_open) {
        in->down[ACTION_LAB_LIST] = !w->lab_pinned;   /* the bot shuts the list, unless PERDIA_LAB=list keeps it to be looked at */
    } else {
        lab_bot(w->lab, &w->lab_state, in, tick);
        /* The demo moves on (a press of NEXT LAB) when the lab has had its time. */
        if (w->demo && !w->lab_pinned && w->lab_time >= tune.demo_lab_seconds) in->down[ACTION_NEXT_LAB] = true;
    }
    lab_input_end(in);     /* new presses, and move_x / move_y from the MOVE axes */
}
