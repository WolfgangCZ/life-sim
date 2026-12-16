// Proving grounds: small worlds in which only one or a few mechanics are switched on, with a few
// hand-built creatures and a check of what must happen. life_test runs them all, the window shows them.
#ifndef GROUNDS_H
#define GROUNDS_H

#include "sim.h"

typedef struct {
    const char *name;
    const char *expected;  // what must happen, for people
    int width, height, seconds;
    void (*setup)(Sim *s);
    bool (*check)(const Sim *s, char *says, int size);  // runs after the given time; says = what was measured
} Ground;

extern const Ground GROUNDS[];
extern const int GROUND_COUNT;

double ground_start(Sim *s, const Ground *g);  // replaces the world; returns its total energy
bool ground_check(const Sim *s, const Ground *g, double start_energy, char *says, int size);

#endif
