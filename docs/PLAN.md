# Plan

Ideas for what comes next. [MECHANICS.md](MECHANICS.md) describes what exists today; when something here
is built, it moves there.

Every item has to fit the core rules in [CLAUDE.md](../CLAUDE.md): fast with many creatures, behaviour
emerges instead of being scripted, and energy never appears from nowhere.

**Suggestion** marks additions that are not decided. Questions are collected at the end.

## Overview

| Step | What | Needs |
|---|---|---|
| 1 | DNA as a code | **built** |
| 2 | Reproduction by division | **built** |
| 3 | Shell and fat cells | **built** |
| 4 | Damage per cell, spikes | **built** |
| 5 | Wear instead of an age timer, repair and regrowth | **built** |
| 6 | Connections between cells, neurons | **built** |
| 7 | Vision | 6, otherwise nothing can react to it |
| 8 | Grab cells | 6 to let go again |

Steps 7 and 8 do not depend on each other, so they can be swapped.

## 1 and 2. DNA and division

Built, see *DNA* and *Life cycle* in [MECHANICS.md](MECHANICS.md).

## 3 and 4. Shell, fat and spike cells, damage

Built, see *Cells* and *Damage* in [MECHANICS.md](MECHANICS.md).

## 5. Wear and repair

Built, see *Wear and repair* in [MECHANICS.md](MECHANICS.md).

## 6. Connections between cells

Built, see *Connections* in [MECHANICS.md](MECHANICS.md). Later cells get inputs and outputs too: a spike
reports that it hit something, a fat cell how full it is.

## 7. Vision

- An eye sees in all directions by default. The cells around it block its view.
- What it can see is worked out once, when the creature is born.
- **The narrower the view, the farther it sees.** An eye inside a U-shaped pocket may see only 45 degrees,
  but much farther than an open one.
- Each eye senses one kind of thing, such as food or other creatures. Which one is part of the DNA.
- The strength of its output says something about what it sees: how much of it, or how far away it is.

**Suggestions**
- Keep the visible area the same for every eye. With 45 degrees instead of 360, the range is then
  about 2.8 times as long, and no shape is simply better than another.
- Nearer things give a stronger signal and several things add up, up to 1. That covers both "how many"
  and "how far" with one rule.
- Direction needs no extra output: a creature with two narrow eyes facing different ways can tell left
  from right.

**Technical note:** this will be the most expensive mechanic. Eyes can use the collision grid, which already
holds cells and food. Looking only every few steps, spread over the creatures, keeps it affordable.

## 8. Grab cells

- A cell that holds on to another creature, or to an object.
- **Suggestion:** it holds while its input is on and lets go when it is off. Holding costs energy.

Possible uses nobody has to program: holding prey, riding along, anchoring in the current.

## Open questions

1. **Can an eye tell its own kind from others?** Suggestion: not at first.
2. **What can grab cells hold besides creatures?** Food exists already. Rocks or the sea floor would be new.

## Decided

- Default behaviour is set in the DNA, once per type of cell.
- Dividing makes a complete second body, and both share the energy. Really splitting the body
  is possible now that lost cells can grow back, and can be looked at again.
- The whole creature shares one reserve.
