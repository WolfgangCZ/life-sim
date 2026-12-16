# Mechanics

What the simulation does right now. The numbers given here are the normal ones.
Those marked *slider* can be changed in the panel while it runs, and nearly all others in the *Mechanics*
window (key M): what each type of cell costs, stores, weighs and withstands, and all rates and forces. They start
as set in `CELL_DEFS` and `sim_normal_params` in `src/sim.c`. How DNA is read and changed is fixed in `src/dna.c`.

Changing a number never creates or destroys energy. A cell gives back what it cost when it was built,
whatever it costs now. If creatures can suddenly store less than they have, the rest goes to the water.

We only write rules. Plants, scavengers and hunters are not defined anywhere: if they
appear, it is because the rules made that way of living work.

Each mechanic can be watched on its own: press G in the window for the *proving grounds*, small worlds in
which everything else is switched off.

## World

There are two kinds of world, chosen in the *New world* window that Restart opens:

| | Ocean | Flat |
|---|---|---|
| Seen | from the side | from above |
| Light | comes from the surface | a single light in the middle, which can be dragged elsewhere |
| Food and heavy bodies | sink | stay where they are |
| Water | rises from three vents on the floor | is still; *Flow* makes it turn around the light |
| Top and bottom | surface and floor | walls |
| The map of stone | hills on the floor and ledges in the light | two broken rings around the light, rocks in the corners |

That is all that differs, and it can be changed afterwards. Everything below describes the ocean; where a flat world is different, it
says so. Choosing the other kind sets light depth, flow, heat and sinking to what is normal there; all other numbers stay as they are.

In both, top and bottom are solid. Left and right are connected: whatever leaves on one side enters on the other, and
creatures touch, eat and divide across that edge as anywhere else.

Width (64 to 1920), height (64 to 1200) and the number of random creatures at the start are chosen
in the same window. Sizes are rounded down to a multiple of 4.

## Stone

Stone fills whole squares of 4 x 4 units. It is put there by hand (*Stone* and *Erase* in the panel, or keys B and E; the closer the
view, the finer the brush), or comes with the world: the *New world* window offers no stone, a ready-made map, or the stone that is there now.

- It is solid for creatures and food, which can rest on it. Grab cells hold on to it.
- The water flows around it, never through it. Where it leaves only a narrow gap, the water there is fast.
- It holds no energy. New stone dissolves the creatures and food it covers, and their energy, with that of the water there, spreads
  evenly over the rest of the water. At least a quarter of the world stays water.
- Children are never born inside it.
- It blocks neither light nor the view of eyes.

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
- **Food** is what dead creatures leave behind. It loses half its energy to the water every
  300 s (*slider: Food lasts*), and pieces below 0.3 dissolve completely.

Random creatures (at the start or from the button) are also paid for from the water. If it is too poor
at that spot, the creature does not appear.

The total depends only on the size of the world: 2 energy per square unit, or 512,000 for the
default 640 x 400.

## Light

Light comes from above. It is strongest at the surface (*slider: Light*, 1.5 at the start) and fades
evenly to nothing at a certain depth (*slider: Light depth*, 220 at the start, or drag the yellow dot):

    light = strength x (1 - y / depth)

In a flat world it fades in the same way with the distance from the light, in all directions (*slider: Light reach*, 250 at the start).

Light adds no energy to the world. It only sets how fast leaves can draw energy from the water. Below
that depth leaves do not work at all, so creatures there live on their reserve or on food.

## Water flow

Three vents on the floor drive water upwards, up to 4 units per second (*slider: Flow*). It rises in
swaying plumes, spreads out below the surface, sinks slowly everywhere else and returns along the
floor. Vents can be dragged sideways.

- The flow pulls creatures and food along. Thrusters push against it.
- It carries dissolved energy, and so brings energy from the dark up into the light.
- Water never piles up or runs out anywhere.
- In a flat world there are no vents. The same slider, 0 at the start, makes the water turn around the light, clockwise.

**Heat.** The water above a vent is warm, shown as a reddish glow. It is hottest at the vent, follows the swaying plume and
fades evenly to nothing 80 units above the floor. Weaker vents are cooler. Heat is not energy and not part of the budget:
like light, it only decides how fast something happens, so far only where new life arises. A flat world has none at the start; the setting *Heat reaches* warms the water around its light.

The bubbles and drifting specks in the window only show the flow; they have no effect.

