# Mechanics

What the simulation does right now. The numbers given here are the normal ones.
Those marked *slider* can be changed while it runs under *World* in the map editor (key B), and nearly all others in the *Mechanics*
window (key M): what each type of cell costs, stores, weighs and withstands, and all rates and forces. They start
as set in `CELL_DEFS` and `sim_normal_params` in `src/sim.c`. How DNA is read and changed is fixed in `src/dna.c`.

Changing a number never creates or destroys energy. A cell gives back what it cost when it was built,
whatever it costs now. If creatures can suddenly store less than they have, the rest goes to the water.

We only write rules. Plants, scavengers and hunters are not defined anywhere: if they
appear, it is because the rules made that way of living work.

Each mechanic can be watched on its own: press G in the window for the *proving grounds*, small worlds in
which everything else is switched off.

## World

There are two kinds of world, chosen in the *New world* window (*New simulation* in the main menu, or key R):

| | Ocean | Flat |
|---|---|---|
| Seen | from the side | from above |
| Light | comes from the surface | one light in the middle, which can be dragged elsewhere. There can be up to 16, see *Map editor* |
| Bodies and food that are heavier than water | sink, and lighter ones rise | stay where they are |
| Water | rises from vents on the floor, three at the start | is still; *Flow* makes it turn around the light. A wild world has random currents |
| Top and bottom | surface and floor | walls, or connected like the sides |
| The map of stone | hills on the floor and ledges in the light | two broken rings around the light, rocks in the corners |
| Wild stone | none | random rocks and islands, different in each new world |
| Heat | above the vents | none at the start, but the map and the scenarios bring warm places (heat spots), and so does a wild world |
| Bladder cells | work | locked out at the start, because nothing sinks there (see *Locks*) |
| Scenarios | none | six ready-made worlds with their own stone, lights, currents and heat spots, see below |

That is all that differs, and it can be changed afterwards. Everything below describes the ocean; where a flat world is different, it
says so. Choosing the other kind sets light depth, flow, heat and sinking to what is normal there, and locks bladder cells out in a flat
world or lets them in again in the ocean; all other numbers stay as they are.

Left and right are connected: whatever leaves on one side enters on the other, and
creatures touch, eat and divide across that edge as anywhere else. Top and bottom are solid, unless a flat world has
*The top and the bottom meet* ticked, in the New world window or the map editor. Then they are connected in the same way:
creatures swim, touch, see and shade across that edge, light shines across it, and drawn currents and whirls flow on
through it. The world is then a torus with no edge anywhere, and the window shows copies of it above and below. An ocean
always keeps its surface and floor.

Width (64 to 1920), height (64 to 1200) and the number of random creatures at the start are chosen
in the same window. Sizes are rounded down to a multiple of 4.

## Scenarios

Ready-made flat worlds, which fit into any size. They only place stone, lights, currents and heat spots; all rules are the same. Everything can be
changed afterwards with the *Map editor*. Heat spots are mostly in the dark, so that warmth and light are two different ways to live.

| Scenario | What is there | What it asks |
|---|---|---|
| **Seas** | six seas with lights of different strength, walls between them with one narrow door each. Two dim seas have a warm spring | Does each sea get its own kinds? Who conquers the others? |
| **River** | a fast river all around the world with islands, calm bright banks that slowly flow back. A warm place in the river beside an island, one on a dark bank | Hold on, swim, or let it carry you past light and dark? |
| **Oases** | seven small bright lights far apart, slow random currents in the dark between them, and three warm places in that dark | Who survives the way to the next one? |
| **Caves** | a bright hall with a current, dark tunnels to both sides, a faint light hidden in two of them. Warm where the current rises, and at the ends of two tunnels | Can anything live off what drifts in, or find the hidden lights? |
| **Whirls** | four slow whirlpools that turn opposite ways, each with a light in its eye. Warm around the rocks where they meet | Who stays in the eye, who gets thrown out? |
| **Maze** | corridors of a random maze, 2 to 6 lights and 1 to 3 warm places somewhere in it, different in each new world | Who finds the way from light to light? |

## Stone

Stone fills whole squares of 4 x 4 units. It is put there by hand, see *Map editor*, or comes with the world: the *New world* window offers no stone, a ready-made map, the scenarios above, or the stone that is there now. A flat world can also be wild:
random rocks cover 15 % of it, fewer near the lights, and the water has random currents, see *Water flow*.

- It is solid for creatures and food, which can rest on it. Grab cells hold on to it.
- The water flows around it, never through it. Where it leaves only a narrow gap, the water there is fast.
- It holds no energy. New stone dissolves the creatures and food it covers, and their energy, with that of the water there, spreads
  evenly over the rest of the water. At least a quarter of the world stays water.
- Children are never born inside it.
- It blocks neither light nor the view of eyes.

## Map editor

*Edit map* in the panel (or key B) opens the tools that change the world while it runs or is paused. Each tool places one kind of
thing. Everything placed is shown on the map with an icon and handles while the editor is open: a lamp, an arrow for a current, a
ring with arrowheads for a whirl, a flame in a circle for a heat spot, crumbs in a circle for a food spring, a mark on the floor for a vent. A click on a handle, with any
tool, picks that thing, and the editor then shows all its settings and *Remove*. Delete removes the picked one, Escape lets it go.

| Tool | What it does |
|---|---|
| **Select** | only picks and moves what is there |
| **Stone**, **Erase** (B, E) | draw stone and take it away, as wide as *Brush size* |
| **Light** | flat world: a click adds a light, like the picked one if there is one. Settings: shape, *Strength*, *Reach*, *Length* or *Radius*, *Width*, *Angle*, and *Circle* and *Round* to make it move, see *Light* |
| **Current** (C) | drag from where the water should start to flow to where it goes; a click makes a short one. Settings: *Speed*, *Width*, *Swing*, *Reverse* |
| **Whirl** | a click makes the water turn around that place, dragging sets how far. Settings: *Speed*, *Radius*, *Swing*, which way |
| **Heat** | a click warms the water around a place, dragging sets how far. Settings: *Strength*, *Radius*, see *Heat* |
| **Food** | a click makes food form by itself around a place, dragging sets how far. Settings: *Per minute*, *Energy each*, *Radius*, see *Energy* |
| **Vent** | ocean only: a click adds a vent on the floor below (up to 8). Setting: *Strength*, see *Water flow* |
| **World** | what belongs to the whole world: the sliders *Light*, *Light depth* or *Light reach*, *Day*, *Flow*, *Heat reaches*, *Heat helps*, in a flat world the background water and whether the top and the bottom meet, and the buttons below |

