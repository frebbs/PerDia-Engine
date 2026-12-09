/* =============================================================================
 * core/tuning_engine_list.h: the NAME, RANGE and MEANING of the ENGINE's numbers
 *
 * The numbers the engine's own code reads: where its menus, screens and HUD
 * helpers put things, the difficulty levels, the screen shake. Their values
 * are in core/tuning_engine.cfg: the engine's DEFAULTS, the same for every
 * game. A game changes one by writing "name = value" for it in its own
 * data/tuning.cfg, and never has to list the ones it leaves alone: so when
 * the engine gains a number, no game has to add a line.
 *
 * A game's OWN numbers are in its game/tuning_list.h, in the same form (see
 * the top of that file for what TF, TI, TFA and TIA mean). Both lists
 * become fields of the one Tuning struct (core/tuning.h): the code reads
 * tune.name for either.
 *
 * Adding a number the engine reads: a line here AND its default in
 * core/tuning_engine.cfg (the build tells you if one is missing). A name here
 * must not also be in a game's list.
 *
 * Like every X-macro list, this file has no #pragma once on purpose: it is
 * #included several times with the macros defined differently. TF and TI
 * must be defined by the includer; TSECTION, TFA and TIA default to nothing
 * when not defined (the guards below), so a use that wants only the single
 * numbers may leave them out.
 *
 * Example (from core/tuning.h: each line becomes a field of Tuning; the
 * code then reads tune.player_shots, tune.difficulty_lives[DIFFICULTY_HARD]):
 *     typedef struct Tuning {
 *     #define TF(name, lo, hi, doc) float name;
 *     #define TI(name, lo, hi, doc) int name;
 *     #define TFA(name, count, lo, hi, doc, cols) float name[count];
 *     #define TIA(name, count, lo, hi, doc, cols) int name[count];
 *     #include "core/tuning_engine_list.h"
 *     #include "game/tuning_list.h"
 *     #undef TF
 *     ...
 *     } Tuning;
 * ============================================================================= */

#ifndef TSECTION
#define TSECTION(title)
#endif
#ifndef TFA
#define TFA(name, count, lo, hi, doc, cols)
#endif
#ifndef TIA
#define TIA(name, count, lo, hi, doc, cols)
#endif

/* The list itself: TSECTION(title) starts a heading, then one TF / TI / TFA
 * / TIA line per number: TF(name, min, max, "meaning"). */
TSECTION("Game flow and scoring")
TF(game_over_score_delay, 0.0f, 4.0f,
   "seconds into game over that the top-10 tables are checked (keep below game_over_input_delay)")

TSECTION("The player and its shots")
TI(player_shots, 1, 8,
   "shots that may be in flight at once (each one back sooner = a close hit fires faster)")

TSECTION("Difficulty levels")
TIA(difficulty_lives, 4, 0, 20,
    "lives at the start of a game", "easy normal hard insane")
TFA(difficulty_respawn_invuln, 4, 0.0f, 10.0f,
    "seconds of invulnerability after respawning", "easy normal hard insane")
TFA(difficulty_score_multiplier, 4, 0.0f, 8.0f,
    "harder levels score more (applied to all points)", "easy normal hard insane")
TIA(difficulty_pressure_head_start, 4, 0, 16,
    "harder levels start this many waves further along the wave curve", "easy normal hard insane")
TFA(difficulty_pressure_scale, 4, 0.0f, 4.0f,
    "x the wave curve (Easy climbs less high)", "easy normal hard insane")

TSECTION("Feel: screen shake and music")
TF(music_intensity_rise, 0.0f, 6.0f,
   "how fast the music intensity rises, per second")
TF(music_intensity_fall, 0.0f, 16.0f,
   "how fast the music intensity falls, per second")
TF(audio_pan_width, 0.0f, 1.0f,
   "how far sounds pan towards one ear, 0 = centre .. 1 = fully one side")
TFA(music_gain, 16, 0.0f, 4.0f,
    "x each music track's loudness, so they all sound as loud: one column per track (the menu's, then the game's in its list's order; spare columns are ignored)", "menu then the game's tracks")

