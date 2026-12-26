#pragma once

#include <stdint.h>

#define PET_SIGNAL_MAX    5U
#define PET_SIGNAL_PHASES 16U

/* Half an FDX-B bit at the 125 kHz read carrier (16 carrier cycles). */
#define PET_SIGNAL_GRID_US 128U

/* Comparator edges per polarity, binned by their phase on the half-bit grid. */
typedef struct {
    uint32_t count[2][PET_SIGNAL_PHASES];
} PetSignalEdges;

/* A chip clocks its data from the carrier, so its edges share one phase; noise
 * spreads over all of them. Returns 0 without a chip, else 1 (barely above
 * noise) to PET_SIGNAL_MAX (decodable). Signal quality, not distance or RSSI. */
unsigned pet_signal_level(const PetSignalEdges* edges);
