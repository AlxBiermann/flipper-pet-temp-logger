#pragma once
#include <furi.h>
#include <storage/storage.h>
typedef struct FlipperFormat FlipperFormat;
FlipperFormat* flipper_format_file_alloc(Storage* storage);
void flipper_format_free(FlipperFormat* format);
void flipper_format_set_strict_mode(FlipperFormat* format, bool strict);
bool flipper_format_file_open_existing(FlipperFormat* format, const char* path);
bool flipper_format_file_open_always(FlipperFormat* format, const char* path);
bool flipper_format_file_close(FlipperFormat* format);
bool flipper_format_read_header(FlipperFormat* format, FuriString* type, uint32_t* version);
bool flipper_format_read_string(FlipperFormat* format, const char* key, FuriString* value);
bool flipper_format_read_bool(FlipperFormat* format, const char* key, bool* value, uint16_t count);
bool flipper_format_write_header_cstr(FlipperFormat* format, const char* type, uint32_t version);
bool flipper_format_write_string_cstr(FlipperFormat* format, const char* key, const char* value);
bool flipper_format_write_bool(FlipperFormat* format, const char* key, const bool* value, uint16_t count);
