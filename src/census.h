// Detailed statistics about all creatures alive. Only for looking at; the simulation never uses them.
#ifndef CENSUS_H
#define CENSUS_H

#include "sim.h"

#define CENSUS_BODIES 8
#define CENSUS_WIRES 8
#define CENSUS_BINS 10

// Picks creatures that have something in common, such as 3 connections
typedef enum { FILTER_NONE, FILTER_SIZE, FILTER_CELL, FILTER_WIRES, FILTER_NEURON, FILTER_EYE, FILTER_MOUTH, FILTER_TRAIT, FILTER_LINEAGE } FilterKind;
typedef struct {
    FilterKind kind;
    int value;  // size, type of cell, bar in by_wires, NeuronFunction, Sees, bar in mouths or by_trait or id of a lineage
    int trait;  // for FILTER_TRAIT
} Filter;

typedef struct {
    int creatures, cells;
    int by_size[MAX_BODY_CELLS + 1];        // creatures with this many cells
    int cells_by_type[CELL_TYPE_COUNT];
    int owners_by_type[CELL_TYPE_COUNT];    // creatures with at least one such cell
    int neurons[NEURON_FUNCTION_COUNT];
    int eyes[SEES_COUNT];
    int mouths[CENSUS_BINS];                // by how much they are made for prey
    int by_wires[CENSUS_WIRES + 1];         // creatures with this many connections, the last: or more
    int by_trait[TRAIT_COUNT][CENSUS_BINS];  // creatures by the value of a trait, 0 to 1
    float avg_cells, avg_dna, avg_age, avg_generation;
    float avg_reserve;  // how full it is, 0 to 1

    // The rest is only about the creatures that pass the filter
    int matching, matching_cells;
    BodyPlan largest;  // the one with the most cells
    int kinds;  // different bodies. Two are the same if one only has to be turned to match.
    int common_count;
    struct { BodyPlan plan; int count; } common[CENSUS_BODIES];  // the most frequent ones first
} Census;

// Linear apart from sorting the bodies. Not for several threads at once.
void census_take(Census *c, const Sim *s, Filter filter);

// A random one of the creatures with this body that pass the filter, or -1 if there is none any more
int census_find(const Sim *s, const BodyPlan *body, Filter filter, uint64_t *rng);

#endif
