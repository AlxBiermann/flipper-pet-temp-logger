#pragma once
#include <storage/storage.h>
typedef enum { AdapterNoFault, AdapterPartialCopy, AdapterPartialWrite, AdapterSyncFailure, AdapterCloseFailure, AdapterReadFailure, AdapterRemoveFailure } AdapterFault;
Storage* store_adapter_alloc(void);
void store_adapter_free(Storage* storage);
void store_adapter_fault(Storage* storage, AdapterFault fault, const char* path, unsigned skip, bool disconnect);
void store_adapter_reconnect(Storage* storage);
void store_adapter_put(Storage* storage, const char* path, const char* bytes);
void store_adapter_mkdir(Storage* storage, const char* path);
size_t store_adapter_read(Storage* storage, const char* path, char* out, size_t capacity);
bool store_adapter_exists(Storage* storage, const char* path);
unsigned store_adapter_nonatomic_replacements(Storage* storage);
