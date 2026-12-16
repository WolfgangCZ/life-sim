# Life Sim

An artificial life simulation in C with [raylib](https://www.raylib.com/) and raygui, inspired by
[The Life Engine](https://thelifeengine.net/).

Creatures are built from square cells, and each type of cell does one thing: leaves take energy
from the water where there is light, mouths eat the remains of the dead or bite the living, thrusters push, neurons combine signals, spikes break
the cells of others, eyes see food or creatures, eyespots sense where the light is, grab cells hold on to things. Bodies move freely with real
physics in a slice of an ocean, with light from above and currents rising from vents in the floor, or in flat water seen from above with one or more lights. Stone and currents can be painted into both. Nothing defines what a plant or a scavenger is. There are only
rules, mutation, and a fixed amount of energy to live on.

How it all works: [docs/MECHANICS.md](docs/MECHANICS.md)

## Build (Windows)

You need CMake, Git, and either Visual Studio with C++ tools or a 64-bit GCC
([MSYS2](https://www.msys2.org/) or [w64devkit](https://github.com/skeeto/w64devkit)).
The first build downloads raylib and raygui.

```
build.bat          uses Visual Studio if installed, otherwise GCC
build.bat gcc      forces GCC
```

Then run `bin\life_sim.exe`.

## Controls

| | |
|---|---|
| Space | Pause |
| T | Turbo: run as fast as possible |
| R | New world: its size, and whether it is an ocean or flat |
| M | Mechanics: change all costs, rates and forces while it runs |
| S | Statistics: numbers of cells, sizes, connections, the most common bodies (click a bar to see only bodies with it, click a body to visit one) |
| L | Lineages: which families of creatures dominate, how long they last, and how that changed over time |
| G | Proving grounds: small worlds that show and check one mechanic each |
| F | Fit the world to the window |
| B, E, C | Map editor: paint stone, erase it, draw currents; again or Escape to stop |
| Wheel, right-drag | Zoom, pan |
| Click a creature | Inspect it, its parts, what its eyes see, its network and how it evolved. It stays open after its death; Escape closes the inspector |
| Drag the yellow dot, or a vent | Change how deep the light reaches (in a flat world: move a light), move the vent |
| Click a number | Type an exact value |
