#include "dna.h"
#include "random.h"

#include <stdbool.h>
#include <stdlib.h>

// --- Format ---------------------------------------------------------------
// Genes can start anywhere. Reading moves along the string until it meets MARKER, takes the gene
// that follows, and goes on behind it. Everything in between is ignored, and bits missing at the
// end count as 0, so there is no such thing as invalid DNA.
#define MARKER 1u  // the bits 1000 in the order of the string
#define MARKER_BITS 4
#define KIND_BITS 2   // GeneKind
// A cell gene. The cell is attached to one that came shortly before it, so a copied piece of DNA
// makes a copied piece of body.
#define BACK_BITS 3   // how many cells back
#define SIDE_BITS 2   // on which side; if it is taken, the cell moves on in that direction
#define TYPE_BITS 4   // CellType
#define DIR_BITS 2
// A trait gene. If a trait is set several times, the last one counts.
#define TRAIT_BITS 2
#define VALUE_BITS 6

typedef enum { GENE_CELL, GENE_TRAIT, GENE_KIND_COUNT } GeneKind;

static const float TRAIT_DEFAULTS[TRAIT_COUNT] = {[TRAIT_DIVIDE_AT] = 0.75f, [TRAIT_PUSH] = 1.0f};

#define MAX_OFFSET 7   // body extent on the lattice
#define MAX_PIECE 64   // longest piece of DNA that a mutation adds or loses, in bits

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
    return d;
}

// Knows nothing about genes. Gaining and losing are equally likely, so length has no built-in trend.
void dna_mutate(uint64_t *rng, Dna *dna) {
    if (dna->length < 2) return;
    int change = rnd_int(rng, 3);
    if (change == 0) {
        int at = rnd_int(rng, dna->length);
        dna->words[at >> 5] ^= 1u << (at & 31);
        return;
    }
    int size = 1 + rnd_int(rng, MAX_PIECE);
    if (size >= dna->length) size = dna->length - 1;
    int at = rnd_int(rng, dna->length - size + 1);
    Dna result = {0};
    append_piece(&result, dna, 0, at);
    if (change == 1) {  // lose a piece
        append_piece(&result, dna, at + size, dna->length - at - size);
    } else {            // gain one: either new, or copied from somewhere else in the DNA
        Dna piece = dna_random(rng, size);
        if (rnd_int(rng, 2)) append_piece(&result, &piece, 0, size);
        else append_piece(&result, dna, rnd_int(rng, dna->length - size + 1), size);
        append_piece(&result, dna, at, dna->length - at);
    }
    *dna = result;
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

static void read_cell(const Dna *d, int *at, BodyPlan *p) {
    int back = take(d, at, BACK_BITS), side = take(d, at, SIDE_BITS);
    int type = take(d, at, TYPE_BITS) % CELL_TYPE_COUNT, dir = take(d, at, DIR_BITS);
    if (p->count >= MAX_BODY_CELLS) return;
    int x = 0, y = 0;
    if (p->count > 0) {
        const BodyCell *base = &p->cells[back < p->count ? p->count - 1 - back : 0];
        x = base->x;
        y = base->y;
        while (occupied(p, x, y)) {
            x += DX[side];
            y += DY[side];
        }
        if (abs(x) > MAX_OFFSET || abs(y) > MAX_OFFSET) return;
    }
    p->cells[p->count++] = (BodyCell){(int8_t)x, (int8_t)y, (uint8_t)type, (uint8_t)dir};
}

BodyPlan dna_read(const Dna *d) {
    BodyPlan p = {0};
    for (int t = 0; t < TRAIT_COUNT; t++) p.traits[t] = TRAIT_DEFAULTS[t];
    for (int at = 0; at + MARKER_BITS <= d->length;) {
        if (get_bits(d, at, MARKER_BITS) != MARKER) {
            at++;
            continue;
        }
        at += MARKER_BITS;
        if (take(d, &at, KIND_BITS) % GENE_KIND_COUNT == GENE_CELL) {
            read_cell(d, &at, &p);
        } else {
            int trait = take(d, &at, TRAIT_BITS) % TRAIT_COUNT;
            p.traits[trait] = (float)take(d, &at, VALUE_BITS) / ((1 << VALUE_BITS) - 1);
        }
    }
    return p;
}
