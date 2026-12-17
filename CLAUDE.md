# Life Sim

Artificial life simulation in C11 with raylib and raygui. Creatures are rigid bodies
built from square cells, move freely (no grid), and each cell type has its own mechanic.
How the world works is described in [docs/MECHANICS.md](docs/MECHANICS.md).
Where the time goes, what was tried for speed and what could come next is in [docs/SPEED.md](docs/SPEED.md).
What is planned next is in [docs/PLAN.md](docs/PLAN.md); move items to MECHANICS.md once they are built.

## Core rules

1. **Performance.** The goal is as many simultaneous creatures as possible.
   - Cost per step must stay close to linear in the number of cells. Never compare all
     creatures with all creatures; use the spatial grids.
   - Use all cores. Split work with `jobs_run` so that each thread writes only to its own creature
     (read others, change yourself). Shared places like the water collect changes with integer
     atomics; births and deaths happen one after another at the end of the step.
   - No heap allocation during a step. All pools are allocated once in `sim_create`.
   - Keep per-step data (`Body`, cell arrays) small and packed. Rarely used data
     (`Dna`, `Wiring`) lives in separate arrays. New data per creature goes into `CREATURE_ARRAYS_WHOLE` in `sim.h`.
   - Compute sin/cos once per creature, never per cell.
   - Draw in batches and skip what is off screen.
   - Measure before and after changing `sim_step` with `life_headless`, and report ms/step. It also prints where the
     step went and a checksum of the whole state; a change that is only meant to be faster must leave the checksum as it was.
   - A comment that starts with `Speed:` marks code that is written in a roundabout way on purpose, because it
     was measured to be faster. Keep it that way, or measure again before simplifying it.
2. **Emergence.** Set rules and let different kinds of creatures emerge; never target an exact behaviour.
   - No code for species, roles or goals ("herbivore", "hunt", "flee"), and no fitness score.
     Such names are allowed only in statistics.
   - A rule may bundle several natural processes into one (like eating), but keep the number of rules
     and constants as small as possible so they are easy to tweak. Prefer removing a rule to adding one.
3. **Closed energy budget.** Nothing is made out of thin air. Energy only moves between water,
   creatures and food, and the total stays constant. Every new mechanic must say where its energy
   comes from and where it goes. Energy is stored as whole units
   (`Energy` in `sim.h`), so the total must stay exactly the same.
4. **Documented mechanics.** Change `docs/MECHANICS.md` together with any change to rules or constants.

## Technical rules

- The simulation core (`src/sim.*`, `src/dna.*`) never includes raylib. It must run headless.
- Same seed and same build give the same result, whatever the number of threads. Parallel code uses
  `creature_rng`, the rest `s->rng`; nothing may depend on the order in which threads finish.
- DNA is read only at birth. After that, `cells` is the living body (a `Cell` holds everything about one cell) and can
  lose cells (`lose_cells`), so anything stored per cell must be moved there too. `sim_plan` gives it as a `BodyPlan`.
  Places for cells and wires that are not in use stay 0, because only the part in use is moved when creatures are
  sorted in memory (`copy_reordered`).
- In the DNA, every string of bits must be readable. Mutation never looks at what the bits mean.
- Numbers below the smallest normal float count as zero inside `jobs_run` (see `tiny_as_zero` in `jobs.c`).
- Run `life_test` after changing anything but the window. It takes a few seconds.
- The code must build with both MSVC and GCC.
- Stone is changed only through `sim_set_stone`, which also keeps the energy total and what follows from the stone up to date.
- Movement comes from physics: cells apply forces, nothing sets a position or velocity directly.

## Testing mechanics

Test a mechanic in a proving ground (`src/grounds.c`), not with a long simulation: a small world with a few
hand-built creatures, in which only what is being tested is switched on.

- Every new mechanic gets a ground, every changed rule an updated one. Show the contrast in one world, such as the
  same body with and without a shell side by side.
- A ground must fail if the mechanic is broken or missing. `says` reports the measured values.
- `life_test` runs all grounds and checks the total energy in each. In the window, G opens them to watch.
- Runs of many creatures are only for speed and for what cannot be isolated (thread independence, collisions).

## Build and run

- `build.bat` uses Visual Studio if installed, otherwise GCC. `build.bat gcc` or `build.bat msvc` forces one.
- Programs land in `bin/`: `life_sim.exe` (window), `life_headless.exe [seconds] [seed] [creatures] [width] [height] [threads] [flat|map|wild|seas|river|oases|caves|whirls|maze] [wrap]`,
  `life_test.exe` (automatic checks).
- `life_sim.exe --shot <seconds> [zoom]` saves `screenshot.png` and exits.

## Adding a cell type

Extend `CellType` in `dna.h`, add a row with a description to `CELL_DEFS`, add its behaviour to `act_chunk` in `sim.c`,
give it a letter and a ground in `grounds.c`, and describe it in `docs/MECHANICS.md`. A cell that accepts connections also goes into `takes_input` in `dna.h`;
what it puts out is written to `signal[k]`, only if the creature is `wired`; a cell with more outputs than that goes into `has_output`. Expensive outputs are worked out only if
`Wiring.read` says that something is connected to them.

Numbers that can be tuned are fields of `Params` with their normal value in `sim_normal_params` (or `CELL_DEFS`), never
constants in the code. Add each to the tables of the Mechanics window (`CELL_SETTINGS`, `GROUPS` in `main.c`).

Statistics about all creatures belong in `src/census.c`, which only runs while its window is open.
`src/lineage.c` counts families of creatures at every birth and death, so `sim.c` must report each one to it.

A new property of the whole creature is a `Trait` in `dna.h` with a default in `dna.c`.
