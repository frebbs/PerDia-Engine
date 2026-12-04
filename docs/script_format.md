# The scene script format

How dialogue, choices and cut-scenes are written as data for `systems/script.h`. The reader is
`src/systems/script_parse.c`, the runner `src/systems/script.c`; the tests are `tests/test_script.c`; the SCRIPT lab
(`labs/game/lab_script.c`) plays a scene and shows its source beside it. The recipe for a game is in
[the rules, the lists and the numbers](guide/03-rules-and-lists.md) ("Dialogue, choices and cut-scenes as text").

The engine owns the **control flow** (lines, choices, waits, flags, branches, jumps, goals, checkpoints). Everything
else a scene asks of the game is a **verb of the game's own**, listed when the game parses the file (below): the
runner hands each use to the game as a command, and the game decides what it does.

## A file
One step per line. Words are cut at spaces; a text is in `"double quotes"` (inside them `\"` is a quote and `\\` a
backslash; nothing else follows a backslash). `#` starts a comment, to the end of the line (a `#` inside quotes is
text). Indentation means nothing to the reader: it is for the person reading (options under their `choose`, steps
under an `if`). A line is at most 511 bytes; a name at most 31, of letters, digits and `_ . -`.

A file holds any number of scenes. Each starts with `scene` and must finish with `end`:

```
scene 1.3 the_warning          # an id (how the game asks for it) and an optional title
checkpoint
say    mother  "What is this about the window?"
choose son
  opt  "It was the ball."           set honest
  opt  "It was like that when I came."
if honest
  say  mother  "Thank you for telling me."
else
  say  mother  "We will talk about it later."
endif
walk   son  his_room  wait         # a verb of the game's own
end
```

## The engine's steps
| Step | Form | What the runner does |
|---|---|---|
| `scene` | `scene <id> [title]` | Starts a scene. Ids are unique in a file; the game finds a scene by id or title. |
| `say` | `say [actor] "text"` | Shows the line and its speaker (none: narration); **waits** for advance. |
| `choose` | `choose [actor]` then 1 to 6 `opt` lines | Shows the options; **waits** for a choice, then goes straight on. The chosen line is not said again (decided 2026-12-01: it was repetition). |
| `opt` | `opt "text" [set <flag> [value]]` | One option. Chosen, it sets the flag (value 1 if not given). Only right after a `choose` or another `opt`. |
| `wait` | `wait <seconds>` | **Waits** that long (0 to 3600; decimals allowed). |
| `set` | `set <flag> [value]` | Sets a flag (value 1 if not given; a whole number). |
| `add` | `add <flag> [value]` | Adds to a flag (1 if not given): a counter. |
| `if` | `if <flag>` / `if not <flag>` / `if <flag> <cmp> <number>` | Runs the lines up to `else` or `endif` if true. `cmp` is one of `= == != < <= > >=`. `if flag` is "not 0"; `if not flag` is "0". |
| `else` | `else` | The other branch of the `if` above it (optional, once per `if`). |
| `endif` | `endif` | Closes the `if`. Ifs nest up to 8 deep; every `if` closes inside its scene. |
| `label` | `label <name>` | Names the step after it (makes no step). Labels belong to their scene, up to 32 in one. |
| `goto` | `goto <label>` | Goes on from the label, before or after it, in the same scene. |
| `goal` | `goal <verb> <arguments>` | **Waits** for the PLAYER to do something: one of the game's goal verbs (`goal talk_to mother`). The game decides when it is done. |
| `checkpoint` | `checkpoint` | Tells the game to keep a checkpoint here (a command with `verb` `SCRIPT_VERB_CHECKPOINT`). |
| `end` | `end` | The scene is over. The last step of every scene; it may also appear inside an `if` to end early. |
| (a verb) | `<verb> <arguments> [wait]` | One of the game's action verbs: a command for the game. Without `wait` the scene goes on at once; with it, it **waits** until the game says the action is done. |

