# Speed

Where the time of a step goes, what has been done about it, what was tried without success, and what could
come next, on the processor and on the graphics card. The rules for fast code are in [CLAUDE.md](../CLAUDE.md).

**Suggestion** marks steps that are not decided.

All numbers were measured on one machine: Intel Core Ultra 7 265K (8 fast and 12 small cores, 20 threads),
graphics built into the processor, Visual Studio build. "Large world" means 1920 x 1200 with about 89,000
creatures and 310,000 cells, started with `life_headless 20 1 100000 1920 1200`. Times are the best of several
runs taken in turns with the version they are compared with, because other programs on the machine easily
double them.

## How fast it is

Milliseconds per step:

| World | Threads | Before (623231a) | Faster step (0ef2dec) | With biting mouths (54115aa) |
|---|---|---|---|---|
| 89,000 creatures, 1920 x 1200 | 20 | 3.17 | 2.22 | 2.52 |
| 6,000 creatures, 640 x 400 | 20 | 0.287 | 0.227 | 0.234 |
| 1,500 creatures, 640 x 400 | 20 | 0.149 | 0.125 | 0.132 |
| 89,000 creatures, 1920 x 1200 | 1 | 35.3 | 18.4 | 19.5 |
| 6,000 creatures, 640 x 400 | 1 | 1.88 | 1.10 | 1.18 |

The faster step gives exactly the same worlds as before: every value of the state was compared after up to
3,000 steps in eight worlds, with one thread and with all.

In the window, in turbo, with the whole large world in view, a frame was 32 ms of simulating and 17.5 ms of
drawing. Drawing now takes 8.5 ms, which raises the speed from 255 to 319 steps per second.

## Where a step goes

Large world, all 20 threads, 2.59 ms per step (54115aa):

| Part | ms | Share | What limits it |
|---|---|---|---|
| `act_chunk`: contacts, forces, what each cell does | 0.95 | 37 % | computing; 11 times faster than on one thread |
| `place_chunk_cells`: where each cell is, how it holds or bites | 0.58 | 23 % | memory; 6 times faster than on one thread |
| `finish_chunk`: eating, wear, moving | 0.21 | 8 % | half of it is one sine and one cosine per creature |
| `copy_reordered`, every 30 steps | 0.19 | 7 % | memory only; 1.5 times faster than on one thread |
| `sort_stripe` | 0.14 | 5 % | memory |
| births, regrowth and lost cells, on one thread | 0.11 | 4 % | |
| `count_chunk_cells` | 0.08 | 3 % | memory; reads 11 MB to add up 89,000 numbers |
| `push_food_chunk` | 0.08 | 3 % | |
| everything else | 0.25 | 10 % | |

Three things explain most of it:

- **Memory, not computing, limits large worlds on all cores.** A creature owns about 1.3 KB in nine arrays, and
  a step reads or writes roughly 110 MB with 89,000 creatures. That is close to what the memory can deliver
  to 20 threads, so the parts that mostly move data hardly gain from more threads.
- **On one core, contacts dominate.** Even a world that fits into the processor's cache costs about 30 ns per cell
  in `act_chunk`, most of it in the search for neighbours.
- **Small worlds are limited by the thread pool.** Every parallel loop costs 5 to 8 microseconds before any work
  is done, and a step has ten of them. A world of 6,000 creatures gets only 5 times faster with 20 threads.

## What was done

Every one of these is marked in the code with a comment that starts with `Speed:` and says why.

- A cell searches only the tiles within its reach: mostly 2 x 2 instead of always 3 x 3.
- Neighbours are tested eight at a time without a branch per neighbour (`touch_run`); only real contacts
  leave that loop.
- The loop over the cells calls no functions for small things: `ALWAYS_INLINE`, and `above_zero` and
  `at_most_one` instead of `fmaxf` and `fminf`, which are real calls with Visual Studio.
- Changes to the water are added up per thread and tile (`WaterNote`) before they reach the shared array.
- The data of the next creatures is asked for a few creatures ahead (`FETCH`), the wiring and what a touch needs
  only for creatures that have any. On one core this alone took a fifth off the large world.
- The stripe of an item is noted when it is placed, which saves a division per item when sorting.
- The window hands cells and food to the graphics card as one list of squares (`Quads` in `main.c`), instead of
  corner by corner through raylib.

## Tried and dropped

So that nobody has to try them again without a new idea:

- **A new thread pool** (reading shared flags without locked instructions, one flag per worker, workers that
  wait 300 microseconds before they sleep). On a quiet machine 5 to 10 % faster in small worlds, the same in
  medium ones, 2 to 4 % slower in the large one; with other programs running it was 10 to 30 % slower, because
  waiting workers take cores away from working ones. With a shorter wait it was slower everywhere.
