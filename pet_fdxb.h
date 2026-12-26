#pragma once

#include <stddef.h>
#include <stdint.h>

#include "pet_model.h"

/* Decode an official FDX-B dictionary payload, not a raw RF frame. */
bool pet_fdxb_decode(const uint8_t* data, size_t size, PetChipData* out);