- Handles: a current has one at each end and one in the middle that moves all of it; a whirl, a heat spot and a food spring one in the
  middle and one on the rim for the size. In the ocean the depth of the light has one in the middle of its line. Outside the editor only
  lights, vents and the light depth can be dragged.
- While a current, a whirl, a vent or the *World* tool is chosen, lines show how the water flows: from their faint to their bright
  end, longer where it is faster.
- Each light of a flat world has its own strength and reach. They multiply the sliders *Light* and *Light reach*, so those still
  change all lights at once. *Random lights* replaces them by 2 to 6 others: half of them spots, a quarter bars and a quarter rings.
  The last light and the last vent cannot be removed, but their strength can be 0.
- *Random rocks* replaces all stone. *Random vents* (ocean) puts 2 to 5 vents of random strength (0.5 to 1.1) at random places.
  *Remove stone*, *Remove streams* and *Remove heat* take away all of each. *Still water* removes all currents and whirls and sets
  *Flow* to 0. *Remove springs* removes all food springs.
- In a flat world, *The top and the bottom meet* connects them at once, see *World*. Creatures that lie across the old wall are
  then simply on both sides of the edge.
- A new world keeps stone, currents, whirls, heat spots and food springs if *Keep* is chosen.

## Energy

There is one currency, energy, and the total never changes, not even by rounding. It is only in one of
three places:

```
            leaf takes                    death
  WATER  ----------------> CREATURES ----------------> FOOD
    ^                       |     ^                     | |
    |   upkeep and the like |     |     mouth eats      | |
    +-----------------------+     +---------------------+ |
    |                        rotting                      |
    +-----------------------------------------------------+
```

- **Water** holds dissolved energy in tiles of 4 x 4 units, each starting with 32. The flow carries it
  along, and it also spreads slowly from rich tiles to poorer neighbours.
- **Creatures** hold energy in three forms: what their cells cost to build (4 for most), a free reserve,
  and undigested food in their mouths.
- **Food** is what dead creatures leave behind, and what food springs make. It loses half its energy to the water every
  300 s (*setting: Food lasts*), and pieces below 0.3 dissolve completely.

**Food springs** (up to 16, placed with the map editor) turn energy of the water into food. In each, pieces form at
random spots inside its circle, on average *Per minute* of them, each holding *Energy each* (at least 0.3). The 3 x 3 water
tiles around the spot pay for a piece, so where they hold less than that, or where there is stone, none forms there. The
pieces float, neither sinking nor rising, and rot like any other food. There are none unless they are placed.

Random creatures (at the start or from the button) are also paid for from the water. If it is too poor
at that spot, the creature does not appear.

The total depends only on the size of the world: 2 energy per square unit, or 512,000 for the
default 640 x 400.

## Light

Light comes from above. It is strongest at the surface (*slider: Light*, 1.5 at the start) and fades
evenly to nothing at a certain depth (*slider: Light depth*, 220 at the start, or drag the yellow dot):

    light = strength x (1 - y / depth)

In a flat world it fades in the same way with the distance from the light, in all directions (*slider: Light reach*, 250 at the start).
Where the light of several overlaps, it adds up. A light has one of four shapes, all with the same fading:

| Shape | Where it is brightest | Distance that the light fades with |
|---|---|---|
| **Spot** | at one point | from that point |
| **Bar** | along a line (*Length*, *Angle* in the map editor) | from the nearest point of the line, so it is a long bright stripe with round ends |
| **Ring** | along a circle (*Radius*) | from the circle, so the middle is dark when the radius is larger than the reach |
| **Box** | everywhere inside a rectangle (*Length*, *Width*, *Angle*) | from its edge, so it is evenly bright inside and fades outside |

Eyespots sense the light as coming from the nearest point of the shape. A bar or a ring casts shade as if it were a row of
spots along it, at most 16 units apart (no more than 24), so a cell between two of them shades in two directions; a box
as if it were a grid of them.

**Moving lights.** A light of a flat world can go round in a circle (*Circle*, its radius, 0 normally) once in *Round*
seconds, the other way round when that is below 0. Its handle stays in the middle of the circle. Everything follows it: the
light, the shade, where eyespots see it and the heat around it.

**Day and night.** With *Day* above 0 (0 normally) all light, in the ocean and in a flat world, rises and falls together:
full at the start, gone after half of *Day* seconds, full again after all of it (light x (1 + cos(2 pi t / day)) / 2). So on
average leaves get half as much, and at night they get nothing.

**Shade.** Every cell takes some of the light that passes it, so whatever lies behind cells gets less: below them in the
ocean, farther from the lamp in a flat world, where every lamp casts its own shade. A layer of cells one cell thick takes
a fifth of the light (*setting: Light taken*) and passes the rest on to the next. So more layers take more, but the light
never ends at one cell.

A shadow does not reach forever either. Light from the sides fills it in again: 16 units behind the cells half of it is
gone (*setting: Shade reach*), after 32 units three quarters. So right behind a layer of cells there is 80 % of the
light, 16 units behind it 90 %, and far behind it nearly all. Without this, the few creatures that sit right at a lamp
would darken a whole flat world.

Leaves take up less in the shade, and eyespots see less. It makes no difference whose cells they are: a body shades its
own leaves as well. Food and stone cast no shade. It can be switched off (*setting: Shade*), and then light passes
through everything.

Shade is worked out twice a second, for squares of 2 x 2 units. The cells inside one square do not shade each other,
only what lies behind the square. A single cell covers half the width of its square, so it takes about a tenth.

Light adds no energy to the world. It only sets how fast leaves can draw energy from the water. Below
that depth leaves do not work at all, so creatures there live on their reserve or on food.

## Water flow

Vents on the floor drive water upwards, up to 4 units per second (*slider: Flow*) times the strength of each vent. At the start
there are three, of strength 1, 0.7 and 0.85; the *Vents* tool of the map editor adds, moves and removes them (up to 8) and sets their
strength (0 to 2). The water rises in swaying plumes, spreads out below the surface, sinks slowly everywhere else and returns along the
floor. Vents can also be dragged sideways by their handle below the floor.

- The flow pulls creatures and food along. Thrusters push against it.
- It carries dissolved energy, and so brings energy from the dark up into the light.
- Water never piles up or runs out anywhere.
- In a flat world there are no vents. The same slider, 0 at the start, makes the water turn around the first light, clockwise.
- A wild flat world has random currents instead: eddies of different sizes, turning either way, with streams between them. They drift and change
  within minutes. *Flow*, 4 at the start, sets how fast they are: about half of it on average in open water, less between rocks, more in narrow gaps.

