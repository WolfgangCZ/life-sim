# Life Sim

Artificial life simulation in C11 with raylib and raygui. Creatures are rigid bodies
built from square cells, move freely (no grid), and each cell type has its own mechanic.
How the world works is described in [docs/MECHANICS.md](docs/MECHANICS.md).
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
     (`Dna`, `Wiring`) lives in separate arrays. New data per creature goes into `CREATURE_ARRAYS` in `sim.h`.
   - Compute sin/cos once per creature, never per cell.
   - Draw in batches and skip what is off screen.
   - Measure before and after changing `sim_step` with `life_headless`, and report ms/step.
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
- DNA is read only at birth. After that, `plans` is the living body and can lose cells (`lose_cells`), so anything
  stored per cell must be moved there too. In the DNA, every string of bits must be readable. Mutation never looks at what the bits mean.
- Run `life_test` after changing `sim.c`, `dna.c` or `jobs.c`.
- The code must build with both MSVC and GCC.
- Movement comes from physics: cells apply forces, nothing sets a position or velocity directly.

## Build and run

- `build.bat` uses Visual Studio if installed, otherwise GCC. `build.bat gcc` or `build.bat msvc` forces one.
- Programs land in `bin/`: `life_sim.exe` (window), `life_headless.exe [seconds] [seed] [creatures] [width] [height] [threads]`,
  `life_test.exe` (automatic checks).
- `life_sim.exe --shot <seconds> [zoom]` saves `screenshot.png` and exits.

## Adding a cell type

Extend `CellType` in `dna.h`, add a row with a description to `CELL_DEFS`, add its behaviour to `act_chunk` in `sim.c`,
and describe it in `docs/MECHANICS.md`. A cell that accepts connections also goes into `takes_input` in `dna.h`;
what it puts out is written to `signal[k]`, only if the creature is `wired`.

A new property of the whole creature is a `Trait` in `dna.h` with a default in `dna.c`.
