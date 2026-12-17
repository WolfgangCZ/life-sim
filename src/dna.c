#include "dna.h"
#include "random.h"

#include <math.h>
#include <stdbool.h>
#include <stdlib.h>
#include <string.h>

// --- Format ---------------------------------------------------------------
// Genes can start anywhere. Reading moves along the string until it meets MARKER, takes the gene
// that follows, and goes on behind it. Everything in between is ignored, and so is a gene
// that the end of the string cuts off, so there is no such thing as invalid DNA.
#define MARKER 1u  // the bits 1000 in the order of the string
#define MARKER_BITS 4
#define KIND_BITS 2   // GeneKind
// A cell gene. The cell is attached to one that came shortly before it, so a copied piece of DNA
// makes a copied piece of body.
#define BACK_BITS 3   // how many cells back
#define SIDE_BITS 2   // on which side; if it is taken, the cell moves on in that direction
// More bits than needed, so that every value is about equally likely whatever their number
#define TYPE_BITS 7   // CellType
#define SETTING_BITS 7
// A cell can bring a connection with the cell it is attached to, so that a new cell is not a loose part. It is
// followed by WEIGHT_BITS, OUTPUT_BITS and INPUT_BITS like in a wire gene.
#define LINK_BITS 2   // Link
// A wire gene. Both ends count back from the latest cell, so a copied piece of body keeps its wiring.
#define END_BITS 5
#define WEIGHT_BITS 5
#define OUTPUT_BITS 2
#define INPUT_BITS 1
#define WIRE_BITS (WEIGHT_BITS + OUTPUT_BITS + INPUT_BITS)  // what both kinds of genes say about a connection

typedef enum { GENE_CELL, GENE_WIRE } GeneKind;  // every other value also means a cell
// Which way the connection goes that a cell brings along. Half of the values mean none.
typedef enum { LINK_NONE, LINK_NONE_TOO, LINK_FROM_BASE, LINK_TO_BASE } Link;

#define MAX_PIECE 64   // longest piece of DNA that a mutation adds or loses, in bits
#define TRAIT_STEP 0.1f  // how far a trait moves at most, for each unit of impact

// --- Bits -----------------------------------------------------------------
static uint32_t get_bits(const Dna *d, int at, int count) {
    int word = at >> 5, words = MAX_DNA_BITS / 32;
    uint64_t pair = word < words ? d->words[word] : 0;
    if (word + 1 < words) pair |= (uint64_t)d->words[word + 1] << 32;
    return (uint32_t)(pair >> (at & 31) & ((1ull << count) - 1));
}

// What does not fit any more is dropped
static void append_bits(Dna *d, uint32_t value, int count) {
    if (count > MAX_DNA_BITS - d->length) count = MAX_DNA_BITS - d->length;
    if (count <= 0) return;
    uint64_t shifted = (value & ((1ull << count) - 1)) << (d->length & 31);
    d->words[d->length >> 5] |= (uint32_t)shifted;
    if (shifted >> 32) d->words[(d->length >> 5) + 1] |= (uint32_t)(shifted >> 32);
    d->length += count;
}

static void append_piece(Dna *d, const Dna *from, int at, int count) {
    for (; count > 0; at += 32, count -= 32) append_bits(d, get_bits(from, at, count < 32 ? count : 32), count < 32 ? count : 32);
}

// --- Change ---------------------------------------------------------------
Dna dna_random(uint64_t *rng, int length) {
    Dna d = {0};
    for (; length > 0; length -= 32) append_bits(&d, rnd_u32(rng), length < 32 ? length : 32);
    for (int t = 0; t < TRAIT_COUNT; t++) d.traits[t] = rnd(rng);
    return d;
}

// Small steps are more likely than large ones. Bounces off 0 and 1, so that values do not collect there.
static void move_trait(uint64_t *rng, float *trait, float impact) {
    float value = *trait + (rnd(rng) - rnd(rng)) * fminf(1, TRAIT_STEP * impact);
    *trait = value < 0 ? -value : value > 1 ? 2 - value : value;
}