**Currents and whirls** (up to 32 together) are placed with the map editor and come on top of all the water above. A current flows from its
start to its end at *Speed* units per second along its middle, slower towards its sides (*Width*), and the water flows back around it on both
sides. It may be longer than half the world and cross an edge. A whirl turns around its middle, fastest at 0.7 of its *Radius*. Where they
overlap, their speeds add up. With *Swing* above 0 one turns back and forth: full speed one way at the start, still after a quarter of
*Swing* seconds, full speed the other way after half of it. The water never piles up, and nothing flows through walls, the floor or the surface.
The river, caves and whirls scenarios are made of them, so they can be changed like any other.

**Heat.** The water above a vent is warm, shown as a reddish glow. It is hottest at the vent, follows the swaying plume and
fades evenly to nothing 80 units above the floor. Weaker vents are cooler. Heat is not energy and not part of the budget:
like light, it only decides how fast something happens: how fast chemo cells take energy from the water, and where new life arises. A flat
world has none at the start; the setting *Heat reaches* (in the Newcomers window, or under *World* in the map editor) warms the water around its lights.

**Heat spots** (up to 16) warm the water anywhere, in either kind of world: by their *Strength* (1 is as hot as right at a vent of strength 1) in the
middle, fading evenly to nothing at their *Radius*. They add to the heat of vents, lights and each other.

The bubbles and drifting specks in the window only show the flow; they have no effect.

What is left of a cell sinks as fast as a body made of that cell would, see *Physics*: the remains of a shell by 2 units
per second in still water, those of a mouth by 0.5, those of most other cells by only 0.1, and those of fat rise by 0.1.
So heavy remains drop to the floor and collect in piles, and the flow along the floor sweeps them towards the vents. Light
remains mostly go where the water goes: slowly down with it, along the floor and up again at a vent. Close to the floor the
water hardly rises. At a vent it lifts the remains of most cells from about 2 units above the floor, those of a mouth from
about 10 (8 at the strongest vent, 12 at the weakest), those of a shell only from 40 to 80. What rots on the floor
dissolves, and that energy rises with the water.

## Cells

A creature is 1 to 32 connected square cells. Unless noted, a cell weighs 1.1 (water would weigh 1), costs 4 to
build, and lets the creature store 15 more energy in its reserve.

| Cell | Rule | Upkeep per second |
|---|---|---|
| **Leaf** (green) | Takes 1.2 % of the energy in the water tile around it per second, multiplied by the light there. Gets nothing in the dark | 0.06 |
| **Mouth** (orange) | Eats food and creatures, see *Eating*. Holds up to 10 energy and digests 1 per second. Weighs 1.5 | 0.01, plus up to 0.5 while it bites. Digesting costs as well |
| **Thruster** (blue) | Pushes the body in the direction it faces, or is turned to, see *Connections*. How hard: what its input says, or the *Push* trait if nothing is connected | 0.06, plus up to 0.09 depending on how hard it pushes |
| **Neuron** (purple) | Combines its inputs with a function, see *Connections* | 0.03 |
| **Shell** (grey) | Withstands 5 times as much damage as most other cells. Weighs 3, costs 2 to build, stores nothing | 0.01 |
| **Fat** (pale yellow) | Stores 60 energy instead of 15. Weighs 0.9, so it floats | 0.03 |
| **Spike** (red) | Damages cells of other creatures it presses against, see *Damage*. Withstands 3 times as much damage as most cells | 0.06 |
| **Eye** (white) | Sees food or creatures, see *Vision* | 0.015, plus up to 0.03 depending on the area it covers |
| **Grab** (teal) | Holds what it touches, see *Holding* | 0.03, plus up to 0.05 depending on how firmly it holds |
| **Eyespot** (indigo) | Senses how bright it is and where the light comes from, see *Sensing light* | 0.01 |
| **Chemo** (rust) | Takes 1.2 % of the energy in the water tile around it per second (*setting: Heat uptake*), multiplied by the heat there, see *Heat*. Light does not matter, so it works in the dark; in cold water it gets nothing | 0.06 |
| **Vane** (pink) | Senses the water that flows past it, see *Sensing the flow* | 0.01 |
| **Bladder** (pale blue) | Makes the body heavier or lighter than water, see *Floating*. Weighs 1 | 0.01, plus up to 0.05 depending on how full or empty it is |

**Eating.** A mouth can eat **food** it finds and **prey**, which it bites off other creatures. How well it does with each is set in the
DNA: two percentages that always add up to 100. A mouth is either made for only one of them (100 and 0 %) or for both, with
20 to 80 % of each, such as 70 % of food and 30 % of prey. In random DNA all three are about equally likely. That is the share it can use of what it
eats. The rest dissolves in the water at once. At 0 % it leaves that kind alone. If several mouths touch the same piece of food,
the closest gets it.

A mouth bites whatever cell of another creature it touches, relatives included. One made only for prey does 0.5 damage per second
(*setting: Bite*), so a normal cell breaks after 2 s and a shell after 10 s. One made half for prey bites half as hard, and so on.
What was bitten off goes into the mouth with all it held, and what does not fit becomes food. In the window, the dark red
middle of a mouth is larger the more it is made for prey.

Biting at full strength costs 0.5 energy per second (*setting: Biting*), for as long as it touches someone. Its input can
make it bite less hard or not at all, or the *Bite* trait if nothing is connected. Half as hard costs half as much. A full mouth does not bite, and a worn one bites more weakly.

How much prey is worth follows from what it is made of: what its cells cost to build and the reserve they hold. A leaf brings 4
to 19 energy, fat up to 64, a shell only 2 for five times the biting.

**Digesting.** Food stays in the mouth until it is digested. Of every bit, 90 % goes to the creature's reserve
and 10 % is used up and dissolves in the water. A full mouth cannot eat, and digesting pauses while the
reserve is full. If the creature dies, the contents become part of the food its mouth turns into.

Upkeep is scaled by the setting *Upkeep*. Energy spent on it dissolves in the water around the creature.

Consequences nobody programmed:

- Crowded leaves drain their tile and starve each other, which limits plant growth. Chemo cells do the same around a warm place.
- A thruster away from the centre of mass makes the body spin.
- The sinking water above the floor slows to nothing, so it carries floating creatures down but never quite to the food.
  Mouths sink the rest of the way and can live there without light.
- Water that rises as fast as a body sinks keeps it at the same height. The plumes slow down towards the surface, so a body with some
  shell comes to rest at the depth that fits its weight.
- Weight makes a body slower to speed up and harder to push away, and lets it sink.
- A mouth behind other cells gets nothing: the body pushes the food away first.