TSECTION("HUD layout")
TF(hud_text_y, 0.0f, 200.0f,
   "top of the HUD text, units")
TF(hud_text_size, 4.0f, 100.0f,
   "HUD text size, units")
TF(hud_margin, 0.0f, 400.0f,
   "HUD text distance from the screen edges, units")
TF(hud_hint_size, 4.0f, 100.0f,
   "size of the controls hint under wave 1's GET READY, units")

TSECTION("Menus layout")
TF(title_row_height, 40.0f, 120.0f,
   "row height of the title menu, px")
TF(title_glow_in_time, 0.1f, 5.0f,
   "seconds the logo takes to glow up at start-up")
TF(title_pulse_speed, 0.1f, 10.0f,
   "speed of the logo glow pulse, radians per second")
TF(title_logo_y, 0.0f, 1080.0f,
   "top of the logo text, px")
TF(title_logo_size, 20.0f, 300.0f,
   "text size of the logo, px")
TF(title_logo_margin, 0.0f, 600.0f,
   "space kept clear either side of the logo, px: a name too long for the screen at title_logo_size is drawn smaller to fit")
TF(title_logo_line_y, 0.0f, 1080.0f,
   "y of the line under the logo, px")
TF(title_logo_line_width, 0.5f, 20.0f,
   "thickness of the line under the logo, px")
TF(title_sweep_period, 1.0f, 60.0f,
   "seconds between light sweeps across the logo")
TF(title_sweep_y, 0.0f, 1080.0f,
   "y of the light sweep across the logo, px")
TF(title_sweep_width, 10.0f, 600.0f,
   "width of the light sweep sprite, px")
TF(title_sweep_height, 10.0f, 1000.0f,
   "height of the light sweep sprite, px")
TF(title_sweep_angle, -1.5f, 1.5f,
   "tilt of the light sweep, radians")
TF(title_subtitle_y, 0.0f, 1080.0f,
   "y of the HOLD THE LINE subtitle, px")
TF(title_menu_y, 0.0f, 1080.0f,
   "top of the title menu, px")
TF(title_menu_width, 100.0f, 1900.0f,
   "width of the title menu, px")
TF(title_hiscore_y, 0.0f, 1080.0f,
   "y of the hi score line on the title, px")
TF(title_hint_y, 0.0f, 1080.0f,
   "y of the key hint line on the title, px")
TF(title_hint_size, 8.0f, 80.0f,
   "text size of the key hint line on the title, px")
TF(launch_row_height, 40.0f, 150.0f,
   "row height of the launch menu, px")
TF(launch_heading_y, 0.0f, 1080.0f,
   "y of the LAUNCH heading, px")
TF(launch_heading_size, 20.0f, 200.0f,
   "text size of the LAUNCH heading, px")
TF(launch_heading_line_y, 0.0f, 1080.0f,
   "y of the line under the LAUNCH heading, px")
TF(launch_menu_y, 0.0f, 1080.0f,
   "top of the launch menu, px")
TF(launch_menu_width, 100.0f, 1900.0f,
   "width of the launch menu, px")
TF(launch_hiscore_y, 0.0f, 1080.0f,
   "y of the hi score line on the launch screen, px")
TF(launch_hiscore_size, 8.0f, 120.0f,
   "text size of the hi score line on the launch screen, px")
TF(launch_mode_about_y, 0.0f, 1080.0f,
   "y of the line describing the chosen mode, px")
TF(launch_hint_y, 0.0f, 1080.0f,
   "y of the key hint line on the launch screen, px")
TF(settings_row_height, 30.0f, 120.0f,
   "row height of the settings menu, px")
TF(settings_heading_y, 0.0f, 1080.0f,
   "y of the SETTINGS heading, px")
TF(settings_heading_size, 20.0f, 200.0f,
   "text size of the SETTINGS heading, px")
TF(settings_menu_y, 0.0f, 1080.0f,
   "top of the settings menu, px")
TF(settings_menu_width, 100.0f, 1900.0f,
   "width of the settings menu, px")
