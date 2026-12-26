#include <assert.h>
#include <inttypes.h>
#include <limits.h>
#include <stdio.h>
#include <string.h>

#include "pet_fdxb.h"
#include "pet_temperature.h"

static void set_field(uint8_t data[11], size_t first, size_t count, uint64_t value) {
    for(size_t i = 0; i < count; ++i) {
        const size_t bit = first + i;
        const uint8_t mask = (uint8_t)(1U << (7 - bit % 8));
        data[bit / 8] = (uint8_t)((data[bit / 8] & (uint8_t)~mask) |
                                (((value >> i) & 1U) ? mask : 0));
    }
}

static uint32_t sensor_extension(uint8_t sensor) {
    uint32_t parity = 1;
    for(uint8_t bits = sensor; bits; bits >>= 1) parity ^= bits & 1U;
    return sensor | (parity << 8);
}

static void assert_identity(const PetChipData* chip) {
    assert(chip->country == 276);
    assert(chip->national == UINT64_C(123456789));
    assert(chip->animal);
    char id[17];
    const int length = snprintf(
        id, sizeof(id), "%03u%012" PRIu64, (unsigned)chip->country, chip->national);
    assert(length == 15);
    assert(strcmp(id, "276000123456789") == 0);
}

void test_pet_decoder(void) {
    const uint8_t fixture[11] = {
        0xA8, 0xB3, 0xDA, 0xE0, 0x00, 0xA2, 0x00, 0x01, 0x11, 0x80, 0x00};
    uint8_t data[11];
    PetChipData chip;
    assert(pet_fdxb_decode(fixture, sizeof(fixture), &chip));
    assert_identity(&chip);
    assert(chip.has_temperature);
    assert(chip.temperature_centi == 3844);
    assert(pet_temperature_display_deci(chip.temperature_centi) == 384);
    assert(pet_temperature_classify(PetSpeciesDog, chip.temperature_centi) ==
           PetTemperatureInRange);
    assert(pet_temperature_classify(PetSpeciesCat, chip.temperature_centi) ==
           PetTemperatureInRange);

    memcpy(data, fixture, sizeof(data));
    data[9] ^= 0x80; /* Logical extension parity bit 8. */
    assert(pet_fdxb_decode(data, sizeof(data), &chip));
    assert_identity(&chip);
    assert(!chip.has_temperature);

    for(size_t reserved = 9; reserved <= 11; ++reserved) {
        memcpy(data, fixture, sizeof(data));
        set_field(data, 64 + reserved, 1, 1);
        assert(pet_fdxb_decode(data, sizeof(data), &chip));
        assert_identity(&chip);
        assert(!chip.has_temperature);
    }

    memcpy(data, fixture, sizeof(data));
    memset(data + 8, 0, 3);
    assert(pet_fdxb_decode(data, sizeof(data), &chip));
    assert_identity(&chip);
    assert(!chip.has_temperature);

    assert(!pet_fdxb_decode(NULL, 11, &chip));
    assert(!pet_fdxb_decode(fixture, 11, NULL));
    assert(!pet_fdxb_decode(fixture, 0, &chip));
    assert(!pet_fdxb_decode(fixture, 10, &chip));
    assert(!pet_fdxb_decode(fixture, 12, &chip));

    /* Every sensor code must preserve the ID and obey the upstream conversion. */
    for(unsigned sensor = 0; sensor <= 255; ++sensor) {
        memcpy(data, fixture, sizeof(data));
        set_field(data, 64, 24, sensor_extension((uint8_t)sensor));
        assert(pet_fdxb_decode(data, sizeof(data), &chip));
        assert_identity(&chip);
        assert(chip.has_temperature);
        assert(chip.temperature_centi == (int32_t)(((210 + sensor) * 100 + 4) / 9));
        if(sensor == 0) assert(chip.temperature_centi == 2333);
        if(sensor == 255) assert(chip.temperature_centi == 5167);
    }

    memcpy(data, fixture, sizeof(data));
    set_field(data, 48, 1, 0);
    assert(pet_fdxb_decode(data, sizeof(data), &chip));
    assert_identity(&chip);
    assert(chip.has_temperature && chip.temperature_centi == 3844);
    set_field(data, 48, 1, 1);
    assert(pet_fdxb_decode(data, sizeof(data), &chip));
    assert_identity(&chip);
    assert(chip.has_temperature && chip.temperature_centi == 3844);
    set_field(data, 63, 1, 0);
    assert(pet_fdxb_decode(data, sizeof(data), &chip));
    assert(!chip.animal);
    assert(chip.country == 276 && chip.national == UINT64_C(123456789));
    assert(chip.has_temperature && chip.temperature_centi == 3844);

    /* Unreserved extension bits are not extra temperature restrictions. */
    memcpy(data, fixture, sizeof(data));
    set_field(data, 64 + 12, 12, 0xfff);
    assert(pet_fdxb_decode(data, sizeof(data), &chip));
    assert_identity(&chip);
    assert(chip.has_temperature && chip.temperature_centi == 3844);

    /* ID fields must retain their full 10-bit / 38-bit width. */
    set_field(data, 0, 38, (UINT64_C(1) << 38) - 1);
    set_field(data, 38, 10, 1023);
    assert(pet_fdxb_decode(data, sizeof(data), &chip));
    assert(chip.country == 1023);
    assert(chip.national == (UINT64_C(1) << 38) - 1);

    assert(pet_temperature_classify(PetSpeciesDog, 3740) == PetTemperatureLow);
    assert(pet_temperature_classify(PetSpeciesDog, 3750) == PetTemperatureInRange);
    assert(pet_temperature_classify(PetSpeciesDog, 3920) == PetTemperatureInRange);
    assert(pet_temperature_classify(PetSpeciesDog, 3930) == PetTemperatureHigh);
    assert(pet_temperature_classify(PetSpeciesCat, 3800) == PetTemperatureLow);
    assert(pet_temperature_classify(PetSpeciesCat, 3810) == PetTemperatureInRange);
    assert(pet_temperature_classify(PetSpeciesCat, 3920) == PetTemperatureInRange);
    assert(pet_temperature_classify(PetSpeciesCat, 3930) == PetTemperatureHigh);

    assert(pet_temperature_display_deci(3744) == 374);
    assert(pet_temperature_display_deci(3745) == 375);
    assert(pet_temperature_classify(PetSpeciesDog, 3744) == PetTemperatureLow);
    assert(pet_temperature_classify(PetSpeciesDog, 3745) == PetTemperatureInRange);
    assert(pet_temperature_display_deci(3804) == 380);
    assert(pet_temperature_display_deci(3805) == 381);
    assert(pet_temperature_classify(PetSpeciesCat, 3804) == PetTemperatureLow);
    assert(pet_temperature_classify(PetSpeciesCat, 3805) == PetTemperatureInRange);
    for(PetSpecies species = PetSpeciesDog; species <= PetSpeciesCat; ++species) {
        assert(pet_temperature_display_deci(3924) == 392);
        assert(pet_temperature_display_deci(3925) == 393);
        assert(pet_temperature_classify(species, 3924) == PetTemperatureInRange);
        assert(pet_temperature_classify(species, 3925) == PetTemperatureHigh);
    }

    const PetReading reading = {.timestamp = 1800000000, .temperature_centi = 3780};
    assert(pet_temperature_classify(PetSpeciesDog, reading.temperature_centi) ==
           PetTemperatureInRange);
    assert(pet_temperature_classify(PetSpeciesCat, reading.temperature_centi) ==
           PetTemperatureLow);
    assert(pet_temperature_display_deci(reading.temperature_centi) == 378);
    assert(pet_temperature_display_deci(0) == 0);
    assert(pet_temperature_display_deci(-4) == 0);
    assert(pet_temperature_display_deci(-5) == -1);
    assert(pet_temperature_display_deci(INT32_MAX) == 214748365);
    assert(pet_temperature_display_deci(INT32_MIN) == -214748365);
}