// Knows nothing about genes. Gaining and losing are equally likely, so length has no built-in trend.
static void change_once(uint64_t *rng, Dna *dna, float impact, bool string_kept) {
    int change = string_kept ? 3 : rnd_int(rng, 4);
    if (change == 3) {
        move_trait(rng, &dna->traits[rnd_int(rng, TRAIT_COUNT)], impact);
        return;
    }
    if (dna->length < 2) return;
    if (change == 0) {
        int at = rnd_int(rng, dna->length);
        dna->words[at >> 5] ^= 1u << (at & 31);
        return;
    }
    int size = 1 + rnd_int(rng, MAX_PIECE);
    bool copy = change == 2 && rnd_int(rng, 2);
    if (change == 1 && size >= dna->length) size = dna->length - 1;
    if (copy && size > dna->length) size = dna->length;
    int at = rnd_int(rng, change == 1 ? dna->length - size + 1 : dna->length + 1);
    Dna result = {0};
    memcpy(result.traits, dna->traits, sizeof result.traits);
    append_piece(&result, dna, 0, at);
    if (change == 1) {  // lose a piece
        append_piece(&result, dna, at + size, dna->length - at - size);
    } else {            // gain one: either new, or copied from somewhere else in the DNA
        Dna piece = dna_random(rng, size);
        if (copy) append_piece(&result, dna, rnd_int(rng, dna->length - size + 1), size);
        else append_piece(&result, &piece, 0, size);
        append_piece(&result, dna, at, dna->length - at);
    }
    *dna = result;
}

void dna_mutate(uint64_t *rng, Dna *dna, float impact, bool string_kept) {
    for (int changes = 1 + (int)(rnd(rng) * (2 * impact - 1)); changes > 0; changes--) change_once(rng, dna, impact, string_kept);
}

// --- Read -----------------------------------------------------------------
static int take(const Dna *d, int *at, int bits) {
    int value = (int)get_bits(d, *at, bits);
    *at += bits;
    return value;
}

static bool occupied(const BodyPlan *p, int x, int y) {
    for (int i = 0; i < p->count; i++)
        if (p->cells[i].x == x && p->cells[i].y == y) return true;
    return false;
}

void add_wire(Wiring *w, Wire wire) {
    w->wires[w->count++] = wire;
    *(wire.input == INPUT_TURN ? &w->turned : &w->connected) |= 1u << wire.to;
    w->read |= 1u << wire.from;
}

// What a gene says about a connection apart from its ends
static Wire take_wire(const Dna *d, int *at) {
    int weight = 2 * take(d, at, WEIGHT_BITS) - ((1 << WEIGHT_BITS) - 1);  // odd, so never 0
    int output = take(d, at, OUTPUT_BITS) % OUTPUT_COUNT, input = take(d, at, INPUT_BITS);
    return (Wire){.weight = (int16_t)weight, .output = (uint8_t)output, .input = (uint8_t)input};
}

// Connects two cells, if the one at the end takes connections, with an output and an input that these cells have
static void add_connection(const BodyPlan *p, Wiring *w, int from, int to, Wire wire) {
    if (w->count >= MAX_WIRES || !takes_input(p->cells[to].type)) return;
    int type = p->cells[from].type;
    if (wire.output == OUTPUT_NEAR && !has_output(type, wire.output)) wire.output = OUTPUT_ANGLE;  // makes the angle the likelier one of two
    if (!has_output(type, wire.output)) wire.output = OUTPUT_MAIN;
    if (!has_input(p->cells[to].type, wire.input)) wire.input = INPUT_MAIN;
    wire.from = (uint8_t)from;
    wire.to = (uint8_t)to;
    add_wire(w, wire);
}

