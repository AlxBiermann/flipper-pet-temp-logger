#include "pet_fdxb.h"

/* Dictionary bits are MSB-first; each numeric field is transmitted LSB-first. */
static uint64_t pet_fdxb_field(const uint8_t* data, size_t first, size_t count) {
    uint64_t value = 0;
    for(size_t i = 0; i < count; ++i) {
        const size_t bit = first + i;
        value |= (uint64_t)((data[bit / 8] >> (7 - bit % 8)) & 1U) << i;
    }
    return value;
}

bool pet_fdxb_decode(const uint8_t* data, size_t size, PetChipData* out) {
    if(!data || !out || size != 11) return false;

    out->national = pet_fdxb_field(data, 0, 38);
    out->country = (uint16_t)pet_fdxb_field(data, 38, 10);
    out->animal = pet_fdxb_field(data, 63, 1) != 0;
    out->has_temperature = false;
    out->temperature_centi = 0;

    const uint32_t extension = (uint32_t)pet_fdxb_field(data, 64, 24);
    const uint32_t sensor = extension & 0xffU;
    uint32_t odd_parity = 1;
    for(uint32_t bits = sensor; bits; bits >>= 1) {
        odd_parity ^= bits & 1U;
    }
    if(((extension >> 8) & 1U) == odd_parity && (extension & 0xe00U) == 0) {
        out->has_temperature = true;
        out->temperature_centi = (int32_t)(((210U + sensor) * 100U + 4U) / 9U);
    }
    return true;
}
