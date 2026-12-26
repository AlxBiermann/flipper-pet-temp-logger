#pragma once

#include "pet_model.h"

/* Round hundredths to tenths; half steps round away from zero. */
int32_t pet_temperature_display_deci(int32_t temperature_centi);

/* Compare the displayed value with adult rectal reference ranges, not a diagnosis. */
PetTemperatureStatus pet_temperature_classify(PetSpecies species, int32_t temperature_centi);