## Connections

A connection carries the output of one cell to the input of another, anywhere in the body, or back to
itself. Signals are numbers from -1 to 1.

| Cell | Output | Input |
|---|---|---|
| **Leaf** | how bright it is: light / (1 + light), so 0 in the dark and 0.5 at light 1 | none |
| **Mouth** | how full it is: 1 when full, falling to 0 while it digests | how hard to bite; 0 or less does not bite |
| **Thruster** | two outputs: how hard it pushes, and how far it is turned | two inputs: how hard to push (negative pushes backwards), and how far to turn |
| **Neuron** | the result of its function | any signals |
| **Fat** | how full the reserve of the creature is, 0 to 1 | none |
| **Spike** | how hard it presses against other creatures: 1 from the force of one thruster on | none |
| **Eye** | four outputs, see *Vision* | none |
| **Eyespot** | two outputs, see *Sensing light* | none |
| **Vane** | two outputs, see *Sensing the flow* | none |
| **Chemo** | how warm it is: heat / (1 + heat), so 0 in cold water and 0.5 at heat 1 | none |
| **Bladder** | how full it is, -1 to 1 | how full to be: -1 empty, 1 full, see *Floating* |
| **Grab** | 1 while it touches a creature, food, the floor or the surface, otherwise 0 | how firmly to hold; 0 or less lets go |
| **Shell** | always 0 | none |

- Every connection has a weight, which can be negative. The sizes of all weights that lead into the same
  input add up to 1, so an input also stays between -1 and 1. A single connection always has weight 1 or -1.
- **Turning a thruster:** 0 is the direction set in the DNA, 0.5 a quarter turn clockwise of it, -0.5 a quarter turn the other way,
  -1 and 1 half a turn. It turns at once and costs nothing but the connection. With nothing connected to this input it stays as it is in the DNA.
  If only this input is connected, the *Push* trait says how hard it pushes.
- These are the same angles that eyes, eyespots and vanes report, so one connection points a thruster at food or light if both face the same way.
  With weight -1 it turns the opposite way. At the back of a body that swings the front towards what is seen, like an outboard motor.
- A signal takes one step (1/30 s) per connection. Loops are allowed and can act as memory or as a rhythm.
- A creature can have up to 32 connections. Each costs 0.01 energy per second.

| Neuron function | Result for input x |
|---|---|
| **Add** | x, the weighted sum |
| **ReLU** | x, but 0 if negative |
| **Cos** | cos(180° x). Without any input this is always 1 |
| **Tan** | tan(90° x), which makes weak signals stronger |
| **Divide** | the first input divided by all others together, or 0 if they add up to 0 |
| **Multiply** | the first input times all others together, so one can switch the other on or off. Times 4, which makes up for the weights of 0.5 |
| **Size** | x without its sign |
| **Switch** | 1 if x is above 0, otherwise 0 |
| **Memory** | moves slowly towards x: about two thirds of the way in 2 s |
| **Rhythm** | swings between -1 and 1 by itself, once in 2 s. x shifts it by up to half a swing |
| **Random** | a random number that changes every 2 s, times x. Without any input it is used as it is |
| **Pain** | how damaged the most damaged cell of the body is: 0 whole, 0.5 half broken, 1 about to break, times x. Without any input it is used as it is |

The 2 s are one setting for Memory, Rhythm and Random (*setting: Neuron time*). Results are limited to -1 to 1.

Pain reports damage from any cause: bites, spikes, wear and age. A sudden bite and slow ageing feel the same, but a Memory neuron
follows slowly, so the difference between Pain and a Memory of it is large only right after an injury.

## Vision

Each eye sees one kind of thing, set in the DNA: **food** or **other creatures**. It does not need light for that.

**View.** The DNA says where each eye faces, in four directions around the body like a thruster, and how wide it sees, in eight steps from 45 to 360 degrees.
Nothing blocks the view: an eye looks through its own body, through other creatures and through food.

**Range.** The *Sight* trait sets how large an area each eye of the creature covers. The width of the view does not change the
area, so a narrow view reaches farther:

    range = 12 x square root of (Sight x 360 / degrees of the view)

With Sight 0.5 that is 8.5 in all directions, or 24 with 45 degrees. An eye costs 0.03 x Sight energy per second on top
of its upkeep, so equal areas always cost the same.

**Outputs.** Each connection that starts at an eye carries one of four, chosen in its gene:

| Output | Value |
|---|---|
| **How much** | n / (n + 3) for n pieces of food or cells of creatures in view, so three give 0.5 |
| **Near** | how near the nearest one is: 1 = here, 0 = at the edge of the view or nothing there |
| **Angle** | where the nearest one is: 0 = straight ahead of the eye, 0.5 = a quarter turn clockwise of that, -0.5 = a quarter turn the other way, -1 and 1 = behind it |
| **Alike** | how alike the nearest creature is to the eye's own: 1 if their *Mark* traits are the same, falling evenly to 0 when they differ by 0.1 (*setting: Kin*) or more. Always 0 for an eye that sees food |

- A narrow view only gives small angles: with 90 degrees they stay between -0.25 and 0.25.
- If nothing is in view, all four are 0.
- Eyes look six times per second, and only if something is connected to them.
- Eyes never see their own body.

**Telling kin apart.** The *Mark* is an inherited trait that does nothing else. Like every trait it moves only a little from parent to
child, so close relatives have nearly the same, and with Kin at 0.1 four in five random strangers look not alike at all. Whether a
creature avoids, follows or bites those that look alike is up to its connections.

Seeing does nothing by itself. A creature reacts only if connections lead from the eye to its thrusters, to set how hard they push or where they point.

One creature can have several eyes that see different things, each with its own connections. They all cover the same area.

## Sensing light

An eyespot senses light where it is. It has no view, so other cells around it do not matter. It faces one of four directions, set in
the DNA and shown by its yellow spot. Each connection that starts at it carries one of two outputs, chosen in its gene:

| Output | Value |
|---|---|
| **Light** | how bright it is: light / (1 + light), the same as a leaf reports |
| **Light angle** | where the light comes from: 0 = from where it faces, 0.5 = a quarter turn clockwise of that, -0.5 = a quarter turn the other way, -1 or 1 = from behind |

- In the ocean the light comes from straight above, in a flat world from its lights: several pull like weights, the brighter it is from one, the more it counts.
- In the dark, both are 0.
- The angle is as clear in dim light as in bright light.
- Through a Cos neuron, the angle becomes 1 when facing the light, 0 sideways and -1 when facing away.

## Sensing the flow