- **Compiler switches.** `/arch:AVX2` and `/GS-` change nothing (within 1 %). `/fp:fast` takes 7 % off on one core
  and nothing on all cores, and changes results.
- **How far ahead to fetch.** Anything from half to twice the chosen distances is equally fast.
- **Building a `Toucher` through a function** in `act_chunk` made the whole step a fifth slower with Visual Studio.
- **Vsync** does not hold turbo back: finishing a frame takes 0.1 ms.

## Next steps on the processor

Ordered by what they would bring to the large world on all cores.

1. **Suggestion: one block of data per cell.** Type, position, damage and mouth content of a cell lie in three
   arrays (`plans`, `damage`, `contents`), 128 to 160 bytes apart per creature, although the average creature has
   3.5 cells. Kept together as 12 bytes per cell, a creature would need one line of memory where it needs three
   now, in `act_chunk` and in `place_chunk_cells`. Estimated, not measured: 10 to 15 % of the step. It touches
   every file that reads `damage` or `contents`.
2. **Suggestion: reorder less often.** Creatures are sorted in memory every 30 steps (half a second), and every time
   all 1.3 KB of each are copied: 7 % of the step, limited by memory alone. Creatures drift slowly, so every 120 or
   240 steps should keep them just as close together. The order of creatures decides the order of births and
   deaths, so worlds would develop differently from before with the same seed; the rules stay the same.
3. **Suggestion: no pass for counting cells.** `count_chunk_cells` reads every body only to add up cell counts.
   The sums per chunk could be kept up to date where creatures are added, removed and change size, and counted
   again when they are reordered. 3 % of the step, but one more thing that has to stay in step with the bodies;
   `life_test` would have to check it.
4. **Suggestion: an own function for sine and cosine together.** The two calls per creature in `integrate` are
   5 to 7 % of a step on one core and about 4 % on all. Results would differ in the last digits from today,
   and would no longer depend on the compiler's library.
5. **Biting mouths have no cheap fix.** Since mouths bite, `place_chunk_cells` reads the damage, the content and
   the traits of every creature with a mouth, which made it 0.25 ms slower on all cores. Leaving out mouths that
   eat food only would help little, because 31 of the 32 diets can bite. Item 1 removes most of this cost,
   because damage and content would then lie next to the cell's type.
6. **Suggestion: fill the list of squares on all cores.** Of the 8.5 ms a frame takes to draw, 3.7 ms is one thread
   working out the corners of 260,000 cells. In two passes (count per chunk, then fill) it would take under 1 ms.
7. **Suggestion: simulate while drawing.** In turbo the simulation stands still while a frame is drawn, 10 to 20 %
   of the time. A thread of its own for the simulation needs a second copy of everything the window shows.

## Graphics card

1. **Built: squares as a list.** Each cell and each piece of food is five numbers (centre, half an axis, colour);
   a small program on the card works out the four corners. If the card cannot do it, raylib draws them as before.
2. **Suggestion: let the card work out where the cells are.** Send each body's position and angle once, and per
   cell only its place in the body and its type. The 3.7 ms of filling the list become a plain copy, and
   item 6 above is not needed.
3. **Not recommended now: the simulation itself on the card.**
   - *What could move:* placing, sorting, the search for contacts, forces and moving, as a compute shader over
     the same grid. That is about 60 % of a step. Wiring, eyes, births from DNA, lost cells and deaths are
     irregular and partly one after another on purpose; they would stay on the processor.
   - *What it costs:* the processor needs the results of every step (energy, damage, who touched whom), and
     the card needs the births and deaths. Carrying 10 to 40 MB there and back takes an estimated 1 to 3 ms
     per step, as long as the whole step takes today.
   - *What it breaks:* cards and drivers round differently, so the same seed would no longer give the same
     world on every machine, and never the same as the processor version. The core would need OpenGL 4.3
     (raylib has to be built for it) behind an interface that keeps `sim.c` free of raylib.
   - *What it would bring here:* this machine's graphics share the memory of the processor, which is already
     what limits the step. Even with a separate card and the moved 60 % for free, the step could get at most
     2.5 times faster, and realistically less than 1.5 times after the transfers.
   - *When to look again:* when worlds of more than a million cells are the goal and a separate graphics card
     is the target. Until then the first two steps for the processor bring more for far less.

## How to measure

- `life_headless <seconds> <seed> <creatures> <width> <height> <threads>` prints ms/step once per simulated second.
  Run the old and the new program in turns and compare the best values.
- For one thread, pin the program to a fast core; on a small core everything takes twice as long.
- A change that must not alter results is checked by comparing the whole state after a few hundred steps in
  several worlds, with one thread and with all. `life_test` checks one world this way.