static void read_cell(const Dna *d, int *at, BodyPlan *p, Wiring *w, uint32_t left_out) {
    int back = take(d, at, BACK_BITS), side = take(d, at, SIDE_BITS);
    int type = take(d, at, TYPE_BITS) % CELL_TYPE_COUNT, setting = take(d, at, SETTING_BITS);
    setting %= type == CELL_NEURON ? NEURON_FUNCTION_COUNT : type == CELL_EYE ? EYE_SETTINGS : type == CELL_MOUTH ? DIET_MAX + 1 : 4;
    int link = take(d, at, LINK_BITS);
    Wire wire = take_wire(d, at);
    if (*at > d->length || p->count >= MAX_BODY_CELLS || (left_out >> type & 1)) return;
    int x = 0, y = 0, base = 0, cell = p->count;
    if (cell > 0) {
        base = back < cell ? cell - 1 - back : 0;
        x = p->cells[base].x;
        y = p->cells[base].y;
        while (occupied(p, x, y)) {
            x += DX[side];
            y += DY[side];
        }
        if (abs(x) > MAX_OFFSET || abs(y) > MAX_OFFSET) return;
    }
    p->cells[p->count++] = (BodyCell){(int8_t)x, (int8_t)y, (uint8_t)type, (uint8_t)setting};
    if (cell == 0 || link < LINK_FROM_BASE) return;
    // If the cell at the end takes no connections, it goes the other way around
    bool to_base = link == LINK_TO_BASE;
    if (!takes_input(p->cells[to_base ? base : cell].type)) to_base = !to_base;
    add_connection(p, w, to_base ? cell : base, to_base ? base : cell, wire);
}

static void read_wire(const Dna *d, int *at, const BodyPlan *p, Wiring *w) {
    int from = take(d, at, END_BITS), to = take(d, at, END_BITS);
    Wire wire = take_wire(d, at);
    if (*at > d->length || p->count == 0) return;
    add_connection(p, w, p->count - 1 - from % p->count, p->count - 1 - to % p->count, wire);
}

void balance_weights(Wiring *w) {
    int sum[INPUT_COUNT][MAX_BODY_CELLS] = {0};
    for (int i = 0; i < w->count; i++) sum[w->wires[i].input][w->wires[i].to] += abs(w->wires[i].weight);
    for (int i = 0; i < w->count; i++)
        w->wires[i].weight = (int16_t)(w->wires[i].weight * WEIGHT_ONE / sum[w->wires[i].input][w->wires[i].to]);
}

void dna_read(const Dna *d, BodyPlan *plan, Wiring *wiring) { dna_read_without(d, plan, wiring, 0); }

void dna_read_without(const Dna *d, BodyPlan *plan, Wiring *wiring, uint32_t left_out) {
    *plan = (BodyPlan){0};
    *wiring = (Wiring){0};
    memcpy(plan->traits, d->traits, sizeof plan->traits);
    for (int at = 0; at + MARKER_BITS <= d->length;) {
        if (get_bits(d, at, MARKER_BITS) != MARKER) {
            at++;
            continue;
        }
        at += MARKER_BITS;
        if (take(d, &at, KIND_BITS) == GENE_WIRE) read_wire(d, &at, plan, wiring);
        else read_cell(d, &at, plan, wiring, left_out);
    }
    balance_weights(wiring);
}

// --- Write ----------------------------------------------------------------
static void start_gene(Dna *d, GeneKind kind) {
    append_bits(d, MARKER, MARKER_BITS);
    append_bits(d, kind, KIND_BITS);
}