A vane senses the water that flows past it: the speed of the water there minus its own, which includes the turning of the body. It
faces one of four directions, set in the DNA and shown by its dark spot. Each connection that starts at it carries one of two outputs:

| Output | Value |
|---|---|
| **Flow** | how fast the water flows past: speed / (1 + speed), so 0.5 at 1 unit per second |
| **Flow angle** | where the water comes from: 0 = from where it faces, 0.5 = a quarter turn clockwise of that, -0.5 = a quarter turn the other way, -1 or 1 = from behind |

- A body that drifts with the water feels nothing, however fast the current. One that swims, or holds on, feels the water coming.
- Without any flow, both are 0. Vanes work only if something is connected to them.

## Floating

A bladder makes the body sink or rise. Full, it weighs 1 more than water (*setting: Bladder*), as if one of the body's cells weighed 2;
empty, 1 less, as if it weighed 0. Its input says how full it is, from -1 (empty) to 1 (full), or, with nothing connected, one of four
levels set in the DNA: -1, -1/3, 1/3 or 1. In the window, the white middle of a bladder is larger the emptier it is.

- It changes only how fast the body sinks or rises, like the weight of a cell does, not how heavy it is to push or turn.
- Keeping it completely full or empty costs 0.05 energy per second (*setting: Floating*), half as full or empty half as much. That
  energy dissolves in the water, like all upkeep. The lift itself brings no energy: it only decides where the body goes.
- Where nothing sinks, in a flat world, it does nothing. That is why the type is locked out there at the start.

## Holding

A grab cell pulls on every cell of another creature and every piece of food it touches, and on the floor and the surface.

- At full strength it pulls with a force of 20. A thruster pushes with 12, so one is not enough to get away, but several
  can be. What is pulled harder than that comes loose.
- It also resists sliding along, but does not stop it completely. Holding on to the floor slows a drifting creature
  to a fraction of its speed.
- How firmly it holds comes from its input, or from the *Grip* trait if nothing is connected.
- If two grab cells hold each other, only the stronger one counts.
- It does not matter whether the other one wants it. A held creature can be carried, or pressed against a spike.

## Damage

- A spike damages the cell it presses against, by 0.1 per second for each unit of force. A thruster at full
  power pushes with 12, so it needs a bit under a second to break a normal cell. Ramming at speed does the
  same in an instant, and more weight behind it helps.
- A cell breaks after taking 1 damage, a spike after 3, a shell after 5. Damage heals with time, see *Pace and ageing*.
- A damaged cell works worse, slightly at first and badly at the end: half broken it still does 75 % of its work, at 90 %
  damage only 19 %. This is true for what leaves take, how fast mouths digest, how hard thrusters push and how strong signals
  are. Its upkeep stays the same.
- Spikes hurt any other creature, including relatives, but never their own body. Two spikes that meet damage
  each other.
- A broken cell leaves the body and becomes food, or goes into the mouth that bit it off. The food holds what the cell cost to build, its share of the
  creature's reserve, and, for a mouth, what was in it.
- If the body falls apart, the largest piece lives on, and the cells of the others become food too.
- Connections of lost cells are gone. A thruster that loses all its inputs goes back to its default push.
- The DNA is not affected: offspring are complete.

Hurting others with a spike costs no energy in itself. What costs is the spike and the pushing. It also brings nothing in
itself: someone still has to eat the pieces. Mouths that bite pay for it, and eat what they break.

## Pace and ageing

**Pace.** The trait *Pace* says how fast the body runs: from a fifth of the normal speed at 0 to five times at 1 (*setting: Pace*),
with 0.5 as normal.
It is at once the speed of its metabolism and of its ageing.

| | Slowest, 0.2 x | Normal | Fastest, 5 x |
|---|---|---|---|
| What leaves take up and mouths digest | a fifth | 1 | five times |
| Upkeep of the body | 1/25 | 1 | 25 times |
| Wear, healing and ageing | a fifth | 1 | five times |
| Age at which a cell alone grows old | about 670 s | about 130 s | about 27 s |

Upkeep grows with the square of the pace, because running fast is wasteful. So a fast body wins where there is plenty: it has
children sooner. Where there is little, it starves on what still feeds a slow one. What muscles, bites and grips use does not
depend on the pace. Nothing says who should be fast.

**Wear.** The water wears a cell through its open sides. A cell with nothing beside it takes 0.004 damage per second
(*setting: Wear*), at random moments more or less, and every side that is covered by a cell of its own body keeps a quarter
of that out. So its exposure is 100, 75, 50, 25 or 0 %: a cell alone takes all of it, each of two cells three quarters,
the corner of a block half, and a cell enclosed on all four sides none. Cells of other creatures and stone do not cover.

**Sunburn.** Light can burn as well (*setting: Sunburn*, 0 normally, so it does not). A cell then takes that much more wear
per second for each unit of light on it, after the shade, through its open sides just like the wear of the water. How much of
it a cell takes depends on its type (*Sunburn* in the table of cell types): leaves and eyespots carry pigment that soaks the
light up and take none, every other type all of it. So a cell surrounded by leaves is safe, one alone in the light is not, and in
the dark nothing burns. Like in shallow water before there was an ozone layer, bodies in bright light can keep their other cells
safe behind a coat of leaves or shells, or stay in the shade. Healing the burns costs energy the same way as healing the wear, and
that energy dissolves in the water.

On top of that every cell, covered or not, takes 0.00012 more for each second of the creature's age, because its DNA gets
damaged. So covered cells grow old as well, an enclosed one about a quarter later than a cell alone.

What the wear does to a cell depends on its toughness. A shell on the outside takes the same wear as any other cell
there, but it withstands five times as much and costs a tenth as much to heal, and it covers the cells behind it.

*Wear* says how rough the water is. Up to 0.02, which is what a cell heals, a young cell alone keeps up with it. Above that
it cannot, and breaks sooner or later, while cells with a covered side still can; above 0.027 those need two covered sides,
above 0.04 three, and above 0.08 only enclosed cells stay whole.

**Healing.** Every cell heals 0.02 damage per second, if it has any. Healing a cell completely costs half of what building it
does; this energy dissolves in the water. A creature that cannot pay does not heal.

So a body stays whole while it is young. When its wear has become faster than its healing, damage builds up more and more
quickly, and normal cells break about as long after that as it took to get there. There is no fixed lifespan: a creature dies
when its last cell breaks, or when the worn ones no longer gain enough energy.

