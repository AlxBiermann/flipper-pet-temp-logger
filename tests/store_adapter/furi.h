#pragma once
#include <stddef.h>
typedef struct FuriString FuriString;
FuriString* furi_string_alloc(void);
void furi_string_free(FuriString* value);
const char* furi_string_get_cstr(const FuriString* value);
size_t furi_string_size(const FuriString* value);
