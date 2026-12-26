#include "pet_temperature.h"

int32_t pet_temperature_display_deci(int32_t temperature_centi) {
    /* Division first avoids overflow even at the limits of int32_t. */
    const int32_t whole = temperature_centi / 10;
    const int32_t remainder = temperature_centi % 10;
    return whole + (remainder >= 5) - (remainder <= -5);
}

PetTemperatureStatus pet_temperature_classify(PetSpecies species, int32_t temperature_centi) {
    const int32_t displayed = pet_temperature_display_deci(temperature_centi);
    const int32_t lower = species == PetSpeciesCat ? 381 : 375;
    if(displayed < lower) return PetTemperatureLow;
    if(displayed > 392) return PetTemperatureHigh;
    return PetTemperatureInRange;
}