TF(settings_hint_y, 0.0f, 1080.0f,
   "y of the key hint line on the settings screen, px")
TF(settings_hint_size, 8.0f, 80.0f,
   "text size of the key hint line on the settings screen, px")
TF(access_heading_y, 0.0f, 1080.0f,
   "y of the ACCESSIBILITY heading, px")
TF(access_heading_size, 20.0f, 200.0f,
   "text size of the ACCESSIBILITY heading, px")
TF(access_menu_y, 0.0f, 1080.0f,
   "top of the accessibility menu, px")
TF(access_menu_width, 100.0f, 1900.0f,
   "width of the accessibility menu, px")
TF(access_info_y, 0.0f, 1080.0f,
   "y of the line explaining the chosen option, px")
TF(access_info_size, 8.0f, 80.0f,
   "text size of the line explaining the chosen option, px")
TF(access_hint_y, 0.0f, 1080.0f,
   "y of the key hint line on the accessibility screen, px")
TF(access_hint_size, 8.0f, 80.0f,
   "text size of the key hint line on the accessibility screen, px")
TF(controls_heading_y, 0.0f, 1080.0f,
   "y of the CONTROLS heading, px")
TF(controls_heading_size, 20.0f, 200.0f,
   "text size of the CONTROLS heading, px")
TF(controls_menu_y, 0.0f, 1080.0f,
   "top of the controls menu, px")
TF(controls_menu_width, 100.0f, 1900.0f,
   "width of the controls menu, px")
TF(controls_hint_y, 0.0f, 1080.0f,
   "y of the key hint line on the controls screen, px")
TF(controls_hint_size, 8.0f, 80.0f,
   "text size of the key hint line on the controls screen, px")
TF(controls_note_y, 0.0f, 1080.0f,
   "y of the always-working menu keys note, px")
TF(controls_note_size, 8.0f, 80.0f,
   "text size of the always-working menu keys note, px")
TF(achievements_heading_y, 0.0f, 1080.0f,
   "y of the STATS and ACHIEVEMENTS headings, px")
TF(achievements_sub_y, 0.0f, 1080.0f,
   "y of the line under the STATS and ACHIEVEMENTS headings, px")
TF(achievements_stats_left_x, 0.0f, 1920.0f,
   "x of the left stats column, px")
TF(achievements_stats_right_x, 0.0f, 1920.0f,
   "x of the right stats column, px")
TF(achievements_stats_col_width, 100.0f, 1900.0f,
   "width of a stats column, px")
TF(achievements_stats_top, 0.0f, 1080.0f,
   "y of the first stats row, px")
TF(achievements_stats_step, 10.0f, 200.0f,
   "distance between stats rows, px")
TF(achievements_stats_size, 8.0f, 80.0f,
   "text size of the stats rows, px")
TF(achievements_arrow_width, 0.5f, 10.0f,
   "line thickness of the scroll arrows, px")
TF(achievements_select_pad, 0.0f, 200.0f,
   "how far the selection box reaches past a row on each side, px")
TF(achievements_select_pulse_speed, 0.1f, 30.0f,
   "speed of the selection box pulse, radians per second")
TF(achievements_icon_dx, 0.0f, 300.0f,
   "distance from the row text left back to the icon centre, px")
TF(achievements_name_size, 8.0f, 100.0f,
   "text size of an achievement name, px")
TF(achievements_desc_dy, 0.0f, 150.0f,
   "distance from a row top down to the description, px")
TF(achievements_desc_size, 8.0f, 80.0f,
   "text size of an achievement description, px")
TF(achievements_bar_dy, 0.0f, 150.0f,
   "distance from a row top down to the progress bar, px")
TF(achievements_bar_height, 2.0f, 60.0f,
   "height of the progress bar, px")
TF(achievements_empty_y, 0.0f, 1080.0f,
   "y of the no achievements loaded message, px")
TF(achievements_arrow_up_gap, 0.0f, 200.0f,
   "distance from the list top up to the more-above arrow, px")