Food sinks, at 1 unit per second in still water, and collects in piles on the floor. The flow along the
floor sweeps it towards the vents, where the rising water can lift it again.

## Cells

A creature is 1 to 32 connected square cells. Unless noted, a cell weighs 1.1 (water would weigh 1), costs 4 to
build, and lets the creature store 15 more energy in its reserve.

| Cell | Rule | Upkeep per second |
|---|---|---|
| **Leaf** (green) | Takes 1.2 % of the energy in the water tile around it per second, multiplied by the light there. Gets nothing in the dark | 0.06 |
| **Mouth** (orange) | Eats food and creatures, see *Eating*. Holds up to 10 energy and digests 1 per second. Weighs 1.5 | 0.01, plus up to 0.5 while it bites. Digesting costs as well |
| **Thruster** (blue) | Pushes the body in the direction it faces. How hard: what its input says, or the *Push* trait if nothing is connected | 0.06, plus up to 0.09 depending on how hard it pushes |
| **Neuron** (purple) | Combines its inputs with a function, see *Connections* | 0.06 |
| **Shell** (grey) | Withstands 5 times as much damage as any other cell. Weighs 3, costs 2 to build, stores nothing | 0.01 |
| **Fat** (pale yellow) | Stores 60 energy instead of 15. Weighs 0.9, so it floats | 0.03 |
| **Spike** (red) | Damages cells of other creatures it presses against, see *Damage* | 0.06 |
| **Eye** (white) | Sees food or creatures, see *Vision* | 0.03, plus up to 0.06 depending on the area it covers |
| **Grab** (teal) | Holds what it touches, see *Holding* | 0.03, plus up to 0.05 depending on how firmly it holds |
| **Eyespot** (indigo) | Senses how bright it is and where the light comes from, see *Sensing light* | 0.01 |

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

Upkeep is scaled by the *Upkeep slider*. Energy spent on it dissolves in the water around the creature.

Consequences nobody programmed:

- Crowded leaves drain their tile and starve each other, which limits plant growth.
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
| **Thruster** | how hard it pushes | how hard to push; negative pushes backwards |
| **Neuron** | the result of its function | any signals |
| **Fat** | how full the reserve of the creature is, 0 to 1 | none |
| **Spike** | how hard it presses against other creatures: 1 from the force of one thruster on | none |
| **Eye** | three outputs, see *Vision* | none |
| **Eyespot** | two outputs, see *Sensing light* | none |
| **Grab** | 1 while it touches a creature, food, the floor or the surface, otherwise 0 | how firmly to hold; 0 or less lets go |
| **Shell** | always 0 | none |

- Every connection has a weight, which can be negative. The sizes of all weights that lead into the same
  cell add up to 1, so an input also stays between -1 and 1. A single connection always has weight 1 or -1.
- A signal takes one step (1/30 s) per connection. Loops are allowed and can act as memory or as a rhythm.
- A creature can have up to 32 connections. Each costs 0.01 energy per second.

| Neuron function | Result for input x |
|---|---|
| **Add** | x, the weighted sum |
| **ReLU** | x, but 0 if negative |
| **Cos** | cos(180° x). Without any input this is always 1 |
| **Tan** | tan(90° x), which makes weak signals stronger |
| **Divide** | the first input divided by all others together, or 0 if they add up to 0 |

Results are limited to -1 to 1.

## Vision

Each eye sees one kind of thing, set in the DNA: **food** or **other creatures**. It does not need light for that.

**View.** An eye looks in all directions, but not through the cells of its own body. One cell beside it takes away a
quarter of the view. In a pocket with cells on three sides and at the front corners, 45 degrees are left. Other creatures and
food do not block the view.

**Range.** The *Sight* trait sets how large an area each eye of the creature covers. The shape of the view does not change the
area, so a narrow view reaches farther:

    range = 12 x square root of (Sight x 360 / degrees of the view)

With Sight 0.5 that is 8.5 in all directions, or 24 with 45 degrees. An eye costs 0.06 x Sight energy per second on top
of its upkeep, so equal areas always cost the same.

**Outputs.** Each connection that starts at an eye carries one of three, chosen in its gene:

| Output | Value |
|---|---|
| **How much** | n / (n + 3) for n pieces of food or cells of creatures in view, so three give 0.5 |
| **Near** | how near the nearest one is: 1 = here, 0 = at the edge of the view or nothing there |
| **Angle** | where the nearest one is: 0 = middle of the view, -1 and 1 = its edges |

