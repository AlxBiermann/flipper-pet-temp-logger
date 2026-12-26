#include <assert.h>
#include <string.h>

#include "pet_signal.h"

/* 100 ms of FDX-B edges: each lands on the half-bit grid, displaced by up to
 * +-jitter us. The threshold moves rising edges later and falling ones earlier. */
static unsigned chip_level(unsigned count, unsigned phase, unsigned jitter, unsigned skew) {
    PetSignalEdges edges;
    memset(&edges, 0, sizeof(edges));
    uint32_t random = 1;
    for(unsigned i = 0; i < count; ++i) {
        random = random * 1664525U + 1013904223U;
        const unsigned offset = (random >> 16) % (2 * jitter + 1);
        const unsigned polarity = i & 1U;
        const unsigned time = 4 * PET_SIGNAL_GRID_US + phase + offset - jitter +
                              (polarity ? skew : 0U - skew);
        ++edges.count[polarity][time % PET_SIGNAL_GRID_US / (PET_SIGNAL_GRID_US / PET_SIGNAL_PHASES)];
    }
    return pet_signal_level(&edges);
}

static void test_pet_signal(void) {
    /* The phase is arbitrary: it depends on when the timer was started. */
    for(unsigned phase = 0; phase < PET_SIGNAL_GRID_US; ++phase) {
        assert(chip_level(400, phase, 5, 0) == PET_SIGNAL_MAX);
        assert(chip_level(400, phase, 5, 32) == PET_SIGNAL_MAX);
    }
    /* Cleaner edges never lower the level, and every level is reachable. */
    unsigned seen = 0;
    unsigned previous = PET_SIGNAL_MAX;
    for(unsigned jitter = 0; jitter <= PET_SIGNAL_GRID_US / 2; ++jitter) {
        const unsigned level = chip_level(20000, 0, jitter, 0);
        assert(level <= previous);
        previous = level;
        seen |= 1U << level;
    }
    assert(previous == 0 && seen == (1U << (PET_SIGNAL_MAX + 1)) - 1);
    /* Silence and a few stray edges are not a chip, however well they align. */
    assert(chip_level(0, 0, 0, 0) == 0);
    assert(chip_level(60, 0, 0, 0) == 0);
}