TF(achievements_arrow_down_gap, 0.0f, 200.0f,
   "distance from the list bottom down to the more-below arrow, px")
TF(hiscores_heading_y, 0.0f, 1080.0f,
   "y of the HIGH SCORES heading, px")
TF(hiscores_heading_size, 20.0f, 200.0f,
   "text size of the HIGH SCORES heading, px")
TF(hiscores_heading_line_y, 0.0f, 1080.0f,
   "y of the line under the HIGH SCORES heading, px")
TF(hiscores_table_name_y, 0.0f, 1080.0f,
   "y of the mode and difficulty line, px")
TF(hiscores_table_name_size, 8.0f, 120.0f,
   "text size of the mode and difficulty line, px")
TF(hiscores_date_y, 0.0f, 1080.0f,
   "y of the daily date line, px")
TF(hiscores_rank_x, 0.0f, 1920.0f,
   "x of the rank column (right edge), px")
TF(hiscores_name_x, 0.0f, 1920.0f,
   "x of the name column, px")
TF(hiscores_score_x, 0.0f, 1920.0f,
   "x of the score column (right edge), px")
TF(hiscores_wave_x, 0.0f, 1920.0f,
   "x of the wave column (right edge), px")
TF(hiscores_head_y, 0.0f, 1080.0f,
   "y of the column headings, px")
TF(hiscores_row_y, 0.0f, 1080.0f,
   "y of the first score row, px")
TF(hiscores_row_step, 10.0f, 200.0f,
   "distance between score rows, px")
TF(hiscores_row_size, 8.0f, 100.0f,
   "text size of the score rows, px")
TF(hiscores_highlight_pulse_speed, 0.1f, 30.0f,
   "speed of the new entry band pulse, radians per second")
TF(hiscores_highlight_x, 0.0f, 1920.0f,
   "x of the centre of the new entry band, px")
TF(hiscores_highlight_width, 100.0f, 1920.0f,
   "width of the new entry band, px")
TF(hiscores_highlight_gap, 0.0f, 50.0f,
   "how much shorter the new entry band is than a row, px")
TF(hiscores_hint_y, 0.0f, 1080.0f,
   "y of the key hint line on the high scores screen, px")
TF(name_entry_pulse_speed, 0.1f, 30.0f,
   "speed of the glow pulse on the name entry screen, radians per second")
TF(name_entry_heading_y, 0.0f, 1080.0f,
   "y of the NEW HIGH SCORE heading, px")
TF(name_entry_heading_size, 20.0f, 200.0f,
   "text size of the NEW HIGH SCORE heading, px")
TF(name_entry_rank_y, 0.0f, 1080.0f,
   "y of the rank line, px")
TF(name_entry_rank_size, 8.0f, 100.0f,
   "text size of the rank line, px")
TF(name_entry_score_y, 0.0f, 1080.0f,
   "y of the score and wave line, px")
TF(name_entry_score_size, 8.0f, 120.0f,
   "text size of the score and wave line, px")
TF(name_entry_prompt_y, 0.0f, 1080.0f,
   "y of the ENTER YOUR INITIALS line, px")
TF(name_entry_prompt_size, 8.0f, 80.0f,
   "text size of the ENTER YOUR INITIALS line, px")
TF(name_entry_letter_size, 20.0f, 300.0f,
   "text size of the initials, px")
TF(name_entry_letter_gap, 20.0f, 400.0f,
   "distance between initials, px")
TF(name_entry_letters_y, 0.0f, 1080.0f,
   "top of the initials, px")
TF(name_entry_underline_gap, 0.0f, 100.0f,
   "gap from the initials down to their underline, px")
TF(name_entry_letters_shift, -400.0f, 400.0f,
   "how far the initials row sits left of centre to make room for OK, px")
TF(name_entry_underline_half, 5.0f, 200.0f,
   "half the width of a letter underline, px")
TF(name_entry_ok_shift, -400.0f, 400.0f,
   "how far OK sits left of its letter slot, px")
TF(name_entry_ok_size, 8.0f, 200.0f,
   "text size of OK, px")
