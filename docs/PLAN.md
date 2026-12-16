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
| 3 | Shell and fat cells | nothing |
| 4 | Damage per cell, spikes | 3 to be interesting |
| 5 | Wear instead of an age timer, repair and regrowth | 4 |
| 6 | Connections between cells, neurons | nothing; the biggest step |
| 7 | Vision | 6, otherwise nothing can react to it |
| 8 | Grab cells | 6 to let go again |

The order is a suggestion. Steps 3 to 5 and steps 6 to 7 are independent, so they can be swapped.

## 1 and 2. DNA and division

Built, see *DNA* and *Life cycle* in [MECHANICS.md](MECHANICS.md).

## 3. Shell and fat cells

- **Shell:** does nothing, costs little energy, is tough and heavy. Its price is the weight, which makes
  the creature slower.
- **Fat:** stores extra energy. A creature with fat survives longer without food, but has to carry it.

Shell toughness only matters once there is damage (step 4).

## 4. Damage per cell

- Each cell has its own health. An attack hurts only the cell it hits.
- A destroyed cell is gone from the body. The creature lives on without it and its function.
- **Spike:** a cell that damages cells of other creatures it touches.

**Suggestions**
- A destroyed cell becomes food, so its energy stays in the world and attacking pays off for mouths.
- When losing a cell cuts the body in two, the smaller part dies and becomes food.
- Damage depends on how hard the spike hits, so speed and weight matter.

**Technical note:** today all cells of a creature are fixed from birth. Here the living body has to become
separate from its genome, and mass, balance and collisions must be updated when a cell is lost.

## 5. Wear and repair

**Wear replaces the age timer.**
- Cells slowly take damage from the environment, on top of damage from attacks.
- DNA damage also builds up over time and makes cells work worse and worse, as in real ageing.
- A creature dies because its body stops working, not because a timer runs out.

**Repair is a trade-off set in the DNA.**

| | Costs | Gives |
|---|---|---|
| Self-repair | energy | damaged cells heal |
| DNA repair | energy | slower ageing, longer life |
| Regrowth | a lot of energy | destroyed cells grow back |
| None of them | nothing | more energy for offspring, but a short life |

Both ways of living should be possible: live long and spend on upkeep, or live fast and have many children.

**Suggestion:** start with three DNA values, one for each kind of repair, each from 0 (off) to 1. All energy
spent on repair dissolves in the water, like upkeep does.

## 6. Connections between cells

The biggest step. Behaviour should grow out of how cells are wired together, like a small neural network
spread over the body.

- A cell can have inputs and outputs. Connections lead from an output of one cell to an input of another.
- Signals show how strongly something happens. They can also be negative, so a signal can hold something
  back: from -1 to 1.
- A cell can have several connections. When more than one ends in the same input, each has a weight, and
  their sizes add up to 1. Weights can be negative too.
- Any two cells can be connected, not only neighbours.
- What a cell takes as input, what it puts out, and what a negative value means to it is decided for each
  type of cell separately.
- A cell that nothing is connected to follows a default behaviour. The DNA sets it once per type of cell, as
  a trait. The first one exists: how hard thrusters push.
- Connections are part of the DNA: they are inherited and mutate.

| Cell | Input | Output |
|---|---|---|
| Thruster | how hard to push | how hard it is pushing |
| Eye | none | what it senses (step 7) |
| Neuron | any signals | the result of its function |

**Example:** an eye sees food, its output fires, the connected thruster starts pushing.

**Neuron:** a cell in the middle that combines signals with one function, such as ReLU, cos, tan, add or
divide. The function is part of the DNA.

**Suggestions**
- A signal takes one step (1/30 s) per connection. Loops then just work, which gives creatures a simple
  memory, and the result does not depend on the order of the cells.
- Results are limited to -1 to 1 after each function, because tan and divide can give huge values.
- Each connection costs a little energy, so that useless wiring disappears.
- A thruster pays for how hard it pushes. Staying still then saves energy, which gives control a purpose.
- Later, other cells get inputs and outputs too: a mouth reports that it is eating, a spike that it hit
  something, a fat cell how full it is.
- The inspector shows the connections and their current values.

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
- Dividing makes a complete second body, and both share the energy. Really splitting the body needs regrowth
  (step 5) and can be looked at again then.
- The whole creature shares one reserve.
