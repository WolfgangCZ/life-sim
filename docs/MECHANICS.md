# Mechanics

What the simulation does right now. The numbers are constants at the top of `src/sim.c`;
those marked *slider* can be changed while it runs.

We only write rules. Plants, scavengers and hunters are not defined anywhere: if they
appear, it is because the rules made that way of living work.

## World

The world is a vertical slice of an ocean, with the surface at the top and the floor at the bottom.
Both are solid. Left and right are connected: whatever leaves on one side enters on the other, and
creatures touch, eat and give birth across that edge as anywhere else.

Width (64 to 1920), height (64 to 1200) and the number of random creatures at the start are chosen
in the *New world* window that Restart opens. Sizes are rounded down to a multiple of 4.

## Energy

There is one currency, energy, and the total never changes, not even by rounding. It is only in one of
three places:

```
            leaf takes                    death
  WATER  ----------------> CREATURES ----------------> FOOD
    ^                       |     ^                     | |
    |   upkeep              |     |     mouth eats      | |
    +-----------------------+     +---------------------+ |
    |                        rotting                      |
    +-----------------------------------------------------+
```

- **Water** holds dissolved energy in tiles of 4 x 4 units, each starting with 32. The flow carries it
  along, and it also spreads slowly from rich tiles to poorer neighbours.
- **Creatures** hold energy in two forms: 4 locked in each cell, plus a free reserve
  of up to 10 per cell.
- **Food** is what dead creatures leave behind. It loses half its energy to the water every
  120 s, and pieces below 0.3 dissolve completely.

Random creatures (at the start or from the button) are also paid for from the water. If it is too poor
at that spot, the creature does not appear.

The total depends only on the size of the world: 2 energy per square unit, or 512,000 for the
default 640 x 400.

## Light

Light comes from above. It is strongest at the surface (*slider: Light*, 1.5 at the start) and fades
evenly to nothing at a certain depth (*slider: Light depth*, 220 at the start, or drag the yellow dot):

    light = strength x (1 - y / depth)

Light adds no energy to the world. It only sets how fast leaves can draw energy from the water. Below
that depth leaves do not work at all, so creatures there live on their reserve or on food.

## Water flow

Three vents on the floor drive water upwards, up to 4 units per second (*slider: Flow*). It rises in
swaying plumes, spreads out below the surface, sinks slowly everywhere else and returns along the
floor. Vents can be dragged sideways.

- The flow pulls creatures and food along. Thrusters push against it.
- It carries dissolved energy, and so brings energy from the dark up into the light.
- Water never piles up or runs out anywhere.

The bubbles and drifting specks in the window only show the flow; they have no effect.

## Cells

A creature is 1 to 32 connected square cells. All cells have mass 1 and cost 4 to build.

| Cell | Rule | Upkeep per second |
|---|---|---|
| **Leaf** (green) | Takes 1.2 % of the energy in the water tile around it per second, multiplied by the light there. Gets nothing in the dark | 0.06 |
| **Mouth** (orange) | Eats food it touches. If several mouths touch the same piece, the closest gets it | 0.06 |
| **Thruster** (blue) | Always pushes the body in the direction it faces | 0.15 |

Upkeep is scaled by the *Upkeep slider*. Energy spent on it dissolves in the water around the creature.

Consequences nobody programmed:

- Crowded leaves drain their tile and starve each other, which limits plant growth.
- A thruster away from the centre of mass makes the body spin.
- A mouth behind other cells gets nothing: the body pushes the food away first.

## Life cycle

1. **Egg.** Each creature carries one egg, a copy of its own body. With a 25 % chance
   (*slider: Mutation*) the copy has one change: a cell added, removed or replaced.
2. **Birth.** It happens when the parent can pay for the child's cells (4 each), the child's starting
   reserve (2 per cell), and still keep 1 per own cell. The child needs free space next to the
   parent; otherwise the parent waits.
3. **Death.** It comes from running out of energy or from old age (about 60 s + 8 s per cell, ±20 %).
   Every cell becomes a piece of food, and the remaining reserve is shared among the pieces.

## Physics

- Every creature is a rigid body. Mass, centre of mass and inertia come from its cells.
- Creatures move only through forces: thrusters, contacts, the flow of the water and small random nudges.
- The water is thick: without thrust, everything soon drifts at the speed of the water around it.
- Cells of different creatures collide as discs of diameter 1, with a spring, damping and friction.
- Food is solid too, with diameter 0.6 and a quarter of a cell's mass. Any cell can push it, and the
  creature feels it in return. Newborns need a spot free of food.
- One step is 1/30 s.

## Shortcuts

Places where one simple rule stands in for something more complex in nature:

- Light brings no energy of its own; it only sets how fast leaves take it from the water.
- Nothing casts a shadow.
- Nothing sinks or floats by itself; there is no gravity.
- Creatures do not disturb the flow.
- Eating is instant and has no losses.
- Pieces of food do not collide with each other.
- Old age is a fixed timer, not accumulated damage.
- Offspring appear fully grown.
- Thrusters cannot be switched off, and creatures sense nothing.
- Energy returns from use instead of being lost as heat.

## Not there yet

Living creatures cannot be eaten or hurt, so there are no predators.