**Regrowth.** The trait *Regrow* says how much of its reserve a creature spends on growing back a lost cell: at 1 up to all of it,
at 0.5 up to half. It costs building the cell, which goes into it, and 1 for growing it (*setting: Birth*), which dissolves in the water.
One cell can grow back per second, where the DNA wants it, if that spot touches the body and is free. Its connections return with it.
What is left of the lost cell lies in that spot at first. Until it has drifted away, been eaten or rotted, the spot is not free.

## DNA

A creature inherits two things: a string of up to 1024 bits, which describes its cells and connections, and a value for
each of the twelve traits below, which are kept beside the string. Both are read once, at birth. After that the living
body is what counts: it can lose cells and grow them back, but it never reads its DNA again except to see which lost cell
to grow back.

### How the string is read

The string is read from its first bit to its last, like a tape. Reading looks for the **marker** `1000`. Wherever it
finds one, a gene begins right behind it: reading takes the gene's bits, builds what they say, and goes on looking for
the next marker behind the gene. Bits that are not part of a marker or a gene are skipped. A gene that the end of the
string cuts off builds nothing. So there is no wrong DNA: any string of bits can be read, at worst into a body with no
cells (such a creature is never born).

Each gene is a row of **fields**, each a whole number of a few bits. A number is written with its lowest bit first. The
two bits right after the marker say what kind of gene it is: the value 1 means a connection, the other three a cell. So
three of four random genes are cells.

**A cell gene**, 35 bits with the marker:

| Field | Bits | Read as |
|---|---|---|
| marker | 4 | `1000` |
| kind | 2 | 0, 2 or 3: a cell |
| back | 3 | the cell it is attached to: 0 = the cell built just before it, 7 = eight cells back. The first cell is attached to nothing |
| side | 2 | on which side of that cell: right, below, left, above (as the body sees it) |
| type | 7 | 0 to 127, divided by 13, the rest is the type: 0 leaf, 1 mouth, 2 thruster, 3 neuron, 4 shell, 5 fat, 6 spike, 7 eye, 8 grab, 9 eyespot, 10 chemo, 11 vane, 12 bladder |
| setting | 7 | the same way, divided by what the type has: a thruster, eyespot or vane 4 directions, a bladder 4 levels, a neuron 12 functions, a mouth 32 diets, an eye 64 settings (what it sees, where it faces, how wide). Other cells ignore it |
| link | 2 | 0 or 1: no connection. 2: a connection from the cell it is attached to into the new cell, 3: the other way |
| weight | 5 | of that connection: 0 to 31 becomes -31 to 31 in steps of 2, never 0 |
| output | 2 | which output it carries, if the first cell has several: main, nearness, angle, alike |
| input | 1 | which input it leads to, if the second cell is a thruster: strength or turn |

The fields are wider than they need to be (7 bits for 13 types), so that every type and setting is about equally likely
whatever a mutation turns the bits into.

**A connection gene**, 24 bits with the marker:

| Field | Bits | Read as |
|---|---|---|
| marker, kind | 4 + 2 | `1000`, then 1 |
| from, to | 5 + 5 | the two cells, counted back from the latest cell built so far: 0 is that cell, 1 the one before it, and so on, around again if the body has fewer |
| weight, output, input | 5 + 2 + 1 | as in a cell gene |

**Placing a cell.** A new cell goes to the chosen side of the cell it is attached to. If that place is taken, it slides on in
the same direction to the first free place. So a body is always in one piece, and no two cells overlap. Cells beyond the 32nd,
and cells more than 7 places from the first one, are skipped. The string has room for 29 cell genes.

**Connections.** A connection must end at a cell with an input (thruster, neuron, grab, mouth, bladder). If the end of the link in a cell
gene has none, the connection runs the other way, and if neither cell has one, there is none. A connection gene that ends at a cell
without an input is skipped. Half of all cell genes bring a connection, so a new cell is often part of the network at once, and a
copied gene brings its connection with it. After reading, the weights of all connections into the same input are scaled so that
their sizes add up to 1.

**An example.** Below, `....` stands for any bits that contain no marker. This string builds a leaf with a thruster on its right,
which the leaf drives:

    ....  1000 00 000 00 0000000 0000000 00 00000 00 0  ....  1000 00 000 00 0100000 0000000 01 11111 00 0  ....
          marker, cell, leaf, setting 0, no link            marker, cell, back 0, right, type 2 = thruster,
                                                            setting 0, link 2 = from the leaf, weight 31, main output and input

The thruster's type field `0100000` is the number 2, written lowest bit first. Its link `01` is 2: a connection from the cell it is
attached to (the leaf) into the thruster, with the largest weight. In light, the leaf's output drives the thruster.

### What changes do to it

A mutation changes the string without knowing what the bits mean (see *Mutation* below). What happens depends on where it hits:

- **A flipped bit in a field** changes one thing: the type or setting of a cell, where it sits, whether it brings a connection, or a weight.
- **A flipped bit in a marker** removes that gene. The bits behind it are then read from the next marker on, which may lie in what
  was skipped before. A flip elsewhere can just as well create a new marker, and so a new gene out of bits that did nothing so far.
- **A lost piece** removes genes, or parts of them. A cut gene is read together with the bits that now follow it.
- **A gained piece** is random, or a copy of another part of the string. Because a cell attaches to the cells just before it and a
  connection gene counts back from the latest cell, a copied piece of genes builds a copy of that part of the body with its wiring:
  a second arm, a second eye with its thruster.
- **Order matters.** A gene that moves earlier or later changes which cells come before it, and so where later cells attach.

So most changes do little or nothing, some change one cell, and a few rebuild much of the body. Stretches without markers are
spare material: they do nothing until a change turns part of them into a gene.

### Traits

Every creature has all of these traits, each from 0 to 1. At the start they are random. The Mechanics window can lock any of them
to a value that everyone born from then on has. Once it is unlocked, they inherit and change it again.

| Trait | Meaning |
|---|---|
| **Divide at** | when to divide: 0 as soon as the reserve can pay for the child, 1 only when it is full |
| **Push** | how hard thrusters push that nothing is connected to |
| **Pace** | how fast the body runs and ages, see *Pace and ageing*; 0.5 is normal |
| **Regrow** | how much it spends on growing back lost cells, see *Pace and ageing* |
| **Sight** | how large an area each eye covers, see *Vision* |
| **Grip** | how firmly grab cells hold that nothing is connected to |
| **Bite** | how hard mouths bite that nothing is connected to |
| **Child side** | to which side of the body a child leaves, see *Division*: a full turn clockwise, 0 = right |
| **Mutates** | how many of its children are changed: none at 0, all at 1 |
| **Impact** | how much those are changed: 10 times this value, at least 1 |
| **Mark** | nothing by itself; eyes compare it, see *Telling kin apart* |
| **Child share** | how much of the reserve left after paying for a child the child gets, see *Division*; 0.5 shares equally |