- The angle grows clockwise, seen on the screen. For an eye with a free view all around, 0 is the direction that is *right* for the body.
- If nothing is in view, all three are 0.
- Eyes look six times per second, and only if something is connected to them.
- Eyes cannot tell relatives from others, and never see their own body.

Seeing does nothing by itself. A creature reacts only if connections lead from the eye to its thrusters.

One creature can have several eyes that see different things, each with its own connections. They all cover the same area.

## Sensing light

An eyespot senses light where it is. It has no view, so other cells around it do not matter. It faces one of four directions, set in
the DNA and shown by its yellow spot. Each connection that starts at it carries one of two outputs, chosen in its gene:

| Output | Value |
|---|---|
| **Light** | how bright it is: light / (1 + light), the same as a leaf reports |
| **Light angle** | where the light comes from: 0 = from where it faces, 0.5 = a quarter turn clockwise of that, -0.5 = a quarter turn the other way, -1 or 1 = from behind |

- In the ocean the light comes from straight above, in a flat world from its light.
- In the dark, both are 0.
- The angle is as clear in dim light as in bright light.
- Through a Cos neuron, the angle becomes 1 when facing the light, 0 sideways and -1 when facing away.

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
- A cell breaks after taking 1 damage, a shell after 5. Damage heals with time, see *Pace and ageing*.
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
| Age at which it grows old | about 670 s | about 130 s | about 27 s |

Upkeep grows with the square of the pace, because running fast is wasteful. So a fast body wins where there is plenty: it has
children sooner. Where there is little, it starves on what still feeds a slow one. What muscles, bites and grips use does not
depend on the pace. Nothing says who should be fast.

**Wear.** Every cell takes 0.004 damage per second, at random moments more or less. This grows by 0.00012 for
each second of the creature's age, because its DNA gets damaged.

**Healing.** Every cell heals 0.02 damage per second, if it has any. Healing a cell completely costs half of what building it
does; this energy dissolves in the water. A creature that cannot pay does not heal.

So a body stays whole while it is young. When its wear has become faster than its healing, damage builds up more and more
quickly, and normal cells break about as long after that as it took to get there. There is no fixed lifespan: a creature dies
when its last cell breaks, or when the worn ones no longer gain enough energy.

**Regrowth.** The trait *Regrow* says how much of its reserve a creature spends on growing back a lost cell: at 1 up to all of it,
at 0.5 up to half. It costs building the cell, which goes into it, and 1 for growing it, which dissolves in the water.
One cell can grow back per second, where the DNA wants it, if that spot touches the body and is free. Its connections return with it.

## DNA

A creature inherits a string of up to 1024 bits, which describes its cells and connections, and a value for each of the
traits below. It is read once, at birth.

**Reading.** Genes can start anywhere. Reading moves along the string until it finds the marker `1000`,
takes the gene behind it, and goes on from there. Everything in between is ignored, and so is a gene cut off by the end. So any string can
be read, and unused stretches are raw material for later changes.

| Gene | Contains | Bits, with marker |
|---|---|---|
| **Cell** | type, direction it faces, neuron function, diet or what it sees, and where it is attached: to which of the last 8 cells, and on which side | 23 |
| **Connection** | from which cell, to which cell, its weight, and which output it carries if it starts at an eye or eyespot | 23 |

- If the side is taken, the cell slides on in that direction to the first free place. Bodies are therefore
  always in one piece.
- Cells beyond the 32nd, or more than 7 places from the first cell, are skipped.
- A connection counts both cells back from the latest one. If it leads to a cell without an input, it is skipped.

Three of four genes are cells, the fourth is a connection.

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

**Mutation.** How often and how much a creature's children change could itself be inherited. But most changes do harm, so creatures may
evolve to stop changing at all. Therefore both are locked at the start: every child is changed (*Mutates* 1), 1.5 times on average
(*Impact* 0.15). Many small changes led to more kinds of bodies and larger ones than few big changes. The sliders *Mut. chance* and *Mut. impact* multiply
both; at chance 0 nothing ever changes. Children that are not changed are exact copies. The impact says:

- how many changes there are: from 1 to nearly twice the impact, so as many as the impact on average
- how far a trait moves: at most by 0.1 times the impact, mostly less

