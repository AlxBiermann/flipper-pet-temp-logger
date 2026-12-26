#include "pet_store.h"
#include "store_adapter/store_adapter.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

#define ID "276000123456789"
#define ROOT "/data/pets/" ID
#define PROFILE ROOT "/profile.ff"
#define HISTORY ROOT "/history.csv"
#define STAGE ROOT ".new"
#define SETTINGS "/data/settings.ff"
#define SETTINGS_TEXT "Filetype: Pet Temp Settings\nVersion: 1\nDisclaimerAccepted: true\nComplete: true\n"
#define PROFILE_TEXT "Filetype: Pet Temp Profile\nVersion: 1\nName: Luna\nSpecies: cat\nChipId: " ID "\nComplete: true\n"
#define DELETE_TEXT "Filetype: Pet Temp Delete\nVersion: 1\nChipId: " ID "\nComplete: true\n"

static PetProfile luna(void) {
    PetProfile profile = {.name = "Luna", .species = PetSpeciesCat, .chip_id = ID};
    return profile;
}
static Storage* fresh(void) {
    Storage* storage = store_adapter_alloc();
    bool accepted = true;
    assert(pet_store_init(storage, &accepted) == PetStoreOk && !accepted);
    return storage;
}
static void create_luna(Storage* storage) {
    PetProfile profile = luna();
    assert(pet_store_create(storage, &profile) == PetStoreOk);
}
static void assert_luna(Storage* storage) {
    PetProfile profile;
    assert(pet_store_get(storage, ID, &profile) == PetStoreOk);
    assert(!strcmp(profile.name, "Luna") && profile.species == PetSpeciesCat);
}
static void assert_bytes(Storage* storage, const char* path, const char* expected) {
    char bytes[2048];
    store_adapter_read(storage, path, bytes, sizeof(bytes));
    assert(!strcmp(bytes, expected));
}
static uint64_t count_rows(Storage* storage, bool* data_error) {
    PetHistoryParser parser;
    pet_history_parser_init(&parser, NULL, NULL);
    assert(pet_store_history(storage, ID, &parser) == PetStoreOk);
    if(data_error) *data_error = parser.data_error;
    return parser.valid_rows;
}
static void settings_recovery(void) {
    Storage* storage = fresh();
    bool accepted;
    store_adapter_put(storage, SETTINGS ".tmp", SETTINGS_TEXT);
    assert(pet_store_init(storage, &accepted) == PetStoreOk && !accepted);
    assert(!store_adapter_exists(storage, SETTINGS));
    assert(pet_store_accept(storage) == PetStoreOk);
    assert(pet_store_init(storage, &accepted) == PetStoreOk && accepted);
    store_adapter_put(storage, SETTINGS ".bak", SETTINGS_TEXT);
    store_adapter_put(storage, SETTINGS, "Filetype: Pet Temp Settings\nVersion: 1\nDisclaimerAccepted: true\n");
    assert(pet_store_init(storage, &accepted) == PetStoreOk && accepted);
    assert_bytes(storage, SETTINGS, SETTINGS_TEXT);
    assert(!store_adapter_exists(storage, SETTINGS ".bak"));
    store_adapter_put(storage, SETTINGS, SETTINGS_TEXT "Unexpected: 1\n");
    assert(pet_store_init(storage, &accepted) == PetStoreData && !accepted);
    store_adapter_free(storage);
}
static void bounded_metadata(void) {
    Storage* storage = fresh();
    create_luna(storage);
    const char* corrupt[] = {
        "Filetype: Pet Temp Profile\nVersion: 1\nSpecies: cat\nName: Luna\nChipId: " ID "\nComplete: true\n",
        "Filetype: Pet Temp Profile\nVersion: 1\nName: Luna\nSpecies: cat\nChipId: 276000000000001\nComplete: true\n",
        "Filetype: Pet Temp Profile\nVersion: 1\nName: Luna\nSpecies: cat\nChipId: " ID "\nComplete: true",
        PROFILE_TEXT "Name: Other\n",
        "Filetype: Pet Temp Profile\nVersion: 1\nName: Luna\nSpecies: bird\nChipId: " ID "\nComplete: true\n",
        "Filetype: Pet Temp Profile\nVersion: 1\nName: Luna\nSpecies: cat\nChipId: " ID "\nComplete: false\n",
    };
    PetProfile profile;
    for(size_t i = 0; i < sizeof(corrupt) / sizeof(corrupt[0]); ++i) {
        store_adapter_put(storage, PROFILE, corrupt[i]);
        assert(pet_store_get(storage, ID, &profile) == PetStoreData);
    }
    char huge[600];
    memset(huge, 'A', sizeof(huge)); huge[sizeof(huge) - 2] = '\n'; huge[sizeof(huge) - 1] = '\0';
    store_adapter_put(storage, PROFILE, huge);
    assert(pet_store_get(storage, ID, &profile) == PetStoreData);
    char name[23] = "  Luna  ";
    assert(pet_store_normalize_name(name) && !strcmp(name, "Luna"));
    strcpy(name, "   "); assert(!pet_store_normalize_name(name));
    strcpy(name, "A\nB"); assert(!pet_store_normalize_name(name));
    memset(name, 'X', sizeof(name)); assert(!pet_store_normalize_name(name));
    store_adapter_free(storage);
}
static void update_copy_failures(void) {
    const char* failure_paths[] = {PROFILE ".bak", PROFILE};
    for(size_t i = 0; i < 2; ++i) {
        Storage* storage = fresh();
        create_luna(storage);
        store_adapter_put(storage, HISTORY, PET_HISTORY_CSV_HEADER "1800000000,38.44\n");
        PetProfile changed = luna();
        strcpy(changed.name, "Mila"); changed.species = PetSpeciesDog;
        store_adapter_fault(storage, AdapterPartialCopy, failure_paths[i], 0, false);
        assert(pet_store_update(storage, &changed) == PetStoreIo);
        bool accepted;
        assert(pet_store_init(storage, &accepted) == PetStoreOk);
        assert_luna(storage);
        assert_bytes(storage, HISTORY, PET_HISTORY_CSV_HEADER "1800000000,38.44\n");
        if(i == 1) assert(store_adapter_nonatomic_replacements(storage) >= 1);
        assert(pet_store_update(storage, &changed) == PetStoreOk);
        PetProfile actual;
        assert(pet_store_get(storage, ID, &actual) == PetStoreOk);
        assert(!strcmp(actual.name, "Mila") && actual.species == PetSpeciesDog);
        assert_bytes(storage, HISTORY, PET_HISTORY_CSV_HEADER "1800000000,38.44\n");
        store_adapter_free(storage);
    }
}
static void backup_recovery_survives_failed_restore(void) {
    Storage* storage = fresh();
    create_luna(storage);
    store_adapter_put(storage, PROFILE ".bak", PROFILE_TEXT);
    store_adapter_put(storage, PROFILE, "broken\n");
    store_adapter_fault(storage, AdapterPartialCopy, PROFILE, 0, false);
    bool accepted;
    assert(pet_store_init(storage, &accepted) == PetStoreIo);
    assert_bytes(storage, PROFILE ".bak", PROFILE_TEXT);
    assert(pet_store_init(storage, &accepted) == PetStoreOk);
    assert_luna(storage);
    store_adapter_free(storage);
}
static void creation_recovery_and_conflicts(void) {
    Storage* storage = fresh();
    PetProfile profile = luna();
    store_adapter_fault(storage, AdapterPartialCopy, PROFILE, 0, false);
    assert(pet_store_create(storage, &profile) == PetStoreIo);
    assert(store_adapter_exists(storage, STAGE "/profile.ff"));
    bool accepted;
    assert(pet_store_init(storage, &accepted) == PetStoreOk);
    assert_luna(storage);
    assert(!store_adapter_exists(storage, STAGE));
    assert(pet_store_create(storage, &profile) == PetStoreConflict);
    store_adapter_mkdir(storage, STAGE);
    store_adapter_put(storage, STAGE "/profile.ff", PROFILE_TEXT);
    assert(pet_store_init(storage, &accepted) == PetStoreOk);
    assert(!store_adapter_exists(storage, STAGE));
    store_adapter_mkdir(storage, STAGE);
    store_adapter_put(storage, STAGE "/profile.ff", "incomplete");
    assert(pet_store_init(storage, &accepted) == PetStoreOk);
    assert(!store_adapter_exists(storage, STAGE));
    store_adapter_mkdir(storage, STAGE);
    store_adapter_put(storage, STAGE "/profile.ff", PROFILE_TEXT);
    strcpy(profile.name, "Mila");
    assert(pet_store_update(storage, &profile) == PetStoreOk);
    assert(pet_store_init(storage, &accepted) == PetStoreConflict);
    assert(store_adapter_exists(storage, STAGE));
    store_adapter_free(storage);

    const char* protected_files[] = {HISTORY, PROFILE ".bak"};
    for(size_t i = 0; i < 2; ++i) {
        storage = fresh();
        store_adapter_mkdir(storage, ROOT);
        store_adapter_put(storage, PROFILE, "partial target\n");
        store_adapter_put(storage, protected_files[i], i == 0 ? PET_HISTORY_CSV_HEADER : PROFILE_TEXT);
        store_adapter_mkdir(storage, STAGE);
        store_adapter_put(storage, STAGE "/profile.ff", PROFILE_TEXT);
        assert(pet_store_init(storage, &accepted) == PetStoreConflict);
        assert_bytes(storage, PROFILE, "partial target\n");
        assert(store_adapter_exists(storage, STAGE));
        store_adapter_free(storage);
    }
}
static void paging_and_numeric_order(void) {
    Storage* storage = fresh();
    for(unsigned i = 13; i > 0; --i) {
        PetProfile profile = {.name = "Same name", .species = PetSpeciesDog};
        snprintf(profile.chip_id, sizeof(profile.chip_id), "276%012u", i);
        assert(pet_store_create(storage, &profile) == PetStoreOk);
    }
    PetProfile wide = {.name = "Wide country", .species = PetSpeciesCat, .chip_id = "1000000000000001"};
    assert(pet_store_create(storage, &wide) == PetStoreOk);
    PetProfilePage page;
    assert(pet_store_list(storage, NULL, false, &page) == PetStoreOk);
    assert(page.count == 6 && page.has_more);
    assert(!strcmp(page.items[0].chip_id, "276000000000001"));
    assert(!strcmp(page.items[5].chip_id, "276000000000006"));
    char cursor[17]; strcpy(cursor, page.items[5].chip_id);
    assert(pet_store_list(storage, cursor, false, &page) == PetStoreOk);
    assert(page.count == 6 && page.has_more);
    assert(!strcmp(page.items[0].chip_id, "276000000000007"));
    strcpy(cursor, page.items[5].chip_id);
    assert(pet_store_list(storage, cursor, false, &page) == PetStoreOk);
    assert(page.count == 2 && !page.has_more);
    assert(!strcmp(page.items[1].chip_id, wide.chip_id));
    strcpy(cursor, page.items[0].chip_id);
    assert(pet_store_list(storage, cursor, true, &page) == PetStoreOk);
    assert(page.count == 6 && page.has_more);
    assert(!strcmp(page.items[0].chip_id, "276000000000007"));
    assert(!strcmp(page.items[5].chip_id, "276000000000012"));
    strcpy(cursor, page.items[0].chip_id);
    assert(pet_store_list(storage, cursor, true, &page) == PetStoreOk);
    assert(page.count == 6 && !page.has_more && !strcmp(page.items[0].chip_id, "276000000000001"));
    store_adapter_free(storage);
}
static void history_stream_and_tail(void) {
    Storage* storage = fresh();
    create_luna(storage);
    PetHistoryParser parser;
    pet_history_parser_init(&parser, NULL, NULL);
    assert(pet_store_history(storage, ID, &parser) == PetStoreMissing);
    PetReading reading = {.timestamp = 1800000000, .temperature_centi = 3844};
    assert(pet_store_append(storage, ID, &reading) == PetStoreOk);
    assert_bytes(storage, HISTORY, PET_HISTORY_CSV_HEADER "1800000000,38.44\n");
    store_adapter_put(storage, HISTORY, PET_HISTORY_CSV_HEADER "1800000000,38.44\nbad,row\n1800000001,39");
    bool damaged;
    assert(count_rows(storage, &damaged) == 1 && damaged);
    ++reading.timestamp;
    assert(pet_store_append(storage, ID, &reading) == PetStoreOk);
    assert_bytes(storage, HISTORY, PET_HISTORY_CSV_HEADER "1800000000,38.44\nbad,row\n1800000001,38.44\n");
    assert(count_rows(storage, &damaged) == 2 && damaged);
    store_adapter_fault(storage, AdapterReadFailure, HISTORY, 0, false);
    pet_history_parser_init(&parser, NULL, NULL);
    assert(pet_store_history(storage, ID, &parser) == PetStoreIo);
    store_adapter_put(storage, HISTORY, "wrong,header\n1800000000,38.44\n");
    assert(pet_store_append(storage, ID, &reading) == PetStoreData);
    assert_bytes(storage, HISTORY, "wrong,header\n1800000000,38.44\n");
    store_adapter_free(storage);
}
static void append_rollback_and_uncertainty(void) {
    AdapterFault failures[] = {AdapterPartialWrite, AdapterSyncFailure, AdapterCloseFailure};
    for(size_t i = 0; i < sizeof(failures) / sizeof(failures[0]); ++i) {
        Storage* storage = fresh();
        create_luna(storage);
        store_adapter_put(storage, HISTORY, PET_HISTORY_CSV_HEADER "1800000000,38.44\n");
        PetReading reading = {.timestamp = 1800000001, .temperature_centi = 3900};
        store_adapter_fault(storage, failures[i], HISTORY, 0, false);
        assert(pet_store_append(storage, ID, &reading) == PetStoreIo);
        assert_bytes(storage, HISTORY, PET_HISTORY_CSV_HEADER "1800000000,38.44\n");
        assert(pet_store_append(storage, ID, &reading) == PetStoreOk);
        assert(count_rows(storage, NULL) == 2);
        store_adapter_free(storage);
    }
    Storage* storage = fresh();
    create_luna(storage);
    store_adapter_put(storage, HISTORY, PET_HISTORY_CSV_HEADER "1800000000,38.44\n");
    PetReading reading = {.timestamp = 1800000001, .temperature_centi = 3900};
    store_adapter_fault(storage, AdapterPartialWrite, HISTORY, 0, true);
    assert(pet_store_append(storage, ID, &reading) == PetStoreUncertain);
    store_adapter_reconnect(storage);
    assert(count_rows(storage, NULL) == 1);
    /* The app owns the no-retry transition; this test deliberately does not
     * append that pending measurement again after Uncertain. */
    store_adapter_free(storage);
}
static void interrupted_header_installation(void) {
    Storage* storage = fresh();
    create_luna(storage);
    PetReading reading = {.timestamp = 1800000000, .temperature_centi = 3844};
    store_adapter_fault(storage, AdapterPartialCopy, HISTORY, 0, false);
    assert(pet_store_append(storage, ID, &reading) == PetStoreIo);
    assert(pet_store_append(storage, ID, &reading) == PetStoreData);
    PetHistoryParser parser;
    pet_history_parser_init(&parser, NULL, NULL);
    assert(pet_store_history(storage, ID, &parser) == PetStoreData);
    assert(parser.valid_rows == 0);
    store_adapter_free(storage);
}
static void tombstone_recovery(void) {
    Storage* storage = fresh();
    create_luna(storage);
    PetProfile other = {.name = "Dog", .species = PetSpeciesDog, .chip_id = "276000000000001"};
    assert(pet_store_create(storage, &other) == PetStoreOk);
    store_adapter_put(storage, HISTORY, PET_HISTORY_CSV_HEADER "1800000000,38.44\n");
    store_adapter_fault(storage, AdapterRemoveFailure, HISTORY, 0, false);
    assert(pet_store_delete(storage, ID) == PetStoreIo);
    assert_bytes(storage, ROOT "/delete.ff", DELETE_TEXT);
    PetProfile output;
    assert(pet_store_get(storage, ID, &output) == PetStoreMissing);
    PetProfile profile = luna();
    assert(pet_store_create(storage, &profile) == PetStoreConflict);
    bool accepted;
    assert(pet_store_init(storage, &accepted) == PetStoreOk);
    assert(!store_adapter_exists(storage, ROOT));
    assert(pet_store_get(storage, other.chip_id, &output) == PetStoreOk);
    assert(pet_store_create(storage, &profile) == PetStoreOk);
    store_adapter_put(storage, ROOT "/delete.ff", "Filetype: Pet Temp Delete\nVersion: 1\nChipId: " ID "\n");
    assert(pet_store_init(storage, &accepted) == PetStoreData);
    assert_bytes(storage, PROFILE, PROFILE_TEXT);
    assert(pet_store_delete(storage, ID) == PetStoreData);
    store_adapter_free(storage);

    storage = fresh();
    create_luna(storage);
    store_adapter_mkdir(storage, STAGE);
    store_adapter_put(storage, STAGE "/profile.ff", PROFILE_TEXT);
    store_adapter_put(storage, ROOT "/delete.ff", DELETE_TEXT);
    assert(pet_store_init(storage, &accepted) == PetStoreOk);
    assert(!store_adapter_exists(storage, ROOT) && !store_adapter_exists(storage, STAGE));
    store_adapter_mkdir(storage, ROOT); /* Crash after removing the tombstone. */
    assert(pet_store_init(storage, &accepted) == PetStoreOk);
    assert(!store_adapter_exists(storage, ROOT));
    store_adapter_free(storage);
}
static void computer_files_are_ignored(void) {
    Storage* storage = fresh();
    create_luna(storage);
    store_adapter_put(storage, "/data/pets/.DS_Store", "x");
    store_adapter_put(storage, "/data/pets/._" ID, "x");
    store_adapter_mkdir(storage, "/data/pets/.Trashes");
    bool accepted;
    assert(pet_store_init(storage, &accepted) == PetStoreOk);
    PetProfilePage page;
    assert(pet_store_list(storage, NULL, false, &page) == PetStoreOk);
    assert(page.count == 1 && !strcmp(page.items[0].chip_id, ID));
    store_adapter_put(storage, "/data/pets/unexpected", "x");
    assert(pet_store_init(storage, &accepted) == PetStoreData);
    store_adapter_free(storage);
}
int main(void) {
    computer_files_are_ignored();
    settings_recovery();
    bounded_metadata();
    update_copy_failures();
    backup_recovery_survives_failed_restore();
    creation_recovery_and_conflicts();
    paging_and_numeric_order();
    history_stream_and_tail();
    append_rollback_and_uncertainty();
    interrupted_header_installation();
    tombstone_recovery();
    puts("pet_store: recovery, paging and injected storage failures passed");
    return 0;
}