TF(name_entry_ok_underline_half, 5.0f, 200.0f,
   "half the width of the underline under OK, px")
TF(name_entry_hint_y, 0.0f, 1080.0f,
   "y of the key hint line on the name entry screen, px")
TF(name_entry_hint_size, 8.0f, 80.0f,
   "text size of the key hint line on the name entry screen, px")
TF(pause_panel_top, 0.0f, 1080.0f,
   "top of the pause panel, px")
TF(pause_panel_bottom, 0.0f, 1080.0f,
   "bottom of the pause panel, px")
TF(pause_panel_half_width, 50.0f, 960.0f,
   "half the width of the pause panel, px")
TF(pause_heading_y, 0.0f, 1080.0f,
   "y of the PAUSED heading, px")
TF(pause_heading_size, 20.0f, 200.0f,
   "text size of the PAUSED heading, px")
TF(pause_menu_y, 0.0f, 1080.0f,
   "top of the pause menu, px")
TF(menu_bar_block, 0.0f, 66.0f,
   "menu volume bar: block width (units)")
TF(menu_bar_gap, 0.0f, 24.0f,
   "menu volume bar: gap between blocks (units)")
TF(menu_chevron_pulse_base, 0.0f, 30.0f,
   "menu chevrons: base distance added beyond the gap (units)")
TF(menu_chevron_pulse_amp, 0.0f, 18.0f,
   "menu chevrons: how far they pulse in and out (units)")
TF(menu_chevron_pulse_speed, 0.0f, 18.0f,
   "menu chevrons: pulse speed (radians per second)")
TF(menu_chevron_gap, 0.0f, 90.0f,
   "menu chevrons: gap from the item text (units)")
TF(toast_hidden_margin, 0.0f, 30.0f,
   "achievement toast: extra distance above the screen when hidden (units)")
TF(toast_flash_time, 0.0f, 1.8f,
   "achievement toast: seconds the arrival flash fades over")
TF(toast_pulse_speed, 0.0f, 15.0f,
   "achievement toast: frame pulse speed (radians per second)")
TF(toast_frame_width, 0.0f, 9.0f,
   "achievement toast: frame line width (units)")
TF(toast_header_y, 0.0f, 54.0f,
   "achievement toast: header top, below the panel top (units)")
TF(toast_header_size, 0.0f, 66.0f,
   "achievement toast: header text size (units)")
TF(toast_name_y, 0.0f, 168.0f,
   "achievement toast: name top, below the panel top (units)")
TF(toast_name_size, 0.0f, 138.0f,
   "achievement toast: name text size (units)")
TF(toast_slide_time, 0.0f, 1.4000000000000001f,
   "seconds the achievement popup slides in (and out)")
TF(toast_hold_time, 0.0f, 13.0f,
   "seconds the achievement popup stays fully visible")
TF(toast_width, 0.0f, 3100.0f,
   "achievement popup width")
TF(toast_height, 0.0f, 500.0f,
   "achievement popup height")
TF(toast_top, 0.0f, 72.0f,
   "achievement popup top edge when fully in")
TF(screen_fade_time, 0.0f, 1.4000000000000001f,
   "seconds a new screen takes to fade in from black")
TF(menu_repeat_delay, 0.0f, 1.4000000000000001f,
   "hold a direction this long before menus repeat")
TF(menu_repeat_interval, 0.0f, 1.09f,
   "then the menu moves this often, seconds")
TF(menu_stick_threshold, 0.0f, 2.0f,
   "how far a stick must be pushed to move in a menu (0..1)")
TF(menu_row_height, 0.0f, 300.0f,
   "default menu row height")
TF(menu_text_size, 0.0f, 140.0f,
   "menu item text size")
TF(input_stick_deadzone, 0.0f, 1.2f,
   "stick dead zone (0..1): smaller moves are ignored")
TF(achievements_list_top, 0.0f, 1000.0f,
   "achievements list: top of the list")
TF(achievements_row_height, 0.0f, 370.0f,
   "achievements list: row height")
TF(achievements_row_width, 0.0f, 5200.0f,
   "achievements list: row width")
