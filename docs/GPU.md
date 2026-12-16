# Graphics card

What the graphics card can do for this simulation, what is built, and in which order the rest would be worth
trying. The measured times this builds on are in [SPEED.md](SPEED.md), the rules it has to respect in
[CLAUDE.md](../CLAUDE.md).

**Suggestion** marks steps that are not decided. Numbers called *estimated* or *expected* are not measured.

## In short

- **Drawing: yes.** The first step is built and halved the time of a frame. Two smaller steps remain.
- **Simulating: not on this machine.** Its graphics are part of the processor and share its memory, which is
  already what limits a step on all cores.
- **Simulating on a separate card: only as a whole, and at a price.** Moving just the search for contacts can
  make a step at most 2.2 times faster. Moving everything a creature does could bring more, but then every
  mechanic has to be written twice. One experiment of a day or two, described below, tells whether it is
  worth starting.

## What this machine has

- Graphics: "Intel(R) Graphics", built into the Core Ultra 7 265K. No separate card.
- It has no memory of its own. It uses the same 96 GB (two DDR5-4800 modules) as the 20 processor threads.
- raylib 5.5 asks for OpenGL 3.3. That is enough for drawing lists of squares. Computing on the card needs
  OpenGL 4.3; raylib can be built for it (`OPENGL_VERSION=4.3`) and then offers compute shaders and buffers the
  card can read and write (`rlLoadComputeShaderProgram`, `rlLoadShaderBuffer`, `rlReadShaderBuffer`).
  Whether this card's driver runs them well is not tested.

## Drawing

Large world (89,000 creatures, 260,000 cells) completely in view, in turbo, per frame:

| | Simulating | Drawing | Steps per second |
|---|---|---|---|
| raylib calls per corner | 32 ms | 17.5 ms | 255 |
| List of squares (built) | 32 ms | 8.5 ms | 319 |

Of the 8.5 ms, 3.7 ms is one thread working out the squares of all cells, 2.9 ms is sending what raylib and
the list have collected (2.2 ms of that even in a small world), 1.5 ms the water, specks and scenery, and
0.5 ms the panels. Only the processor's side is known: finishing a frame takes 0.1 ms, so the processor
never waits for the card, but how busy the card is has not been measured.

1. **Built: squares as a list.** `Quads` in `main.c`. A cell or a piece of food is five numbers (centre, half an
   axis, colour); the card works out the four corners. A card that cannot do it gets raylib's calls as before.
2. **Suggestion: fill the list on all cores.** Count the squares per chunk of creatures, then let every chunk
   write its part of the list. Expected: 3.7 ms become less than 1 ms. No new technique, the order of the
   squares stays the same, and it is the same change as item 6 in [SPEED.md](SPEED.md).
3. **Suggestion, only if 2 is not enough: let the card work out where the cells are.** Send per creature its
   position, angle and brightness, and per cell only its place in the body and its type; the card combines
   them. The list would no longer be worked out at all, only copied. It needs a second kind of data on the
   card that cells look up by the number of their creature (a texture of numbers; raylib offers nothing
   better for OpenGL 3.3), and the details shown when zoomed in would stay on the list. More machinery than 2 for
   at most the same 3 ms.
4. **Suggestion: measure the card itself** with a timer query around the frame, before doing more. If the card
   needs longer than a frame at 60 per second for 260,000 squares with smoothing of the edges, the next step is
   fewer squares, not faster filling.
5. **Suggestion: fewer squares when zoomed far out.** With the whole large world in view a cell is 0.6 pixels
   wide. One square per creature in its average colour would be 3.5 times fewer. This changes how the world
   looks, so it is a decision about looks first.
6. **Suggestion: water colours on the card.** The colour of every water tile is worked out on one thread and
   sent as a picture each frame, part of the 1.5 ms above. A small shader could do it from the raw energy and
   heat. Worth it only after the other steps.

## Simulating on the card

### What a step is made of

Large world, all 20 threads, 2.59 ms per step (54115aa). The split of `act_chunk` is taken from samples on one
core.

| Part of a step | ms | On the card? |
|---|---|---|
| Placing the cells and sorting them into tiles | 0.84 | Yes. Placing is the same sum for every cell. Sorting needs a counting sort with sums over all tiles, the hardest part to write. |
| Search for contacts, forces, damage from spikes and bites, claims on food | 0.57 | Yes. Every creature works out only what happens to itself, as the threads do now. Claims on food need the smallest of several 64-bit numbers, which the card cannot do in one go. |
| What each cell does: leaves, mouths, thrusters, signals, eyes | 0.38 | Possible, but it is the part that changes with every new mechanic. |
| Eating, wear, healing, moving | 0.21 | Possible. Sine and cosine round differently on a card. |
| Food: pushing and moving | 0.11 | Yes. |
| Reordering creatures in memory | 0.22 | Not needed on a card in this form. |
| Births, regrowth, lost cells, deaths | 0.13 | No. They read DNA, build bodies, cut bodies apart and change the list of creatures, one after another on purpose. |
| Water, flow, heat, new life, lineages | 0.13 | No need, they are small. |

