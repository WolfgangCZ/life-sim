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

Milliseconds per step. The first round of work:

| World | Threads | Before (623231a) | Faster step (0ef2dec) | With biting mouths (54115aa) |
|---|---|---|---|---|
| 89,000 creatures, 1920 x 1200 | 20 | 3.17 | 2.22 | 2.52 |
| 6,000 creatures, 640 x 400 | 20 | 0.287 | 0.227 | 0.234 |
| 1,500 creatures, 640 x 400 | 20 | 0.149 | 0.125 | 0.132 |
| 89,000 creatures, 1920 x 1200 | 1 | 35.3 | 18.4 | 19.5 |
| 6,000 creatures, 640 x 400 | 1 | 1.88 | 1.10 | 1.18 |

The second round started from 78ec3f8, which was slower than the last column because much had been added in
between (stone, eyes and eyespots, more neurons, thrusters that turn):

| World | Threads | Before (78ec3f8) | Now | |
|---|---|---|---|---|
| 89,000 creatures, 1920 x 1200 | 20 | 3.25 | 2.49 | 23 % less |
| 6,000 creatures, 640 x 400 | 20 | 0.307 | 0.238 | 22 % less |
| 1,500 creatures, 640 x 400 | 20 | 0.161 | 0.131 | 19 % less |
| 89,000 creatures, 1920 x 1200 | 1 | 25.1 | 23.7 | 5 % less |
| 6,000 creatures, 640 x 400 | 1 | 1.65 | 1.56 | 5 % less |
| Flat world, 3,000 creatures, mean of the first 10 minutes | 20 | 0.248 | 0.156 | 37 % less |
| Ocean, 6,000 creatures, mean of the first 6 minutes | 20 | 0.348 | 0.295 | 15 % less |

Nearly all of the second round is about memory and about the threads, so it shows on all cores and hardly on one.