TF(achievements_bar_width, 0.0f, 1100.0f,
   "achievements list: progress bar width")
TF(name_entry_repeat_delay, 0.0f, 1.4000000000000001f,
   "name entry: hold UP/DOWN this long before letters run")
TF(name_entry_repeat_step, 0.01f, 1.08f,
   "name entry: then one letter every this many seconds")
TF(menu_bar_on_brightness, 0.0f, 4.0f,
   "brightness of a lit block in a menu value bar (multiplier)")
TF(toast_flash_reduced, 0.0f, 1.0f,
   "arrival flash strength kept when reduce flashing is on (multiplier)")
TF(toast_pulse_base, 0.0f, 2.0f,
   "brightness the toast frame pulses around (multiplier)")
TF(toast_pulse_amp, 0.0f, 1.0f,
   "how far the toast frame pulses up and down (multiplier)")
TF(toast_flash_strength, 0.0f, 3.0f,
   "extra toast frame brightness at the arrival flash peak (multiplier)")
TF(title_pulse_base, 0.0f, 3.0f,
   "brightness the title logo pulses around (multiplier)")
TF(title_pulse_amp, 0.0f, 1.0f,
   "how far the title logo pulses up and down (multiplier)")
TF(title_logo_line_dim, 0.1f, 5.0f,
   "the line under the logo is this many times dimmer than the logo (divisor)")
TF(title_subtitle_size, 0.0f, 84.0f,
   "text size of the HOLD THE LINE subtitle (units)")
TF(title_hiscore_size, 0.0f, 84.0f,
   "text size of the best score line on the title (units)")
TF(launch_heading_brightness, 0.0f, 4.0f,
   "brightness of the LAUNCH heading (multiplier)")
TF(launch_heading_line_width, 0.0f, 9.0f,
   "line width of the line under the LAUNCH heading (units)")
TF(launch_mode_about_size, 0.0f, 66.0f,
   "text size of the game mode description (units)")
TF(launch_hint_size, 0.0f, 66.0f,
   "text size of the key hint line on the launch screen (units)")
TF(achievements_heading_size, 0.0f, 210.0f,
   "text size of the ACHIEVEMENTS and STATS headings (units)")
TF(achievements_sub_size, 0.0f, 84.0f,
   "text size of the line under the achievements and stats headings (units)")
TF(achievements_hint_y, 0.0f, 1080.0f,
   "y of the key hint line on the achievements and stats pages (units)")
TF(achievements_arrow_half_width, 0.0f, 54.0f,
   "half width of the more rows scroll arrow (units)")
TF(achievements_arrow_height, 0.0f, 48.0f,
   "height of the more rows scroll arrow (units)")
TF(achievements_select_inset, 0.0f, 12.0f,
   "how much shorter than half a row the selection box half height is (units)")
TF(achievements_select_pulse_base, 0.0f, 2.0f,
   "brightness the selection box pulses around (multiplier)")
TF(achievements_select_pulse_amp, 0.0f, 1.0f,
   "how far the selection box pulses up and down (multiplier)")
TF(achievements_select_dy, 0.0f, 18.0f,
   "how far the selection box sits above the row middle (units)")
TF(achievements_select_width, 0.0f, 6.0f,
   "line width of the selection box (units)")
TF(achievements_icon_bright_on, 0.0f, 4.0f,
   "brightness of an unlocked achievement icon (multiplier)")
TF(achievements_icon_bright_off, 0.0f, 1.0f,
   "brightness of a locked achievement icon (multiplier)")
TF(achievements_icon_dy, 0.0f, 24.0f,
   "how far the achievement icon sits above the row middle (units)")
TF(achievements_icon_size, 0.0f, 192.0f,
   "width and height of an achievement icon (units)")
TF(achievements_name_dy, 0.0f, 12.0f,
   "y of the achievement name below the row top (units)")
TF(achievements_progress_dy, 0.0f, 12.0f,
   "y of the progress count text below the row top (units)")
TF(achievements_progress_size, 0.0f, 66.0f,
   "text size of the progress count text (units)")