Dna dna_random_body(uint64_t *rng, int cells, int wires, uint32_t types, bool links) {
    const uint32_t all = (1u << CELL_TYPE_COUNT) - 1, type_mask = ((1u << TYPE_BITS) - 1) << (BACK_BITS + SIDE_BITS);
    types &= all;
    int allowed = 0;
    for (int t = 0; t < CELL_TYPE_COUNT; t++) allowed += types >> t & 1;
    Dna d = dna_random(rng, 0);
    for (int i = 0; i < cells + wires; i++) {
        start_gene(&d, i < cells ? GENE_CELL : GENE_WIRE);
        uint32_t bits = rnd_u32(rng);
        if (i < cells && allowed && types != all) {  // the type is one of those allowed, each as likely
            int k = rnd_int(rng, allowed), type = 0;
            while (!(types >> type & 1) || k-- > 0) type++;
            bits = (bits & ~type_mask) | (uint32_t)type << (BACK_BITS + SIDE_BITS);
        }
        append_bits(&d, bits, i < cells ? BACK_BITS + SIDE_BITS + TYPE_BITS + SETTING_BITS : 2 * END_BITS);
        bits = rnd_u32(rng);
        if (i < cells && !links) bits &= ~((1u << LINK_BITS) - 1);  // LINK_NONE: the cell brings no connection
        append_bits(&d, bits, i < cells ? LINK_BITS + WIRE_BITS : WIRE_BITS);
    }
    return d;
}

Dna dna_write(const BodyPlan *plan, const Wiring *wiring) {
    Dna d = {0};
    memcpy(d.traits, plan->traits, sizeof d.traits);
    for (int i = 0; i < plan->count; i++) {
        const BodyCell *c = &plan->cells[i];
        int back = -1, side = 0;
        for (int b = 0; i > 0 && b < 1 << BACK_BITS && b < i; b++)
            for (int k = 0; k < 4; k++)
                if (plan->cells[i - 1 - b].x + DX[k] == c->x && plan->cells[i - 1 - b].y + DY[k] == c->y) {
                    back = b;
                    side = k;
                }
        if (i > 0 && back < 0) return (Dna){0};
        start_gene(&d, GENE_CELL);
        append_bits(&d, i > 0 ? back : 0, BACK_BITS);
        append_bits(&d, side, SIDE_BITS);
        append_bits(&d, c->type, TYPE_BITS);
        append_bits(&d, c->setting, SETTING_BITS);
        append_bits(&d, LINK_NONE, LINK_BITS + WIRE_BITS);  // all connections follow as genes of their own
    }
    for (int i = 0; i < wiring->count; i++) {
        const Wire *w = &wiring->wires[i];
        int most = (1 << WEIGHT_BITS) - 1;
        start_gene(&d, GENE_WIRE);
        append_bits(&d, plan->count - 1 - w->from, END_BITS);
        append_bits(&d, plan->count - 1 - w->to, END_BITS);
        append_bits(&d, (uint32_t)lroundf(((float)w->weight / WEIGHT_ONE + 1) * most / 2), WEIGHT_BITS);
        append_bits(&d, w->output, OUTPUT_BITS);
        append_bits(&d, w->input, INPUT_BITS);
    }
    return d;
}

float body_difference(const BodyPlan *a, const BodyPlan *b) {
    int extra[CELL_TYPE_COUNT][3] = {0};  // how many more of each kind a has than b
    const BodyPlan *plans[2] = {a, b};
    for (int p = 0; p < 2; p++)
        for (int k = 0; k < plans[p]->count; k++) {
            BodyCell c = plans[p]->cells[k];
            int kind = c.type == CELL_MOUTH ? (c.setting >= DIET_BOTH) + (c.setting >= DIET_ONLY_PREY) : c.type == CELL_EYE ? eye_sees(c.setting) : 0;
            extra[c.type][kind] += p ? -1 : 1;
        }
    int only_a = 0, larger = a->count > b->count ? a->count : b->count;
    for (int t = 0; t < CELL_TYPE_COUNT; t++)
        for (int k = 0; k < 3; k++)
            if (extra[t][k] > 0) only_a += extra[t][k];
    return larger ? 1 - (float)(a->count - only_a) / larger : 0;
}
