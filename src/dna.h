// DNA: the string of bits a creature inherits, and the body it describes.
#ifndef DNA_H
#define DNA_H

#include <stdint.h>

#define MAX_BODY_CELLS 32
#define MAX_DNA_BITS 1024

typedef enum { CELL_LEAF, CELL_MOUTH, CELL_THRUSTER, CELL_TYPE_COUNT } CellType;

// Properties of the whole creature, each from 0 to 1
typedef enum {
    TRAIT_DIVIDE_AT,  // how full the reserve must be to divide
    TRAIT_PUSH,       // how hard thrusters push while nothing controls them
    TRAIT_COUNT
} Trait;

typedef struct {
    int length;  // in bits
    uint32_t words[MAX_DNA_BITS / 32];  // bits after the end are 0
} Dna;

typedef struct {
    int8_t x, y;   // position on the body's own lattice
    uint8_t type;  // CellType
    uint8_t dir;   // 0..3 quarter turns, used by directional cells
} BodyCell;

// What the DNA says, worked out once at birth
typedef struct {
    int count;
    BodyCell cells[MAX_BODY_CELLS];  // always connected, no two in the same place
    float traits[TRAIT_COUNT];
} BodyPlan;

static const int DX[4] = {1, 0, -1, 0};
static const int DY[4] = {0, 1, 0, -1};

Dna dna_random(uint64_t *rng, int length);
void dna_mutate(uint64_t *rng, Dna *dna);  // one random change
BodyPlan dna_read(const Dna *dna);         // any DNA can be read, but it may describe no cells at all

#endif