TF(achievements_status_dy, 0.0f, 60.0f,
   "y of the UNLOCKED or LOCKED text below the row top (units)")
TF(achievements_status_size, 0.0f, 84.0f,
   "text size of the UNLOCKED or LOCKED text (units)")
TF(achievements_bar_brightness, 0.0f, 4.0f,
   "brightness of the filled part of a progress bar (multiplier)")
TF(achievements_empty_size, 0.0f, 102.0f,
   "text size of the no achievements loaded line (units)")
TF(hiscores_heading_brightness, 0.0f, 4.0f,
   "brightness of the HIGH SCORES heading (multiplier)")
TF(hiscores_heading_line_width, 0.0f, 9.0f,
   "line width of the line under the HIGH SCORES heading (units)")
TF(hiscores_date_size, 0.0f, 72.0f,
   "text size of the TODAY date line (units)")
TF(hiscores_head_size, 0.0f, 66.0f,
   "text size of the column heads (units)")
TF(hiscores_highlight_bright_base, 0.0f, 4.0f,
   "brightness the new score row text pulses around (multiplier)")
TF(hiscores_highlight_bright_amp, 0.0f, 2.0f,
   "how far the new score row text brightness pulses (multiplier)")
TF(hiscores_hint_size, 0.0f, 66.0f,
   "text size of the key hint line on the high scores screen (units)")
TF(name_entry_pulse_base, 0.0f, 3.0f,
   "brightness the name entry highlights pulse around (multiplier)")
TF(name_entry_pulse_amp, 0.0f, 1.0f,
   "how far the name entry highlights pulse up and down (multiplier)")
TF(name_entry_heading_brightness, 0.0f, 4.0f,
   "brightness of the NEW HIGH SCORE heading (multiplier)")
TF(name_entry_letter_brightness, 0.0f, 4.0f,
   "brightness of the letter under the cursor (multiplier)")
TF(name_entry_letter_dim_alpha, 0.0f, 1.0f,
   "alpha of the letters not under the cursor (0..1)")
TF(name_entry_underline_width_sel, 0.0f, 12.0f,
   "line width of the underline under the cursor letter (units)")
TF(name_entry_underline_width, 0.0f, 6.0f,
   "line width of the underline under the other letters (units)")
TF(name_entry_arrow_alpha, 0.0f, 1.0f,
   "alpha of the up and down arrows around the cursor letter (0..1)")
TF(name_entry_ok_brightness, 0.0f, 4.0f,
   "brightness of OK when the cursor is on it (multiplier)")
TF(name_entry_ok_dim_alpha, 0.0f, 1.0f,
   "alpha of OK when the cursor is not on it (0..1)")
TF(name_entry_ok_underline_width, 0.0f, 12.0f,
   "line width of the underline under OK (units)")
TF(pause_panel_fill_alpha, 0.0f, 1.0f,
   "alpha of the pause panel fill (0..1)")
TF(menu_chevron_size, 0.0f, 64.0f,
   "size of the chevrons beside the selected menu row")
TF(menu_chevron_width, 0.0f, 12.0f,
   "line width of the menu chevrons")
TF(name_entry_arrow_half, 0.0f, 88.0f,
   "name entry: half width of the up/down arrows")
TF(name_entry_arrow_gap, 0.0f, 72.0f,
   "name entry: gap between a letter and its arrows")
TF(name_entry_arrow_tip, 0.0f, 152.0f,
   "name entry: distance from a letter to its arrow tips")
TF(name_entry_arrow_width, 0.0f, 12.0f,
   "name entry: arrow line width")
TF(title_sweep_margin, 0.0f, 400.0f,
   "title: the logo light sweep starts and ends this far outside the logo")
TF(achievements_hint_size, 0.0f, 88.0f,
   "achievements screen: hint text size")
TF(demo_label_y, 0.0f, 1080.0f,
   "the middle of the DEMO line, units from the top (the empty row between the HUD and the enemies' entry row)")
TF(demo_gap, 0.0f, 300.0f,
   "gap between DEMO and PRESS ANY KEY, units")
