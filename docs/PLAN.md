# Plan

Ideas for what comes next. [MECHANICS.md](MECHANICS.md) describes what exists today; when something here
is built, it moves there.

Every item has to fit the core rules in [CLAUDE.md](../CLAUDE.md): fast with many creatures, behaviour
emerges instead of being scripted, and energy never appears from nowhere.

**Suggestion** marks additions that are not decided.

What could make the simulation faster on the processor is planned in [SPEED.md](SPEED.md), what the graphics card
could do in [GPU.md](GPU.md).

## Overview

| Step | What | Needs |
|---|---|---|
| 1 | DNA as a code | **built** |
| 2 | Reproduction by division | **built** |
| 3 | Shell and fat cells | **built** |
| 4 | Damage per cell, spikes | **built** |
| 5 | Wear instead of an age timer, repair and regrowth | **built** |
| 6 | Connections between cells, neurons | **built** |
| 7 | Vision | **built** |
| 8 | Grab cells | **built** |

All steps are built. What comes next is not decided yet.

## 1 and 2. DNA and division

Built, see *DNA* and *Life cycle* in [MECHANICS.md](MECHANICS.md).

## 3 and 4. Shell, fat and spike cells, damage

Built, see *Cells* and *Damage* in [MECHANICS.md](MECHANICS.md).

## 5. Wear and repair

Built, see *Pace and ageing* in [MECHANICS.md](MECHANICS.md).

## 6. Connections between cells

Built, see *Connections* in [MECHANICS.md](MECHANICS.md). A spike reports how hard it presses, a fat cell how full the
reserve is, and a Pain neuron how damaged the body is.

## 7. Vision

Built, see *Vision* in [MECHANICS.md](MECHANICS.md). Eyes tell how alike the creature they see is, by the inherited Mark.
Possible later: bodies that block the view.

## Heat, flow and floating

Built, see *Cells*, *Sensing the flow* and *Floating* in [MECHANICS.md](MECHANICS.md): chemo cells live on warm water, vanes sense
the flow, bladders make a body sink or rise. **Suggestion**: a filter cell that takes energy from the water in proportion to how fast
it flows past, so that holding on in a current pays.

## Stone

Built, see *Stone* in [MECHANICS.md](MECHANICS.md). Possible later: stone that casts shade like cells do (see *Light*), stone that hides things from eyes, and saving maps.

## 8. Grab cells

Built, see *Holding* in [MECHANICS.md](MECHANICS.md). For things to hold on to, see *Stone*.

## Decided

- Default behaviour is set in the DNA, once per type of cell.
- Dividing makes a complete second body, and both share the energy. Really splitting the body
  is possible now that lost cells can grow back, and can be looked at again.
- The whole creature shares one reserve.
