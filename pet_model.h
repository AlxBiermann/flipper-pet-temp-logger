#pragma once
#include <stdbool.h>
#include <stdint.h>
typedef enum { PetSpeciesDog, PetSpeciesCat } PetSpecies;
typedef enum { PetTemperatureLow, PetTemperatureInRange, PetTemperatureHigh } PetTemperatureStatus;
typedef struct { char name[23]; PetSpecies species; char chip_id[17]; } PetProfile;
typedef struct { uint32_t timestamp; int32_t temperature_centi; } PetReading;
typedef struct { uint16_t country; uint64_t national; bool animal; bool has_temperature; int32_t temperature_centi; } PetChipData;
