#pragma once

#include <stdbool.h>
#include <stdint.h>

typedef struct PetReader PetReader;

typedef struct {
    uint8_t data[11];
    uint32_t timestamp;
    bool clock_valid;
    bool data_valid;
} PetReadResult;

/* Lifecycle calls belong to the app thread. A restart cancels the previous scan. */
PetReader* pet_reader_alloc(void);
void pet_reader_start(PetReader* reader);
/* Delivers each completed scan once, after stopping and joining the worker. */
bool pet_reader_poll(PetReader* reader, PetReadResult* out);
/* Level 0..PET_SIGNAL_MAX over the time since the previous call. Call about
 * every 100 ms; independent of the one-shot completed reading. */
unsigned pet_reader_signal(PetReader* reader);
void pet_reader_cancel(PetReader* reader);
void pet_reader_free(PetReader* reader);

/* One local RTC snapshot; checks actual calendar days. On failure sets zero. */
bool pet_reader_clock(uint32_t* timestamp);