TF(demo_hint_size, 8.0f, 80.0f,
   "text size of the PRESS ANY KEY hint, units")
TF(demo_label_size, 8.0f, 100.0f,
   "text size of the DEMO label, units")
TF(demo_game_over, 0.0f, 12.0f,
   "seconds of GAME OVER shown before the demo leaves")
TF(demo_seconds, 0.0f, 3600.0f,
   "longest a demo runs before going back to the title")
TF(title_idle_seconds, 0.0f, 600.0f,
   "seconds idle on the title before the demo starts")
TF(controls_row_height, 30.0f, 120.0f, "row height of the controls menu, px")
TF(launch_ship_x, 0.0f, 1920.0f, "x of the craft preview on the launch screen, px")
TF(launch_ship_y, 0.0f, 1080.0f, "y of the craft preview on the launch screen, px")
TF(launch_ship_size, 10.0f, 600.0f, "height of the craft in the launch screen's preview, px")
TF(launch_ship_text_size, 8.0f, 80.0f, "text size of the lines under the craft preview, px")
TF(launch_locked_alpha, 0.0f, 1.0f, "how bright a locked craft is drawn in the preview")
TF(hiscores_ship_x, 0.0f, 1920.0f, "high-score table: left edge of the last column, the one chosen to play as (units)")
TF(howto_heading_y, 0.0f, 1080.0f, "HOW TO PLAY: y of the heading")
TF(howto_heading_size, 8.0f, 200.0f, "HOW TO PLAY: heading size")
TF(howto_title_size, 8.0f, 120.0f, "HOW TO PLAY: the page title line's size")
TF(howto_left, 0.0f, 1920.0f, "HOW TO PLAY: left edge of the text")
TF(howto_top, 0.0f, 1080.0f, "HOW TO PLAY: y of the first line")
TF(howto_step, 10.0f, 200.0f, "HOW TO PLAY: distance between rows (the middle of one to the next)")
TF(howto_row_height, 10.0f, 200.0f, "HOW TO PLAY: height of a row's panel")
TF(howto_name_size, 8.0f, 100.0f, "HOW TO PLAY: size of a row's name")
TF(howto_icon_size, 10.0f, 200.0f, "HOW TO PLAY: size of a row's sprite")
TF(howto_size, 8.0f, 100.0f, "HOW TO PLAY: size of a row's line of text")
TF(howto_hint_y, 0.0f, 1080.0f, "HOW TO PLAY: y of the bottom hint")

TSECTION("Frame pacing (core/pacing.h)")
TI(pace_unfocused_fps, 0, 240,
   "frames a second at most while another window has the focus (0 = the player's cap only)")
TI(pace_hidden_fps, 1, 60,
   "times a second the loop wakes while the window is minimised or covered (nothing is drawn)")

TSECTION("The holographic look (ui/theme.h; ui/menu.c, states/title.c)")
TF(holo_scan_seconds, 0.5f, 20.0f,
   "seconds the scan line takes to drift once down the selected menu row")
TF(holo_scan_alpha, 0.0f, 1.0f,
   "how bright the scan line is (0..1, times the theme's line colour)")
TF(holo_bar_alpha, 0.0f, 1.0f,
   "how bright the faint bar under the selected row is (0..1, times the theme's line colour)")
TF(holo_marker_size, 0.0f, 40.0f,
   "half height of the solid triangle before the selected row (units)")
TF(holo_indent, 0.0f, 120.0f,
   "room kept before a row's words for the triangle (units)")
TF(holo_frame_pad, 0.0f, 80.0f,
   "from the rows to the faceted frame round them (units)")
TF(holo_number_size, 0.0f, 60.0f,
   "size of the row numbers 01, 02 ... beside a menu's frame (units)")
TF(holo_number_gap, 0.0f, 80.0f,
   "from the frame to the row numbers (units)")
TF(holo_corner_size, 0.0f, 60.0f,
   "size of the title's corner label (units)")
TF(holo_corner_margin, 0.0f, 300.0f,
   "from the screen's top and right edges to the title's corner label (units)")