**Mutation.** How often and how much a creature's children change could itself be inherited. But most changes do harm, so creatures may
evolve to stop changing at all. Therefore both are locked at the start, and with the setting *Mut. chance* at 0.1 one child in ten is changed
(*Mutates* 1), 1.5 times on average (*Impact* 0.15). Many small changes led to more kinds of bodies and larger ones than few big changes. The settings *Mut. chance* and *Mut. impact* multiply
both; at chance 0 nothing ever changes. Children that are not changed are exact copies. The impact says:

- how many changes there are: from 1 to nearly twice the impact, so as many as the impact on average
- how far a trait moves: at most by 0.1 times the impact, mostly less

Each change is one of four kinds, equally likely: a bit of the string flips, a piece of up to 64 bits is lost, such a piece is gained, or
one of the traits moves. A gained piece is either random or copied from elsewhere in the string. Nothing looks at what the bits mean.

Because cells attach to the ones just before them, a copied piece of DNA can repeat a whole part of the body,
including its connections.

**Locks.** Besides the traits, the Mechanics window can lock two parts of the genetics, for experiments:

- **Cell types.** A tick beside a type locks it out. Its genes then build nothing in creatures that are born, arise or are placed from
  then on, and lost cells of that type do not grow back. The genes are read like any other, so the cells after them attach as if they
  were not there, and they stay in the string: once the type is unlocked, the next children build it again. Creatures that are alive
  keep their cells. In a flat world bladders are locked out at the start.
- **Body.** Ticked, children get the string of their parent unchanged, so the same cells and connections. Every change then moves a
  trait instead, as often and as far as before, but only the traits that are not locked themselves.

Random creatures start with 128 to 384 random bits, which is mostly 2 to 7 cells. About two thirds of them
have at least one connection. All types of cells are about equally likely.

## Life cycle

**New life.** Small random creatures, the newcomers, arise by themselves anywhere. All that decides about them is in the
*Newcomers* window, which the button of that name in the Mechanics window opens on top of it. They can be switched off there
(*They arise by themselves*). The chance of a place is proportional to the energy dissolved in
its water: on average 0.03 per minute for every 1000 energy (*How often*). So the more energy is bound in creatures and food, the fewer.
Heat multiplies the chance: at a vent it is 100 times higher (*Heat helps*, *Heat reaches*). If all energy of the default world were in the water, about 15 per minute
would arise all over it and about as many again near the vents, in the dark, from where the rising water carries them up.

None arise while the world has as many creatures as the limit or more (*Stop at*, 0 = no limit, which is normal). With a
limit of 100, newcomers only start life: once there are 100 creatures, everything else comes from division, and only if the
population falls below 100 again do newcomers fill it up.

**Basic creatures.** With *They are basic creatures* ticked in the Newcomers window (not ticked normally), everything that arises
is the same creature built by hand instead of a random one: the newcomers, those of the random button, which is then called *+200 basic*, and those at the start of a new world.
It is a thruster, an eye and a mouth in a row. The mouth is made only for food. The eye sees food, looks ahead through the mouth
with a view of 90 degrees, and its angle turns the thruster the opposite way, so the mouth swings towards the nearest food in view.
Its *Push* is 0.5, its other traits are the usual ones. It is only a start: it costs, inherits and mutates like any other creature, and has no
leaf, so it lives on food alone. How often and where they arise is set as for random newcomers; size, connections and cell types do not matter then.

Each has 1 to 5 cells (*Smallest*, *Largest*), all numbers equally likely, and from none to as many connection genes as cells
(*Connections* multiplies that number), besides the connections that about half of its cells bring to the cell they grow from.
At *Connections* 0 it has none at all. Each cell is of one of the ticked types (*Their cells can be*, all at the start), each
as likely. This only decides what arises: children inherit and mutate as usual, so other types can appear in them later; to
keep a type out of every new body, lock it out in the Mechanics window instead. Everything else about them is
random, so most are useless, and now and then one works. The water around the spot pays for the cells and a half full reserve.
If it cannot, or something is in the way, nothing arises. A shell never arises alone, because it cannot hold any energy.

Neither the limit nor the choices create or destroy energy: they only decide whether and what the water pays for.

1. **Division.** A creature builds a second body on top of itself, from a mutated copy of its DNA.
   - The child starts half a cell to the side that the trait *Child side* says, which turns with the body. It is
     turned and moves like its parent. While the two overlap, each pair of touching cells pushes them gently apart
     (*setting: Dividing*), and they cannot hurt, eat or hold each other. Once they have separated, they are like any other two creatures.
   - The mutations of the next child are decided right after the last one. The child then stays the same until it
     is born, so a parent can save up for an expensive one.
   - It costs the building of its cells and 1 for dividing, whatever its size (*setting: Birth*). That 1 dissolves in the water.
   - The parent divides when its reserve reaches a level between that cost and full. *Divide at* says where.
   - The child then gets a share of what is left, as far as it can store it, and the parent keeps the rest. The trait *Child share*
     says how much: at 0.5 they share equally, at 0 the child starts with nothing, at 1 the parent keeps only what the child cannot hold.
   - Food and other creatures do not prevent a birth, they are pushed aside. Only stone does: then the parent tries again
     a third of a second later, when it may have moved or turned. At the surface or the floor, the child is moved inside.
   - A child is given up, and another one decided on, if it costs more than the parent can ever store or has no cells at all.
2. **Death.** It comes from running out of energy or from losing the last cell, by wear or by damage. Every cell becomes a piece of food, and the remaining reserve is shared among the pieces.

Consequences nobody programmed:

- Dividing early gives many offspring with little reserve, dividing late gives few that are well supplied.
- A small *Child share* keeps the parent strong and sends children out poor; a large one spends the parent on its child.
- When energy is short, smaller offspring succeed more often, because they cost less.
- A parent can only have children that cost less than it can store. A single leaf stores 15, so it can have children
  of three normal cells (13) but not of four (17). Growing larger goes step by step, or with fat, which stores more.
- Dividing costs a large body the same 1 as a small one, so per cell it is cheaper to have large children.

## Physics

- Every creature is a rigid body. Mass, centre of mass and inertia come from its cells.
- Creatures move only through forces: thrusters, contacts, sinking and the flow of the water. Without any of them they stay exactly where they are.
- The water is thick: without thrust, everything soon drifts at the speed of the water around it.
- A cell of weight 1 is as heavy as water. Bodies that are heavier on average sink: at weight 2 by 1 unit per second
  (*setting: Sinking*), so a lone mouth by 0.5, a lone shell by 2 and most
  others by only 0.1. Lighter ones rise: fat by 0.1. What is left of a cell keeps the weight of that cell, and sinks or
  rises like it.
