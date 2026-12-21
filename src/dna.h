// DNA: the string of bits a creature inherits, and the body it describes.
#ifndef DNA_H
#define DNA_H

#include <stdbool.h>
#include <stdint.h>

#define MAX_BODY_CELLS 32
#define MAX_WIRES 32
#define MAX_DNA_BITS 1024
#define MAX_OFFSET 7  // how far cells can be from the first one, in each direction

typedef enum { CELL_LEAF, CELL_MOUTH, CELL_THRUSTER, CELL_NEURON, CELL_SHELL, CELL_FAT, CELL_SPIKE, CELL_EYE, CELL_GRAB, CELL_EYESPOT,
               CELL_CHEMO, CELL_VANE, CELL_BLADDER, CELL_TYPE_COUNT } CellType;

// What a neuron does with its inputs
typedef enum {
    NEURON_ADD, NEURON_RELU, NEURON_COS, NEURON_TAN, NEURON_DIVIDE, NEURON_MULTIPLY, NEURON_SIZE, NEURON_SWITCH,
    NEURON_MEMORY, NEURON_RHYTHM, NEURON_RANDOM,  // these depend on time, see Params.neuron_time
    NEURON_PAIN,  // how damaged the most damaged cell of the body is
    NEURON_FUNCTION_COUNT
} NeuronFunction;

// What an eye sees
typedef enum { SEES_FOOD, SEES_CREATURES, SEES_COUNT } Sees;

// Where an eye faces, in quarter turns clockwise from the right of the body like a thruster, and how wide it sees,
// in steps from one step to all around
#define EYE_STEP 45  // degrees
#define EYE_WIDTHS (360 / EYE_STEP)
#define EYE_SETTINGS (SEES_COUNT * 4 * EYE_WIDTHS)
static inline int eye_setting(int sees, int faces, int width) { return sees + SEES_COUNT * (faces + 4 * (width - 1)); }
static inline int eye_sees(int setting) { return setting % SEES_COUNT; }
static inline int eye_faces(int setting) { return setting / SEES_COUNT % 4; }            // 0 to 3
static inline int eye_width(int setting) { return setting / SEES_COUNT / 4 + 1; }        // in steps, 1 to EYE_WIDTHS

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

// Eyes have all of them, eyespots, vanes and thrusters the first and the angle, all other cells only the first.
// OUTPUT_KIN: how alike the nearest creature that an eye sees is, see TRAIT_MARK.
typedef enum { OUTPUT_MAIN, OUTPUT_NEAR, OUTPUT_ANGLE, OUTPUT_KIN, OUTPUT_COUNT } Output;

// Thrusters have both, all other cells only the first
typedef enum { INPUT_MAIN, INPUT_TURN, INPUT_COUNT } Input;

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
    TRAIT_MARK,       // what eyes compare to tell how alike two creatures are, see Params.kin_range
    TRAIT_CHILD_SHARE,  // share of the reserve left after paying for a child that the child gets: 0.5 = they share equally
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
    uint8_t setting;  // thruster, eyespot and vane: direction in quarter turns; neuron: NeuronFunction; eye: see eye_setting; mouth: diet;
                      // bladder: how full it is when nothing is connected, see bladder_default
} BodyCell;

// Carries the output of one cell to the input of another, or of the same
typedef struct {
    uint8_t from, to;  // indices of cells
    int16_t weight;    // in 1 / WEIGHT_ONE; the sizes of all weights into one input add up to 1
    uint8_t output;    // which Output of the first cell it carries
    uint8_t input;     // to which Input of the second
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
    uint32_t connected;  // bit k: something is connected to the main input of cell k
    uint32_t turned;     // bit k: the same for the turn input
    uint32_t read;       // bit k: something is connected to an output of cell k
    Wire wires[MAX_WIRES];  // those after count are 0
} Wiring;

static const int DX[4] = {1, 0, -1, 0};
static const int DY[4] = {0, 1, 0, -1};

// Only these can be the end of a wire
static inline bool takes_input(int type) {
    return type == CELL_THRUSTER || type == CELL_NEURON || type == CELL_GRAB || type == CELL_MOUTH || type == CELL_BLADDER;
}

static inline bool has_output(int type, int output) {
    return output == OUTPUT_MAIN || type == CELL_EYE || ((type == CELL_EYESPOT || type == CELL_VANE || type == CELL_THRUSTER) && output == OUTPUT_ANGLE);
}

// How full a bladder is that nothing is connected to, from its setting: -1 (lightest), -1/3, 1/3 or 1 (heaviest)
static inline float bladder_default(int setting) { return (float)setting / 1.5f - 1.0f; }

static inline bool has_input(int type, int input) {
    return input == INPUT_MAIN ? takes_input(type) : type == CELL_THRUSTER;
}

Dna dna_random(uint64_t *rng, int length);
// Random genes for that many, without any useless bits. The cells are of the types in types (bit t for type t; with all of
// them, the type bits are random like the rest). Without links, cell genes bring no connection, so only the wire genes make some.
Dna dna_random_body(uint64_t *rng, int cells, int wires, uint32_t types, bool links);
// impact: how many changes, and how far traits move. With string_kept, every change moves a trait and the string stays as it is.
void dna_mutate(uint64_t *rng, Dna *dna, float impact, bool string_kept);
// Any DNA can be read, but it may describe no cells at all
void dna_read(const Dna *dna, BodyPlan *plan, Wiring *wiring);
// The same, but genes for cells of the types in left_out (bit t for type t) build nothing. They are read like any
// other, so the next cells attach as if the gene were not there, and the bits stay as they are.
void dna_read_without(const Dna *dna, BodyPlan *plan, Wiring *wiring, uint32_t left_out);
// The opposite, for creatures built by hand. Each cell must touch one of the 8 before it; otherwise the
// result is empty. Weights are rounded.
Dna dna_write(const BodyPlan *plan, const Wiring *wiring);
// How much of the larger body has no counterpart in the other, 0 to 1. Counts cells by what they are for, wherever they sit.
float body_difference(const BodyPlan *a, const BodyPlan *b);
void add_wire(Wiring *wiring, Wire wire);
void balance_weights(Wiring *wiring);  // makes the sizes of all weights into one input add up to 1

#endif