### Two ways to split the work

**A. Only contacts on the card.** The processor keeps all data and sends the positions each step; the card
places, sorts, searches and returns forces, damage and claims; the processor does the rest.

- Moves 1.41 ms of the 2.59. Even if the card needed no time at all, a step would take 1.18 ms: 2.2 times
  faster at the very best.
- About 3 MB go to the card and 4 MB come back in every step (estimated from the sizes of the data), and the
  processor has to wait for the answer. How long that takes is the main unknown.
- `touch_item` and everything it calls would exist twice, in C and as a shader. It changed with each of the
  last two mechanics (grab cells, biting mouths).

**B. Everything a creature does on the card.** The card keeps the creatures; the processor only gets the list
of events of a step (89 KB) and the few creatures they concern, carries out births and deaths, and sends back
what changed. Drawing can read the same data without any copy.

- Moves 2.3 ms of the 2.59, and almost nothing has to travel. This is the only way to a large gain.
- Every cell type, the wiring, the eyes and wear would be written twice and kept the same in both, and every
  proving ground would have to pass on both. In a project that mostly grows by new mechanics, this is the
  real price: each mechanic costs about twice the work from then on.
- `life_headless` and `life_test` have no window and therefore no card. Either they keep using the processor
  version, which then must stay complete, or they open a hidden window.

### What stands against it

- **Same seed, same result.** Cards and drivers round differently and may combine a multiplication and an
  addition into one step. Worlds from the card would differ from those of the processor version and from
  those of another card. The rule in CLAUDE.md would hold only for "same machine and same driver".
  The energy total would still be exact, because energy is whole numbers and cards add those exactly.
- **The core without raylib.** The shader code would have to live outside `sim.c` and be handed to it as a
  function the step calls, so that the core still builds and runs alone.
- **This machine.** The step is limited by how fast memory delivers data to 20 threads. The built-in graphics
  draw from the same memory, so they cannot be faster at exactly the thing that is slow. No gain is expected
  here; it has not been measured.
- **Size.** Today's largest world, 100,000 creatures, takes 2.5 ms per step, 400 steps per second. A card
  starts to matter when worlds are meant to be several times larger than the processor can hold at a useful
  speed, which also means raising `MAX_CREATURES` and the memory that goes with it.

### What it could bring

Expected, not measured: a separate card of the middle class moves data several times faster than this
machine's memory and runs thousands of small threads. Searches for neighbours in a grid of a few hundred
thousand items are ordinary work for such a card. With split B, a step of the large world could come down
from 2.5 ms to well under 1 ms, or worlds of one to three million cells could run at today's speed.
With split A the gain stays below 2.2 times whatever the card.

### The experiment that decides

**Suggestion.** One or two days, nothing in the core changes:

1. A tool that includes `sim.c`, runs a large world for a few hundred steps and writes the positions, owners
   and tiles of all items to a file, together with the forces the processor worked out for them.
2. A small program with a hidden window and raylib built for OpenGL 4.3. It loads the file into buffers on
   the card, runs a compute shader that searches the neighbours of every cell and adds up the contact forces
   per creature, reads the result back and compares it with the processor's (equal up to rounding).
3. It reports the time for the search alone and for the search with sending and reading back, on this
   machine and on one with a separate card.

Go on only if the card does placing, sorting and searching, with the transfers, in under 0.5 ms for the large
world. That is the point where split A makes a step 1.5 times faster, and it shows that split B is within
reach. On this machine the expected answer is no.

### If the answer is yes

1. Split A as a choice at start-up, with the processor version as the one everything is compared with.
2. `life_test` checks on the card what does not depend on rounding: the energy total, bodies in one piece,
   contacts found by the grid equal to those found by testing every pair. All proving grounds must pass.
3. Change the rule about equal results in CLAUDE.md to what then holds, and say in MECHANICS.md that worlds
   from the card and from the processor differ.
4. Only then decide about split B, knowing what a second version of a mechanic costs in practice.

## What helps both

One block of data per cell (item 1 in [SPEED.md](SPEED.md)) is worth doing first. It is expected to make the
processor version 10 to 15 % faster, and it is the form a card needs anyway: one record per cell with its
type, its place, its damage and its content, instead of three arrays that are far apart.

## Not planned

Other ways to reach the card (CUDA, OpenCL, Vulkan). Each would be a second large dependency next to raylib,
and CUDA runs on cards of one maker only. OpenGL 4.3 through raylib is enough for everything above.