- Cells of different creatures collide as discs of diameter 1, with a spring, damping and friction.
- Food is solid too, also to other food, with diameter 0.6 and a quarter of a cell's mass. Any cell can push it, and the
  creature feels it in return. Creatures that arise from the water need a spot free of both, children do not.
- One step is 1/30 s.

## Lineages

A lineage is everyone who descends from the same first ancestor: a creature that was there at the start, or one
that arose from the water. A child belongs to the lineage of its parent, unless more than half of its body differs from the
body the lineage began with: then it begins a branch, a lineage of its own that remembers where it came from. What differs is
the number of cells of each type, what mouths eat and what eyes see, not where the cells sit (*setting: Branch at, in the
window itself*). A single cell of another type is a branch at once, a large body has to change step by step. The game only
counts lineages, they have no effect on anything. The Lineages window (key L) ranks them by how many are alive now, by how
long they have lasted, and by how many were ever alive at once. For each it shows the three most common
bodies and the largest one. Members of a lineage can look very different, so even the most common body may be rare. For the last two orders it also remembers the best 8 extinct ones.

An extinct lineage is kept as long as a lineage that descends from it lives. *Show how it evolved* in the inspector, or a click
on the first body of a lineage, shows this history: the first creature of each branch from the oldest to the selected one. Each
can be clicked and inspected. At most 100,000 lineages are kept; beyond that, no more branches begin.

## The window

None of this changes what happens in the world; it is how it is watched and kept.

**Numbers in the Mechanics window.** This text gives numbers as the rules use them, such as 0.06 energy per second. The Mechanics
and Newcomers windows show the same settings in units in which the normal values are whole numbers, so that they are easy to type:

| Shown as | Settings | Example |
|---|---|---|
| energy in 1000 seconds | *Upkeep* of a cell, *Pushing*, *Connection*, *Seeing*, *Biting*, *Holding*, *Floating* | a leaf's upkeep of 0.06 per second is 60 |
| damage in 1000 seconds | *Wear*, *Sunburn*, *Healing* (how fast) | wear 0.004 per second is 4 |
| more damage in 1000 seconds at an age of 1000 seconds | *Ageing* | 0.00012 is 120 |
| percent | *Upkeep* (of all cells), *Healing* (what it costs), *Mut. chance*, *Mut. impact*, *Water mixes*, *Digesting*, *Light taken*, *Water drag*, *Spin drag*, the *Sunburn* of a cell type, the share that starts a new lineage, and all traits | *Mut. chance* 0.1 is 10, a trait of 0.5 is 50 |
| percent of water | *Weight* of a cell, *Bladder* | weight 1.1 is 110 |
| percent of what breaks a normal cell, per second | *Bite*, *Spike damage* | bite 0.5 is 50 |
| hundredths of the Mark | *Kin* | 0.1 is 10 |
| thousandths per second | *Leaf uptake*, *Heat uptake* | 1.2 % is 12 |
| per minute and million energy | *How often* newcomers arise | 0.03 per 1000 energy is 30 |

All other settings are shown as they are. A number can be typed with decimals, and the slider rounds to three digits.

**Food.** A piece of food is drawn larger and brighter the more energy it holds: its area grows with the energy, from a third
of the normal size for crumbs to four times for 16 energy or more. Only the picture changes; every piece stays as solid as before
(see *Physics*). A click on a piece selects it, like a click on a cell, and shows its energy, how fast it rots, whether it sinks or rises,
and how fast and where it is. When it has been eaten or has dissolved, the window closes.

**Main menu.** It opens when the program starts and with Escape (when nothing else is open) or *Menu* in the panel. The world
waits while it is open. *Continue*, *New simulation* (the New world window), *Save*, *Load*, *Proving grounds*, *Settings*, *Quit*.

**Saving.** A save holds the whole world exactly as it is: every creature with its DNA and wiring, the food, the water and its
energy, stone, currents, heat, shade, lights, vents, all settings, the lineages and the random numbers. So a loaded world
goes on step by step exactly as the saved one would have; `life_test` checks this. It also holds what the window remembers
of it: the History, the population graph and how the world was set up. Files go to `saves/` beside the program, packed with
DEFLATE (raylib's `CompressData`), about 0.8 MB for 1500 creatures. A file from another version of the program is refused
rather than read wrongly. Proving grounds are not saved; saving while one runs saves the real world waiting behind it.

**Settings** are kept in `settings.txt` beside the program:

| Graphics | What is drawn |
|---|---|
| **Fine** (normal) | cells seen up close have a dark rim and a lighter middle, food is drawn as diamonds, lamps glow in their shape and light falls into the ocean in slowly swaying rays |
| **Plain** | flat squares and no glow |
| **Evolution only** | the world is not drawn at all, and each frame may spend 0.1 s instead of 0.03 s on steps. The panel and the windows still work. Proving grounds are drawn anyway |

*Full screen* fills the screen with the window.

**History** (key H, or *History* in the panel) shows how the world changed since it began, in seven charts: population
(creatures, cells, food, connections, generations, lineages), body sizes, cell types, ways of living, where the energy is,
births and deaths per minute, and the average of each trait. A sample is taken every simulated second; when 1024 are
full, each two become one and samples are taken half as often, so the whole run always fits. Each line can be switched off,
a chart can show shares instead of numbers, and times can be written in minutes, hours or days instead of as fits. Proving grounds
are not recorded.

## Shortcuts

Places where one simple rule stands in for something more complex in nature:

- Light brings no energy of its own; it only sets how fast leaves take it from the water. Heat brings none either.
- Shade is worked out for squares of 2 x 2 units, not for each cell, and only cells cast it: stone and food do not.
- Sinking depends only on the average weight of the cells, not on size or shape, and it does not turn the body. Neither does a bladder.
- Relatives are told apart by one inherited number, the Mark, not by their DNA or their looks.
- Creatures do not disturb the flow.
- A mouth is also the stomach, and swallows instantly.
- Damage to the DNA only makes cells wear faster. It is not passed on and causes no mutations.
- Dividing does not split the body: a complete second one appears. The first keeps its age and its DNA.
- A creature has one reserve for its whole body, not one per cell.
- Eyes see through other creatures and food, although light does not pass them unchanged.
- Energy returns from use instead of being lost as heat.
- Fat always weighs the same, full or empty.