Each change is one of four kinds, equally likely: a bit of the string flips, a piece of up to 64 bits is lost, such a piece is gained, or
one of the traits moves. A gained piece is either random or copied from elsewhere in the string. Nothing looks at what the bits mean.

Because cells attach to the ones just before them, a copied piece of DNA can repeat a whole part of the body,
including its connections.

Random creatures start with 128 to 384 random bits, which is mostly 2 to 8 cells. About a third of them
have at least one connection. All types of cells are about equally likely.

## Life cycle

**New life.** Single cells arise by themselves anywhere. The chance of a place is proportional to the energy dissolved in
its water: on average 0.03 per minute for every 1000 energy. So the more energy is bound in creatures and food, the fewer.
Heat multiplies the chance: at a vent it is 100 times higher. If all energy of the default world were in the water, about 15 per minute
would arise all over it and about as many again near the vents, in the dark, from where the rising water carries them up.

Their type is random and their DNA is 64 random bits, so it may hold more than the cell, such as traits. The water around
the spot pays for the cell and a half full reserve. If it cannot, or something is in the way, nothing arises. A shell
never arises alone, because it cannot hold any energy.

1. **Division.** A creature builds a second body on top of itself, from a mutated copy of its DNA.
   - The child starts half a cell to the side that the trait *Child side* says, which turns with the body. It is
     turned and moves like its parent. While the two overlap, each pair of touching cells pushes them gently apart
     (*setting: Dividing*), and they cannot hurt, eat or hold each other. Once they have separated, they are like any other two creatures.
   - The mutations of the next child are decided right after the last one. The child then stays the same until it
     is born, so a parent can save up for an expensive one.
   - It costs the building of its cells and 1 per cell for dividing, which dissolves in the water.
   - The parent divides when its reserve reaches a level between that cost and full. *Divide at* says where.
   - The two then share what is left equally, as far as the new one can store its half.
   - Food and other creatures do not prevent a birth, they are pushed aside. Only stone does: then the parent tries again
     a third of a second later, when it may have moved or turned. At the surface or the floor, the child is moved inside.
   - A child is given up, and another one decided on, if it costs more than the parent can ever store or has no cells at all.
2. **Death.** It comes from running out of energy or from losing the last cell, by wear or by damage. Every cell becomes a piece of food, and the remaining reserve is shared among the pieces.

Consequences nobody programmed:

- Dividing early gives many offspring with little reserve, dividing late gives few that are well supplied.
- When energy is short, smaller offspring succeed more often, because they cost less.
- A parent can only have children that cost less than it can store. A single leaf stores 15, so it can have children
  of two normal cells (10) but not of three (15). Growing larger goes step by step, or with fat, which stores more.

## Physics

- Every creature is a rigid body. Mass, centre of mass and inertia come from its cells.
- Creatures move only through forces: thrusters, contacts, the flow of the water and small random nudges.
- The water is thick: without thrust, everything soon drifts at the speed of the water around it.
- A cell of weight 1 is as heavy as water. Bodies that are heavier on average sink: at weight 2 by 1 unit per second
  (*setting: Bodies sink*), so a lone mouth by 0.5, a lone shell by 2 and most
  others by only 0.1. Lighter ones rise: fat by 0.1.
- Cells of different creatures collide as discs of diameter 1, with a spring, damping and friction.
- Food is solid too, also to other food, with diameter 0.6 and a quarter of a cell's mass. Any cell can push it, and the
  creature feels it in return. Single cells that arise from the water need a spot free of both, children do not.
- One step is 1/30 s.

## Lineages

A lineage is everyone who descends from the same first ancestor: a creature that was there at the start, or a single cell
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

## Shortcuts

Places where one simple rule stands in for something more complex in nature:

- Light brings no energy of its own; it only sets how fast leaves take it from the water. Heat brings none either.
- Nothing casts a shadow.
- Sinking depends only on the average weight of the cells, not on size or shape, and it does not turn the body.
- Creatures do not disturb the flow.
- A mouth is also the stomach, and swallows instantly.
- Damage to the DNA only makes cells wear faster. It is not passed on and causes no mutations.
- Dividing does not split the body: a complete second one appears. The first keeps its age and its DNA.
- A creature has one reserve for its whole body, not one per cell.
- Eyes see through other creatures and food.
- Energy returns from use instead of being lost as heat.
- Fat always weighs the same, full or empty.
