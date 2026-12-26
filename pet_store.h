#pragma once
#include <storage/storage.h>
#include "pet_model.h"
#include "pet_history.h"
typedef enum { PetStoreOk, PetStoreMissing, PetStoreIo, PetStoreData, PetStoreConflict, PetStoreUncertain } PetStoreResult;
typedef struct { PetProfile items[6]; size_t count; bool has_more; } PetProfilePage;
/* Recovery must finish before listing or mutating profiles. Missing settings means first start. */
PetStoreResult pet_store_init(Storage* storage, bool* accepted);
PetStoreResult pet_store_accept(Storage* storage);
/* Six nearest IDs, always ascending. NULL cursor selects the first/last page;
 * otherwise cursor is exclusive. has_more is for the requested direction. */
PetStoreResult pet_store_list(Storage* storage, const char* cursor, bool previous, PetProfilePage* page);
PetStoreResult pet_store_get(Storage* storage, const char* id, PetProfile* profile);
PetStoreResult pet_store_create(Storage* storage, const PetProfile* profile);
PetStoreResult pet_store_update(Storage* storage, const PetProfile* profile);
PetStoreResult pet_store_delete(Storage* storage, const char* id);
/* Ok means write+sync+close succeeded. Io means no row was committed, or its
 * rollback was verified; the same pending reading may be retried. Uncertain
 * forbids retrying that pending reading: the UI must require history review. */
PetStoreResult pet_store_append(Storage* storage, const char* id, const PetReading* reading);
/* Caller initializes parser with its callback. Missing means no CSV; it is not
 * a read error. Ok may still set parser.data_error for malformed complete rows.
 * Data means an invalid header; Io must never be displayed as empty history. */
PetStoreResult pet_store_history(Storage* storage, const char* id, PetHistoryParser* parser);
bool pet_store_normalize_name(char name[23]);
