#include "pet_signal.h"

#include <math.h>

/* A chip produces at least 390 edges per 100 ms; few edges align by chance. */
#define MIN_EDGES 120U
/* Noise measured on hardware stays below 0.14. */
#define MIN_COHERENCE  0.25f
#define COHERENCE_STEP 0.1f

/* cos(2 pi i / 16); the sine is the same table a quarter turn earlier. */
static const float phase_cos[PET_SIGNAL_PHASES] = {
    1.0f, 0.92388f, 0.70711f, 0.38268f, 0.0f, -0.38268f, -0.70711f, -0.92388f,
    -1.0f, -0.92388f, -0.70711f, -0.38268f, 0.0f, 0.38268f, 0.70711f, 0.92388f,
};

unsigned pet_signal_level(const PetSignalEdges* edges) {
    float aligned = 0.0f;
    uint32_t total = 0;
    /* An off-center comparator threshold shifts rising and falling edges apart,
     * so each polarity is measured against its own phase. */
    for(unsigned polarity = 0; polarity < 2; ++polarity) {
        float x = 0.0f;
        float y = 0.0f;
        for(unsigned i = 0; i < PET_SIGNAL_PHASES; ++i) {
            const uint32_t count = edges->count[polarity][i];
            x += (float)count * phase_cos[i];
            y += (float)count * phase_cos[(i + PET_SIGNAL_PHASES * 3 / 4) % PET_SIGNAL_PHASES];
            total += count;
        }
        aligned += sqrtf(x * x + y * y);
    }
    if(total < MIN_EDGES) return 0;
    const float coherence = aligned / (float)total;
    if(coherence < MIN_COHERENCE) return 0;
    const unsigned level = 1U + (unsigned)((coherence - MIN_COHERENCE) / COHERENCE_STEP);
    return level < PET_SIGNAL_MAX ? level : PET_SIGNAL_MAX;
}
