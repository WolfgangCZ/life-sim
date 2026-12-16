# Life Sim

An artificial life simulation in C with [raylib](https://www.raylib.com/) and raygui, inspired by
[The Life Engine](https://thelifeengine.net/).

Creatures are built from square cells, and each type of cell does one thing: leaves take energy
from the ground, mouths eat the remains of the dead, thrusters push. Bodies move freely with real
physics in a world without edges. Nothing defines what a plant or a scavenger is. There are only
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
| R | New world |
| F | Fit the world to the window |
| Wheel, right-drag | Zoom, pan |
| Click a creature | Inspect it and its parts; Escape closes the inspector |
| Click a number | Type an exact value |
