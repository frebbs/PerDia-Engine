# Migration: one engine into two

**Status: decided 2026-12-03, way B (freeze and fork). The cut is made; the removals on each side are not.**

## What was decided, and what is done
- The repository is forked at engine 0.62, the commit tagged `split-base`.
- The 2D and projected half is **PerDia Arcade Engine** (not "Neon Kit", as the plan below calls it: read that name
  as PerDia Arcade Engine). It is a clone with the full history, in its own repository
  ([PerDia Arcade Engine](https://github.com/frebbs/PerDia-Arcade-Engine)), left exactly
  as it was at `split-base`: nothing removed, nothing renamed, the documents still those of 0.62. Its step 1 below
  (the lit part taken out, the name, version 1.0) is done when work on it begins. Because the new name keeps the
  word PerDia, the `PERDIA_` and `perdia_` prefixes can stay: step 1's reverse rename shrinks to the project's name,
  the programs' names and the documents.
- The old **Neon Kit** repository and the Neon games built on it (Neon Bulwark, Neon Thicket, Neon Skimmer, Neon FPV)
  are archived on GitHub, read-only ([Neon Kit](https://github.com/frebbs/Neon-Kit)). The first game built on PerDia
  Engine is in its own repository and is not public.
- This repository goes on as **PerDia Engine**, and its aim is narrowed: the quality and the speed of lit 3D worlds.
  The core may now be reshaped for them without asking what that does to an arcade game. Step 2 below is half done (2026-12-04): the 2D and projected examples (`sample`, `arena`, `rooms`, `orbit`), their labs, their guide pages and the 2D starter are removed and the starter is a lit template; the 2D part's and the projected part's code in `src/`, with its unit tests, is still in the tree.
- Not done before the cut, against step 0: the release gate (`tools/check_games.sh`) was not run on `split-base`
  (the short check passed at 0.62), and the projected part's 31 headers are not yet divided. Both belong to the
  first work on either side: the gate is run in PerDia Arcade Engine before anything is removed there, and the
  headers are divided in this repository before the projected part is cut down.

The rest of this document is the plan as it was written before the decision, kept as the steps to follow.

## The idea
The engine began as **Neon Kit**, for arcade games drawn flat (2D) or in perspective through the 2D batch
("projected" 3D), and was renamed **PerDia Engine** in 0.55 when it turned towards lit 3D worlds. The two halves are
now at different stages:

- The 2D and projected parts are mostly complete for what they are for: a fixed shooter, a side view, top-down rooms,
  a space fighter. They change rarely.
- The lit 3D part (the depth pass, its meshes, ground, water, lights, people, generators) is where nearly all the work
  goes, will go for a long time, and changes the contract often.

While they share one repository, every change to the lit part carries the finished half with it: its examples must
keep building, its tests run, its documents are kept in step, and the shared core cannot be reshaped for 3D worlds
without checking what that does to arcade games. The split would give back **Neon Kit** (2D and projected, stable) and
leave **PerDia Engine** (lit 3D worlds, moving).

## What is shared today
The engine is already divided into four **parts** (ARCHITECTURE.md, "Parts"; the lists `PERDIA_ENGINE_PART_*` in
CMakeLists.txt), and the `engine.parts` test keeps every include inside the lines. Counted 2026-12-03 by public header:

| Part | Headers | What it is | Neon Kit needs it | PerDia Engine needs it |
|---|---|---|---|---|
| core | 92 | the app, input, audio, saves, the interface, the 2D renderer and post-effects, fonts | yes | yes |
| 2d | 22 | tile maps, 2D physics, cameras, parallax | yes | no |
| 3d (projected) | 31 | perspective through the 2D batch, camera rigs, orientation, orbits, radar | yes | a little: the lit part's own files include 2 of the 31 (`render3d/orient3d.h`, `physics/collide3d.h`); a game on it also uses the camera rigs |
| fps (the lit pass) | 31 | the depth pass and everything drawn through it, brushes, walking, navigation, generators | no | yes |

So the split is not down the middle: **core is over half of the engine and both sides need all of it.** That one
fact decides which way of splitting is sensible.

## Four ways to do it

| | The way | What it buys | What it costs |
|---|---|---|---|
| A | **Stay one repository, build by part.** The default build, tests and gate leave the 2D and projected examples out unless asked for; documents are grouped by part. | Most of the daily cost goes (build time, test time, examples to keep passing); nothing is duplicated; undone in a minute. | The core still serves both: a core change for 3D must not break arcade games, checked at the release gate only. |
| B | **Freeze and fork.** Neon Kit is a clone of this repository at a tagged version, with the lit part taken out and the old name put back; it then takes fixes only. PerDia Engine deletes the 2D part and what only arcade games use, and is free to change the core. | Two small, honest projects; PerDia's core can be reshaped for worlds (no craft, score, waves or attract mode in its contract); Neon Kit can be called finished. | The core exists twice and drifts: a fix found in one is carried to the other by hand for as long as anyone cares. History is kept in both. |
| C | **Three repositories:** a shared core, and the two engines on top of it. | No duplicated code. | The most work and the most ceremony: a third version number, every core change tested against two users, and exactly the coupling the split is meant to end. |
| D | **Split the games, not the engine:** as A, and the arcade examples move to their own repository as games built on the engine. | The repository holds only what is being worked on, without forking code. | The 2D part's code stays and must keep compiling; the examples lag behind engine changes until someone updates them. |

**The view taken here:** do **A now** (it is cheap and loses nothing), and **B when one of the triggers below is
met**. C is not worth it for one maintainer: a shared core keeps the two tied together. D is A with more moving parts.

## When to split (the triggers for B)
Any one of these:

1. A core change the lit worlds need would make arcade games worse or more complicated (for example: places in
   doubles everywhere, the interface drawn in the 3D scene, the run / score / attract-mode contract removed, a
   renderer without the 2D batch as its frame).
2. Keeping the 2D and projected examples, labs, tests and documents current costs noticeable time in a release, with
   no change made to them on purpose in several months.
3. A public release is prepared: two projects with two clear purposes are easier to explain than one with both.

Until then the two halves cost little to keep together under A, and every month they stay together is a month of core
fixes that reach both for free.

## What A means (can be done at any time, in a day)
- The default build already makes `sample` and `labs` only. `sample` is a 2D fixed shooter and the tested template:
  give the lit part a small template of its own (a minimal walk through a lit room, cut down from `halls`) so 3D work
  never needs a 2D game built.
- Split the labs into sets by part (`labs.def` grows a part column; `PERDIA_LABS=fps` builds only the lit pass's).
- Tag every test with its part; `PERDIA_TESTS=engine` runs core and the parts being worked on, the gate runs all.
- Group the guide by part (it nearly is: `cookbook-2d.md`, `cookbook-projected.md`, `cookbook-depth.md`).
- The check that no include crosses the parts (`engine.parts`) stays as it is: it is what keeps B possible.

## What B means, step by step
Each step leaves both repositories building and their tests passing.

**0. Before the cut.**
- The release gate passes on `main` (`tools/check_games.sh`, all seven folders, both machines).
- `engine.parts` has no exceptions (true since 2026-11-29).
- Decide what the projected part is for PerDia: list which of its 31 headers the lit part and the games on it use
  (the camera rigs, orientation, view maths, picking) and which only projected games use (the painter's mesh,
  billboards, the 3D star sky, orbits, the radar and cockpit). The first group moves into the lit part's list or into
  core; the second leaves with Neon Kit.
- Tag the commit `split-base`. Both projects' histories start from it.

**1. Neon Kit (the stable one).**
- Clone the repository with its history; branch from `split-base`.
- Remove the fps part's files, `halls/`, the lit pass's labs, shaders (`engine_*`), the generators and hosts that
  need the lit pass (`gen/`, `view/` if it draws through it), and their tests and guide pages.
- Put the name back: the reverse of 0.55's table in CHANGELOG.md (`PERDIA_` to `NEON_`, `perdia_` to `neon_`, the
  save folder defaults, the documents). The 0.55 rename was done by script; keep that script's reverse.
- The starter stays as it is (one shape in an empty field), offering 2D and projected only.
- Version it 1.0: the contract is declared stable; from here it takes fixes and small additions, with shims allowed
  (the opposite of PerDia's rule).
- Trim PLAN.md, HANDOVER.md and TECH_DEBT.md to what is left.

**2. PerDia Engine (the moving one).**
- Remove the 2d part, `sample/`, `arena/`, `rooms/`, `orbit/`, the 2D and projected labs, `cookbook-2d.md`,
  `cookbook-projected.md` and guide chapter 06, and their tests.
- The new tested template is the small lit one from A; the starter starts in the lit pass.
- Then, and only then, take out of the core what only arcade games used, one change at a time, each with its
  CHANGELOG migration line: the 2D-only render helpers, arcade words and screens, contract hooks no world uses.
- The game built on it (in its own repository, not public) builds unchanged at the cut: it uses core, the camera rigs and the lit part.
  Raise its `PERDIA_GAME_NEEDS_ENGINE` to the first version after the cut and run its tests as the check.

**3. Afterwards.**
- For a set time (suggested: six months) a fix to a core file is offered to the other repository: a line in each
  CHANGELOG entry says "also in Neon Kit <version>" or "does not apply". After that the two are simply different
  projects.
- Each repository's ARCHITECTURE.md says once where it came from and where the other half lives.

## What it would cost
- A: about a day; no risk.
- B, steps 0 to 2: about a week of careful work, most of it documents, tests and the two renames, not code; then the
  slow removal of arcade-only core from PerDia, done as the need arises.
- The lasting cost of B is the duplicated core. It is real only while both engines are developed; if Neon Kit is
  truly finished, it is close to nothing.

## What could go wrong
- **The core is cut too early,** and a later arcade game needs what PerDia has since improved (the interface, fonts,
  audio). Guard: split only on a trigger, and keep the fix-sharing period.
- **The projected part is divided badly** (step 0), leaving PerDia with code it does not use or without a rig it
  needs. Guard: the include lists decide it, not judgement; `engine.parts` checks the result.
- **Two renames in one history** make `git blame` and old documents confusing. Guard: one rename commit, by script,
  with nothing else in it, as 0.55 did.
- **Save folders and tuning files** named for the engine change under a game. Guard: the name a game's saves use is
  the game's own (`game_info.h`), never the engine's; check that before the cut.

## Open questions
- Does `orbit` (projected 3D flight) belong with Neon Kit, as assumed here, or is flight wanted in lit worlds too?
- Do the generators (planets, terrain, people) stay inside PerDia Engine, or become a third thing later?
- Is Neon Kit to be published, or kept only as an archive that still builds?