The first round gives exactly the same worlds as before: every value of the state was compared after up to
3,000 steps in eight worlds, with one thread and with all. So does the second, with one exception (see "Tiny
numbers" below). It was checked with the checksum that `life_headless` prints, in 16 worlds of all kinds for up
to 18,000 steps, with one thread, with a few and with all.

In the window, in turbo, with the whole large world in view, a frame was 32 ms of simulating and 17.5 ms of
drawing. Drawing now takes 8.5 ms, which raised the speed from 255 to 319 steps per second (first round).

### After shade, exposure and connections with new cells

These changed the rules, so the worlds are other ones than before and only part of the difference is the code.
Measured in turns with the build before (e4f5530), while another program used two threads:

| World | Threads | Before (e4f5530) | Now |
|---|---|---|---|
| Large world | 20 | 2.75 | 3.66 |
| Large world, connections of new cells not read | 20 | | 3.08 |
| Flat world, 3,000 creatures, mean of the first 10 minutes | 20 | 0.184 | 0.186 |
| Ocean, 6,000 creatures, mean of the first 6 minutes | 20 | 0.339 | 0.289 |

- **The large world is not the same world any more.** A cell gene is 7 bits longer, so random DNA of the same
  length builds smaller bodies: 82,000 creatures of 3.8 cells where there were 70,000 of 4.6, with the same
  310,000 cells. And 53,000 of them start with a connection, where it was 25,000.
- **A creature with connections costs about half as much again as one without.** That is 0.6 ms of the difference:
  0.25 ms in placing the cells (a wire to a grab or a mouth makes `touch_of` read the wiring and the signals)
  and 0.4 ms in acting. After 12 hours of evolution a sixth to two fifths of the creatures have connections,
  where it was a tenth, so worlds that have developed lose less than this one.
- **Shade** (`update_shade`, every 15 steps) takes 0.02 ms per step in the large world (0.6 %) and 0.08 ms in a
  flat world of that size (2 %). In a flat world of 640 x 400 it is 0.01 ms, which is 5 % of that step. The
  ocean is worked out down the columns on all threads; around a lamp only four threads work, one per quarter.
- **Open sides** (`open_sides`) compare every cell of a body with every other, but only when the body wears,
  every 30 steps. Eating, wearing and moving went from 0.20 to 0.24 ms with 18 % more creatures.
- The two smaller worlds cost what they did, but hold other creatures by then: 704 instead of 1,053 in the flat
  one, 5,200 cells instead of 5,600 in the ocean.

## Where a step goes

Large world, 2.49 ms per step on all 20 threads and 25.8 ms on one. `life_headless` prints this table at the end
of every run.

| Part | ms on 20 threads | Share | Times faster than on one thread |
|---|---|---|---|
| creatures act (`act_chunk`): contacts, forces, what each cell does | 1.00 | 40 % | 13.3 |
| cells are placed (`place_chunk_cells`): where each cell is, how it holds or bites | 0.42 | 17 % | 7.0 |
| food is pushed (`push_food_chunk`) | 0.25 | 10 % | 15.4 |
| stripes are sorted by tile (`sort_stripe`) | 0.17 | 7 % | 9.1 |
| creatures eat, wear and move (`finish_chunk`) | 0.17 | 7 % | 12.9 |
| births, lost cells and deaths, on one thread | 0.12 | 5 % | 1.1 |
| creatures are sorted in memory (`copy_reordered`), every 30 steps | 0.11 | 4 % | 2.7 |
| items are handed to stripes (`hand_to_stripes`) | 0.07 | 3 % | 12.3 |
| food is placed and moves | 0.09 | 4 % | 5.5 |
| water, currents, heat, decaying food, new life | 0.10 | 4 % | |

Eight fast cores and twelve small ones are worth about 14 to 15 fast ones, so 13 is close to all there is.

What explains most of it:

- **Computing limits the step now, and the search for neighbours is most of it.** On one core, testing which
  items a cell touches (`near_four`, `near_eight`, `touch_run`, `touch_neighbours`) takes 28 % of the step and
  dealing with the contacts another 12 %. These parts already scale with the cores.
- **Memory limits what only moves data.** A creature owns about 1.4 KB in eight arrays. Placing the cells, sorting
  stripes and sorting creatures in memory gain less from more threads, because the memory cannot deliver faster.
- **One thread does the births and deaths.** They need a fixed order. What could be prepared on all threads
  (reading the DNA of the next child, checking whether a cell can grow back) already is.
- **Small worlds are limited by the thread pool.** Every parallel loop costs 5 to 8 microseconds before any work
  is done, and a step has at least ten of them. A world of 6,000 creatures gets only 6 to 7 times faster with
  20 threads.

## What was done

Every one of these is marked in the code with a comment that starts with `Speed:` and says why.

First round:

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

Second round, with what each took off the large world on all threads:

- **One block of data per cell** (`Cell`, `Cells` in `sim.h`), 7 %. Type, position, damage and mouth content of a
  cell were in three arrays; now they are 12 bytes side by side, and five cells fill one line of memory. Placing
  the cells and acting read one line per creature where they read three. `BodyPlan` is only what the DNA says at
  birth; `sim_plan` builds one from a living body for code that is not in a hurry.
- **A body is exactly two lines of memory** (`Body`, `BODY_LINE`), part of 9 % together with the next three. The
  first line is all that placing and touching read, and acting writes only to the second, so threads that work on
  neighbours do not take each other's lines away. All arrays of creatures begin at a line (`lines_alloc`).
- **No pass that counts cells.** Every chunk of creatures has its own room in the list of items
  (`chunk_first_item`), so nothing has to be added up before the cells are placed.
- **Less work on one thread.** The DNA of the next child is read on all threads (`plan_later`, `plan_noted`), a
  child is built where its parent finishes the step (`kept_child`), whether a cell can grow back is found out on
  all threads (`cell_to_regrow`), and the loop over births and deaths skips eight creatures at a time when
  nothing happens to them (`next_event`). The keys for sorting creatures in memory are worked out on all
  threads (`key_chunk`).
- **Food is tested against eight items at a time** (`push_food_from`), like cells are.
- **How strongly a cell holds or bites** is worked out with one test per cell, and the wiring is read only for
  bodies that have a wire to a grab or a mouth (`Body.touch_wired`, `TouchRules`), 2 to 3 %.
- **Every thread has its own share of each loop** (`Share` in `jobs.c`), 6 %, and 4 to 7 % in smaller worlds. A
  thread works on the same creatures in every loop of a step, so their data is still in the cache of its core.
  It takes from the share of others only when its own is done. Before, any thread took any chunk.
- **Tiny numbers count as zero** (`tiny_as_zero` in `jobs.c`), nothing in short runs, 20 to 25 % after a few
  minutes in a flat world. See below.
- **Sorting creatures in memory moves only what is in use** (`copy_reordered`), 3 %. Places for cells and wires
  that a creature does not have are 0, so they are not copied; `life_test` checks that they are.

### Tiny numbers

A spin or a speed that loses a share per step never reaches zero. It ends at the smallest numbers a float can
hold (below 1e-38) and stays there for good, and the processor works with such numbers about a hundred times
slower than with others. After four minutes, 39 % of the creatures and 19 % of the food in a flat world had
such a speed or spin; in the ocean it was 17 % of the creatures after six. The step got slower the longer a
world ran.

Now the processor is told to count these numbers as zero while a parallel loop runs. This is the only change
that alters results: a creature that had come to rest with a spin of 1e-40 now has a spin of 0. In 12 of 14
test worlds nothing else changed. In the other two (currents around stone, where the flow passes through such
numbers while it builds up, and a flat world after four minutes) the last digits of other numbers changed as
well, and from there a world develops differently from before, like with any other change in rounding. The
energy total and the independence from the number of threads are not affected; both were checked again.

## Tried and dropped

So that nobody has to try them again without a new idea:

- **A new thread pool** (reading shared flags without locked instructions, one flag per worker, workers that
  wait 300 microseconds before they sleep). On a quiet machine 5 to 10 % faster in small worlds, the same in
  medium ones, 2 to 4 % slower in the large one; with other programs running it was 10 to 30 % slower, because
  waiting workers take cores away from working ones. With a shorter wait it was slower everywhere.
- **Waking the workers one after another**, each waking two more, instead of all at once: no gain.
- **Waiting longer before a worker sleeps** (`SPIN_ROUNDS` 10,000 or 50,000 instead of 2,000): within 2 % either
  way, and worse in the best runs.
- **Larger shares for the fast cores**, measured from how many chunks each thread got through in the loop before:
  2 % slower in the large world, the same elsewhere. Taking from the shares of others evens it out well enough.
- **Compiler switches.** `/arch:AVX2` and `/GS-` change nothing (within 1 %). `/fp:fast` takes 7 % off on one core
  and nothing on all cores, and changes results.
- **How far ahead to fetch.** Anything from half to twice the chosen distances is equally fast.
- **Building a `Toucher` through a function** in `act_chunk` made the whole step a fifth slower with Visual Studio.
- **Marking grabs and mouths first** and working out their touch in a loop of their own, or a switch over all
  cell types: both slower than one test per cell (3.2 to 3.4 against 3.0 ms for placing on one thread).
- **Pushing food in the order of the sorted items** instead of the order of the food: 1 to 6 % slower.
- **Collecting the neighbours of a whole creature once** and testing its cells against that list: the same
  results, but 3 to 13 % slower. The search per cell is predictable for the processor; a list of varying
  length is not.
- **Skipping the search for creatures with nobody near**, found out from how many items lie in the tiles around:
  0 to 5 % slower. The test costs as much as the search it saves.
- **Sorting creatures in memory less often**, every 60, 120 or 240 steps instead of 30: 2 to 5 % faster on all
  threads, but up to 5 % slower on one, and worlds develop differently. Since the sorting moves less memory,
  what is left to gain is 2 % at most, and about as much is lost because neighbours lie further apart.
- **Vsync** does not hold turbo back: finishing a frame takes 0.1 ms.

## Next steps on the processor

Ordered by what they would bring to the large world on all cores. None of them is large any more.

1. **Suggestion: wider tests for neighbours where the processor can.** The tests work on four numbers at a time,
   with instructions that every 64-bit processor has. Most processors since 2013 can do eight (AVX2). It needs
   a second version of `near_four`, `near_eight` and `touch_run`, chosen when the program starts, and both must
   give the same results. They are a quarter of the step on one core; perhaps 5 % of the step.
2. **Suggestion: an own function for sine and cosine together.** The two calls per creature in `integrate` are
   about 4 % of a step on one core. Results would differ in the last digits from today, and would no longer
   depend on the compiler's library.
3. **Suggestion: signals of a cell side by side.** `Signals` holds three arrays of 32 numbers. As 12 bytes per cell,
   like `Cell`, a wired creature would need one line of memory instead of three. It only helps creatures with
   wires. That was perhaps 1 %; it is more since new cells bring connections (see above).
4. **Suggestion: work out how firmly a wired grab or mouth holds while the creature acts**, when its wiring and
   signals are at hand anyway, and keep it with the cell. Placing the cells would not read them a second time;
   at most the 0.25 ms that wired creatures add to it in the large world.
5. **Suggestion: fill the list of squares on all cores.** Of the 8.5 ms a frame takes to draw, 3.7 ms is one thread
   working out the corners of 260,000 cells. In two passes (count per chunk, then fill) it would take under 1 ms.
6. **Suggestion: simulate while drawing.** In turbo the simulation stands still while a frame is drawn, 10 to 20 %
   of the time. A thread of its own for the simulation needs a second copy of everything the window shows.
7. **The GCC build is 4 to 12 % slower** than the Visual Studio build on this machine. Nobody has looked into why.

## Graphics card

The full plan is in [GPU.md](GPU.md). In short:

- **Built: squares as a list.** Each cell and each piece of food is five numbers (centre, half an axis, colour);
  a small program on the card works out the four corners.
- **Next for drawing:** fill that list on all cores (item 5 above), then measure how busy the card itself is.
- **The simulation stays on the processor for now.** This machine's graphics share the memory that already
  limits a step. Moving only the search for contacts makes a step at most 2.2 times faster on any card; moving
  everything a creature does could bring more, but every mechanic would then be written twice. An experiment
  of a day or two decides whether a separate card is worth it.

## How to measure

- `life_headless <seconds> <seed> <creatures> <width> <height> <threads>` prints ms/step once per simulated second,
  and at the end a checksum of the whole state and where the steps went.
- Run the old and the new program in turns and compare the best values. Keep a copy of the program from before
  the change for this.
- For one thread, pin the program to a fast core; on a small core everything takes twice as long.
- A change that must not alter results has to print the same checksum as before, in several worlds (with stone,
  with currents, flat, narrow, large) and with one thread and with all. `life_test` compares one thread with all
  in its own worlds.
- A world slows down or speeds up as it develops. Compare runs of the same length, and look at a run of several
  minutes as well: the tiny numbers above only showed after two.
