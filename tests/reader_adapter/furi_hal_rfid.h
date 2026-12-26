#pragma once
#include <stdbool.h>
typedef void (*FuriHalRfidCompCallback)(bool level, void* context);
void furi_hal_rfid_comp_set_callback(FuriHalRfidCompCallback callback, void* context);
