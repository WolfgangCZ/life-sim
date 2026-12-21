// How the world changed over time: a sample of the main numbers now and then, for the History window.
// The whole run always fits: when the samples are full, each two become one, and samples are taken half as often.
#ifndef HISTORY_H
#define HISTORY_H

#include "sim.h"

#define HISTORY_SAMPLES 1024
#define HISTORY_FIRST_EVERY 1.0  // simulated seconds between samples at the start

// X(name, label, group). Groups are what the window shows together.
#define HISTORY_SERIES(X) \
    X(H_CREATURES, "Creatures", 0) X(H_CELLS, "Cells", 0) X(H_FOOD, "Pieces of food", 0) X(H_WIRES, "Connections", 0) \
    X(H_WIRED, "Creatures with connections", 0) X(H_MOVERS, "Creatures with a thruster", 0) X(H_AVG_CELLS, "Cells per creature", 0) \
    X(H_GENERATION, "Newest generation", 0) X(H_LINEAGES, "Lineages alive", 0) \
    X(H_SIZE_1, "1 cell", 1) X(H_SIZE_2, "2 cells", 1) X(H_SIZE_3, "3 to 4 cells", 1) X(H_SIZE_5, "5 to 8 cells", 1) X(H_SIZE_9, "9 or more", 1) \
    X(H_LEAF, "Leaf", 2) X(H_MOUTH, "Mouth", 2) X(H_THRUSTER, "Thruster", 2) X(H_NEURON, "Neuron", 2) X(H_SHELL, "Shell", 2) \
    X(H_FAT, "Fat", 2) X(H_SPIKE, "Spike", 2) X(H_EYE, "Eye", 2) X(H_GRAB, "Grab", 2) X(H_EYESPOT, "Eyespot", 2) \
    X(H_CHEMO, "Chemo", 2) X(H_VANE, "Vane", 2) X(H_BLADDER, "Bladder", 2) \
    X(H_LIGHT_ONLY, "Live on the water (leaves or chemo cells, no mouth)", 3) X(H_FOOD_ONLY, "Live on food (mouths, no leaf or chemo cell)", 3) X(H_BOTH, "Both", 3) X(H_NEITHER, "Neither", 3) \
    X(H_LIVING, "In creatures", 4) X(H_IN_FOOD, "In food", 4) X(H_IN_WATER, "In the water", 4) \
    X(H_BORN, "Born", 5) X(H_ARISEN, "Arose from the water", 5) X(H_STARVED, "Starved", 5) X(H_AGED, "Wore out", 5) X(H_KILLED, "Were killed", 5) \
    X(H_DIVIDE_AT, "Divide at", 6) X(H_PUSH, "Push", 6) X(H_PACE, "Pace", 6) X(H_REGROW, "Regrow", 6) X(H_SIGHT, "Sight", 6) \
    X(H_GRIP, "Grip", 6) X(H_BITE, "Bite", 6) X(H_CHILD_SIDE, "Child side", 6) X(H_MUTATES, "Mutates", 6) X(H_IMPACT, "Impact", 6) X(H_MARK, "Mark", 6) \
    X(H_CHILD_SHARE, "Child share", 6)

typedef enum {
#define X(name, label, group) name,
    HISTORY_SERIES(X)
#undef X
    H_COUNT
} HistorySeries;

typedef enum { HG_POPULATION, HG_SIZES, HG_CELL_TYPES, HG_LIVING, HG_ENERGY, HG_EVENTS, HG_TRAITS, HG_COUNT } HistoryGroup;

extern const char *const HISTORY_LABELS[H_COUNT];
extern const int HISTORY_GROUP[H_COUNT];

typedef struct {
    double time;
    float value[H_COUNT];  // events are per minute since the sample before
} HistorySample;

typedef struct {
    HistorySample samples[HISTORY_SAMPLES];
    int count;
    double every, next;
    double last_time;
    long last_events[5];  // births, arisen, starved, aged, killed at the last sample
} History;

void history_reset(History *h);
// Takes a sample if one is due. Costs a pass over all creatures when it does.
void history_note(History *h, const Sim *s);

#endif
