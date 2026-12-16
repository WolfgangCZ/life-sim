// DNA: the string of bits a creature inherits, and the body it describes.
#ifndef DNA_H
#define DNA_H

#include <stdbool.h>
#include <stdint.h>

#define MAX_BODY_CELLS 32
#define MAX_WIRES 32
#define MAX_DNA_BITS 1024
#define MAX_OFFSET 7  // how far cells can be from the first one, in each direction

typedef enum { CELL_LEAF, CELL_MOUTH, CELL_THRUSTER, CELL_NEURON, CELL_SHELL, CELL_FAT, CELL_SPIKE, CELL_EYE, CELL_GRAB, CELL_EYESPOT, CELL_TYPE_COUNT } CellType;

// What a neuron does with its inputs
typedef enum { NEURON_ADD, NEURON_RELU, NEURON_COS, NEURON_TAN, NEURON_DIVIDE, NEURON_FUNCTION_COUNT } NeuronFunction;

// What an eye sees
typedef enum { SEES_FOOD, SEES_CREATURES, SEES_COUNT } Sees;

// What a mouth is made for, from 0 = only food it finds to DIET_MAX = only prey, which it bites off other creatures.
// About a third of all values each mean only food, both (20 to 80 % prey) and only prey.
// The better it can use one, the worse the other.
#define DIET_MAX 31
#define DIET_BOTH 10       // the first value that means both
#define DIET_ONLY_PREY 21  // the first that means only prey
static inline float prey_share(int diet) {
    if (diet < DIET_BOTH) return 0;
    if (diet >= DIET_ONLY_PREY) return 1;
    return 0.2f + 0.6f * (float)(diet - DIET_BOTH) / (DIET_ONLY_PREY - 1 - DIET_BOTH);
}

// Eyes have all of them, eyespots the first and the angle, all other cells only the first
typedef enum { OUTPUT_MAIN, OUTPUT_NEAR, OUTPUT_ANGLE, OUTPUT_COUNT } Output;

// Properties of the whole creature, each from 0 to 1
typedef enum {
    TRAIT_DIVIDE_AT,  // when to divide: 0 = as soon as it can pay for it, 1 = only when the reserve is full
    TRAIT_PUSH,       // how hard thrusters push that nothing is connected to
    TRAIT_PACE,       // how fast the body runs, from slowest to fastest, see Params.pace_range
    TRAIT_REGROW,     // share of the reserve it spends on growing back a lost cell
    TRAIT_SIGHT,      // how large an area each eye covers
    TRAIT_GRIP,       // how firmly grab cells hold that nothing is connected to
    TRAIT_BITE,       // how hard mouths bite that nothing is connected to
    TRAIT_CHILD_SIDE,  // to which side a child leaves: a full turn clockwise from the right, as seen by the body
    TRAIT_MUTATION_CHANCE,  // how often its children are changed
    TRAIT_MUTATION_IMPACT,  // and how much, see Params.mutation_impact
    TRAIT_COUNT
} Trait;

typedef struct {
    int length;  // in bits
    uint32_t words[MAX_DNA_BITS / 32];  // bits after the end are 0
    float traits[TRAIT_COUNT];  // not part of the string, so that every creature has all of them
} Dna;

typedef struct {
    int8_t x, y;   // position on the body's own lattice
    uint8_t type;     // CellType
    uint8_t setting;  // thruster and eyespot: direction in quarter turns; neuron: NeuronFunction; eye: Sees; mouth: diet
} BodyCell;

// Carries the output of one cell to the input of another, or of the same
typedef struct {
    uint8_t from, to;  // indices of cells
    int16_t weight;    // in 1 / WEIGHT_ONE; the sizes of all weights into one cell add up to 1
    uint8_t output;    // which Output of the first cell it carries
} Wire;
#define WEIGHT_ONE 32767

// What the DNA says, worked out once at birth
typedef struct {
    int count;
    BodyCell cells[MAX_BODY_CELLS];  // always connected, no two in the same place
    float traits[TRAIT_COUNT];
} BodyPlan;

typedef struct {
    int count;
    uint32_t connected;  // bit k: something is connected to the input of cell k
    uint32_t read;       // bit k: something is connected to an output of cell k
    Wire wires[MAX_WIRES];
} Wiring;

static const int DX[4] = {1, 0, -1, 0};
static const int DY[4] = {0, 1, 0, -1};

// Only these can be the end of a wire
static inline bool takes_input(int type) {
    return type == CELL_THRUSTER || type == CELL_NEURON || type == CELL_GRAB || type == CELL_MOUTH;
}

static inline bool has_output(int type, int output) {
    return output == OUTPUT_MAIN || type == CELL_EYE || (type == CELL_EYESPOT && output == OUTPUT_ANGLE);
}

Dna dna_random(uint64_t *rng, int length);
void dna_mutate(uint64_t *rng, Dna *dna, float impact);  // how many changes, and how far traits move
// Any DNA can be read, but it may describe no cells at all
void dna_read(const Dna *dna, BodyPlan *plan, Wiring *wiring);
// The opposite, for creatures built by hand. Each cell must touch one of the 8 before it; otherwise the
// result is empty. Weights are rounded.
Dna dna_write(const BodyPlan *plan, const Wiring *wiring);
// How much of the larger body has no counterpart in the other, 0 to 1. Counts cells by what they are for, wherever they sit.
float body_difference(const BodyPlan *a, const BodyPlan *b);
void balance_weights(Wiring *wiring);  // makes the sizes of all weights into one cell add up to 1

#endif