Decided 2026-12-01: `label` and `goto` are in the format, so a scene can repeat (a lesson's rounds, a shop's "anything
else?") without the game starting it again. A loop with nothing in it that waits cannot hang a game: one update runs at
most `SCRIPT_RUN_BUDGET` (256) steps and goes on from there on the next.

## The game's verbs
A game lists its verbs in an array handed to `script_parse`, in the order of an enum of its own, each with the shape
of its arguments:

```c
enum { V_WALK, V_FACE, V_SOUND, V_BARK, V_OBJECTIVE, V_COMPLETE, V_TALK_TO, V_GO_TO, VERB_COUNT };
static const ScriptVerb VERBS[VERB_COUNT] = {
    [V_WALK]      = { "walk",      "actor mark",      false },   /* walk <actor> <mark> [wait] */
    [V_FACE]      = { "face",      "actor actor",     false },
    [V_SOUND]     = { "sound",     "event",           false },
    [V_BARK]      = { "bark",      "actor text",      false },   /* a line said in passing */
    [V_OBJECTIVE] = { "objective", "objective? text", false },   /* objective [id] "what to do" */
    [V_COMPLETE]  = { "complete",  "objective?",      false },
    [V_TALK_TO]   = { "talk_to",   "actor",           true  },   /* goal talk_to <actor> */
    [V_GO_TO]     = { "go_to",     "mark",            true  },   /* goal go_to <mark> */
};
```

A shape is one word per argument: `text` (a text in quotes), `number` (a whole number), or any other word, which is a
**name** interned into the table of that word (`actor` and `flag` are the engine's two; `mark`, `event`, `objective`
make tables of the game's; at most 8 tables in all). A `?` at a word's end makes the argument optional: it is filled
when the next word fits it (a quote for a text, a number for a number, any other word for a name) and left out
otherwise. A trailing `wait` is never an argument. At most 32 verbs, 4 arguments each.

`goal` true makes a verb a **goal** (only after `goal`; the scene always waits for the player); false an **action** (a
line of its own; it waits only when it ends in `wait`). A verb may not take an engine step's word. The parser checks
every use against its shape: a missing, extra or wrong argument is an error on its line.

## Names
A name's table comes from where it is used, so the same word may be an actor in one place and a mark in another. The
game looks a name up once with `script_table` and `script_find_name`. A flag's number is its place in THIS file's
flag table: a game with several files maps flag names to its own story state.

## How the game runs a scene
The game owns a `Script` (parsed once, kept static: about 150 KB) and, while a scene plays, a `ScriptRun` and an `int`
per flag (`SCRIPT_MAX_NAMES` of them is always enough). Each tick it calls `script_run_update` with dt and a
`ScriptInput`: `advance` (the confirm button), `choice` (an option, or -1) and `done` (the goal, or the action waited
on, is done). After the update, `run.state` says what to show or wait for: `SAYING` (`script_run_speaker`,
`script_run_text`), `CHOOSING` (`run.option_count`, `script_run_option`), `WAITING` (`run.wait_left`), `ACTION` and
`GOAL` (`run.waiting`: the command waited on), `FINISHED`. `run.cmds[]` lists this tick's commands in the file's order:
`cmd.verb` is the verb's place in the game's array, and `script_arg_name`, `script_arg_text`, `script_arg_value` and
`script_arg_given` read its arguments. `run.line` is the file's line of the step waited on. An input only answers what
was showing before the update, so one press never pages past a line just shown. A `ScriptRun` is plain data: copying
it copies the scene's progress (a checkpoint).

## Errors
The first mistake stops the reader: `ScriptError` holds its line (from 1) and the message, such as
`"line 2: 'opt' without a 'choose' before it"`. A problem found at the end of the file (an `if` never closed, a scene
without `end`) is reported on the last line; a `goto` with no label, on the goto's line. A mistake in the game's verb
list has line 0 and is found before the text is read. Nothing in the input can make the reader write past its fixed
arrays.

## Sizes
Fixed (`src/systems/script.h`), so a Script is one plain struct, no malloc: 1024 steps and 32 KB of text per file, 8
tables of 64 names, 64 scenes, 6 options per choice, 32 labels per scene, 16 commands per update.
