#include <furi.h>
#include <flipper_format/flipper_format.h>
#include "pet_store.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define PETS_PATH APP_DATA_PATH("pets")
#define SETTINGS_PATH APP_DATA_PATH("settings.ff")
#define META_LIMIT 512U
#define PATH_CAPACITY 96U

typedef enum { MetaSettings, MetaProfile, MetaDelete } MetaKind;

static PetStoreResult fs_result(FS_Error error) {
    if(error == FSE_OK) return PetStoreOk;
    return error == FSE_NOT_EXIST ? PetStoreMissing : PetStoreIo;
}

static bool valid_id(const char* id) {
    if(!id) return false;
    size_t length = strlen(id);
    if(length != 15 && length != 16) return false;
    uint32_t country = 0;
    uint64_t national = 0;
    for(size_t i = 0; i < length; ++i) {
        if(id[i] < '0' || id[i] > '9') return false;
        if(i < length - 12) country = country * 10 + (unsigned)(id[i] - '0');
        else national = national * 10 + (unsigned)(id[i] - '0');
    }
    return country <= 1023 && (length == 15 || country >= 1000) &&
           national <= UINT64_C(274877906943);
}

bool pet_store_normalize_name(char name[23]) {
    if(!name) return false;
    size_t length = 0;
    while(length < 23 && name[length]) {
        if((unsigned char)name[length] < 32 || (unsigned char)name[length] > 126) return false;
        ++length;
    }
    if(length == 23) return false;
    while(length && name[length - 1] == ' ') --length;
    size_t start = 0;
    while(start < length && name[start] == ' ') ++start;
    if(start == length) return false;
    memmove(name, name + start, length - start);
    name[length - start] = '\0';
    return true;
}

static bool valid_profile(const PetProfile* profile) {
    if(!profile || !memchr(profile->chip_id, '\0', sizeof(profile->chip_id)) ||
       !valid_id(profile->chip_id) ||
       (profile->species != PetSpeciesDog && profile->species != PetSpeciesCat)) return false;
    char name[23];
    memcpy(name, profile->name, sizeof(name));
    return pet_store_normalize_name(name) && strcmp(name, profile->name) == 0;
}

static void pet_path(char* out, const char* id, bool staging, const char* file) {
    snprintf(out, PATH_CAPACITY, PETS_PATH "/%s%s%s%s", id, staging ? ".new" : "", file ? "/" : "", file ? file : "");
}

static void suffix_path(char* out, const char* path, const char* suffix) {
    snprintf(out, PATH_CAPACITY, "%s%s", path, suffix);
}

static PetStoreResult remove_if_present(Storage* storage, const char* path) {
    FS_Error error = storage_common_remove(storage, path);
    return error == FSE_NOT_EXIST ? PetStoreOk : fs_result(error);
}

static PetStoreResult ensure_directory(Storage* storage, const char* path) {
    FS_Error error = storage_common_mkdir(storage, path);
    if(error == FSE_OK) return PetStoreOk;
    if(error != FSE_EXIST) return PetStoreIo;
    FileInfo info;
    error = storage_common_stat(storage, path, &info);
    if(error != FSE_OK) return PetStoreIo;
    return file_info_is_dir(&info) ? PetStoreOk : PetStoreData;
}

static PetStoreResult sync_path(Storage* storage, const char* path) {
    File* file = storage_file_alloc(storage);
    bool ok = storage_file_open(file, path, FSAM_READ_WRITE, FSOM_OPEN_EXISTING);
    if(ok) ok = storage_file_sync(file);
    bool closed = storage_file_close(file);
    storage_file_free(file);
    return ok && closed ? PetStoreOk : PetStoreIo;
}

static const char* meta_type(MetaKind kind) {
    if(kind == MetaSettings) return "Pet Temp Settings";
    return kind == MetaProfile ? "Pet Temp Profile" : "Pet Temp Delete";
}

static size_t meta_text(char* out, size_t capacity, MetaKind kind, const PetProfile* profile) {
    int size;
    if(kind == MetaSettings) {
        size = snprintf(out, capacity, "Filetype: Pet Temp Settings\nVersion: 1\nDisclaimerAccepted: true\nComplete: true\n");
    } else if(kind == MetaDelete) {
        size = snprintf(out, capacity, "Filetype: Pet Temp Delete\nVersion: 1\nChipId: %s\nComplete: true\n", profile->chip_id);
    } else {
        size = snprintf(out, capacity, "Filetype: Pet Temp Profile\nVersion: 1\nName: %s\nSpecies: %s\nChipId: %s\nComplete: true\n", profile->name, profile->species == PetSpeciesDog ? "dog" : "cat", profile->chip_id);
    }
    return size > 0 && (size_t)size < capacity ? (size_t)size : 0;
}

/* The byte bound precedes FlipperFormat's dynamic strings. Canonical comparison
 * also rejects duplicate/extra fields, extra values, CRLF and trailing garbage. */
static PetStoreResult meta_read(Storage* storage, const char* path, MetaKind kind, const char* id, PetProfile* out) {
    FileInfo info;
    PetStoreResult result = fs_result(storage_common_stat(storage, path, &info));
    if(result != PetStoreOk) return result;
    if(file_info_is_dir(&info) || !info.size || info.size > META_LIMIT) return PetStoreData;
    char bytes[META_LIMIT + 1];
    File* file = storage_file_alloc(storage);
    bool ok = storage_file_open(file, path, FSAM_READ, FSOM_OPEN_EXISTING);
    if(ok) ok = storage_file_read(file, bytes, (size_t)info.size) == info.size && storage_file_get_error(file) == FSE_OK;
    bool closed = storage_file_close(file);
    storage_file_free(file);
    if(!ok || !closed) return PetStoreIo;
    if(bytes[info.size - 1] != '\n' || memchr(bytes, '\0', (size_t)info.size)) return PetStoreData;
    bytes[info.size] = '\0';

    PetProfile profile = {0};
    FuriString* value = furi_string_alloc();
    FlipperFormat* format = flipper_format_file_alloc(storage);
    flipper_format_set_strict_mode(format, true);
    uint32_t version = 0;
    bool complete = false;
    bool opened = flipper_format_file_open_existing(format, path);
    ok = opened && flipper_format_read_header(format, value, &version) && version == 1 && strcmp(furi_string_get_cstr(value), meta_type(kind)) == 0;
    if(ok && kind == MetaSettings) {
        bool accepted = false;
        ok = flipper_format_read_bool(format, "DisclaimerAccepted", &accepted, 1) && accepted;
    }
    if(ok && kind == MetaProfile) {
        ok = flipper_format_read_string(format, "Name", value) && furi_string_size(value) < sizeof(profile.name);
        if(ok) strcpy(profile.name, furi_string_get_cstr(value));
        if(ok) ok = flipper_format_read_string(format, "Species", value);
        if(ok) {
            const char* species = furi_string_get_cstr(value);
            if(strcmp(species, "dog") == 0) profile.species = PetSpeciesDog;
            else if(strcmp(species, "cat") == 0) profile.species = PetSpeciesCat;
            else ok = false;
        }
    }
    if(ok && kind != MetaSettings) {
        ok = flipper_format_read_string(format, "ChipId", value) && furi_string_size(value) < sizeof(profile.chip_id);
        if(ok) {
            strcpy(profile.chip_id, furi_string_get_cstr(value));
            ok = valid_id(profile.chip_id) && strcmp(profile.chip_id, id) == 0;
        }
        if(ok && kind == MetaProfile) ok = valid_profile(&profile);
    }
    if(ok) ok = flipper_format_read_bool(format, "Complete", &complete, 1) && complete;
    closed = flipper_format_file_close(format);
    flipper_format_free(format);
    furi_string_free(value);
    if(!opened || !closed) return PetStoreIo;
    if(!ok) return PetStoreData;
    char canonical[256];
    size_t size = meta_text(canonical, sizeof(canonical), kind, &profile);
    if(size != info.size || memcmp(bytes, canonical, size) != 0) return PetStoreData;
    if(out) *out = profile;
    return PetStoreOk;
}

static PetStoreResult meta_write(Storage* storage, const char* path, MetaKind kind, const PetProfile* profile) {
    FlipperFormat* format = flipper_format_file_alloc(storage);
    bool yes = true;
    bool ok = flipper_format_file_open_always(format, path) && flipper_format_write_header_cstr(format, meta_type(kind), 1);
    if(ok && kind == MetaSettings) ok = flipper_format_write_bool(format, "DisclaimerAccepted", &yes, 1);
    if(ok && kind == MetaProfile) {
        ok = flipper_format_write_string_cstr(format, "Name", profile->name) &&
             flipper_format_write_string_cstr(format, "Species", profile->species == PetSpeciesDog ? "dog" : "cat");
    }
    if(ok && kind != MetaSettings) ok = flipper_format_write_string_cstr(format, "ChipId", profile->chip_id);
    if(ok) ok = flipper_format_write_bool(format, "Complete", &yes, 1);
    bool closed = flipper_format_file_close(format);
    flipper_format_free(format);
    if(!ok || !closed) return PetStoreIo;
    PetStoreResult result = sync_path(storage, path);
    if(result == PetStoreOk) result = meta_read(storage, path, kind, profile ? profile->chip_id : NULL, NULL);
    return result;
}

/* SDK copy does not expose destination close failure. Explicitly sync the
 * copied file, then validate it before it can replace a committed generation. */
static PetStoreResult meta_copy(Storage* storage, const char* from, const char* to, MetaKind kind, const char* id) {
    PetStoreResult result = remove_if_present(storage, to);
    if(result != PetStoreOk) return result;
    if(storage_common_copy(storage, from, to) != FSE_OK) return PetStoreIo;
    result = sync_path(storage, to);
    if(result == PetStoreOk) result = meta_read(storage, to, kind, id, NULL);
    return result;
}

static PetStoreResult meta_recover(Storage* storage, const char* path, MetaKind kind, const char* id, PetProfile* out) {
    char backup[PATH_CAPACITY];
    char temporary[PATH_CAPACITY];
    suffix_path(backup, path, ".bak");
    suffix_path(temporary, path, ".tmp");
    PetStoreResult main_result = meta_read(storage, path, kind, id, out);
    if(main_result == PetStoreIo) return main_result;
    if(main_result == PetStoreOk) {
        PetStoreResult result = remove_if_present(storage, backup);
        if(result == PetStoreOk) result = remove_if_present(storage, temporary);
        return result;
    }
    PetStoreResult backup_result = meta_read(storage, backup, kind, id, NULL);
    if(backup_result == PetStoreIo) return backup_result;
    if(backup_result == PetStoreOk) {
        PetStoreResult result = meta_copy(storage, backup, path, kind, id);
        if(result == PetStoreOk) result = meta_read(storage, path, kind, id, out);
        if(result == PetStoreOk) result = remove_if_present(storage, backup);
        if(result == PetStoreOk) result = remove_if_present(storage, temporary);
        return result;
    }
    if(main_result == PetStoreMissing && backup_result == PetStoreMissing) {
        /* A temp file is never evidence of acknowledged consent. */
        PetStoreResult result = remove_if_present(storage, temporary);
        return result == PetStoreOk ? PetStoreMissing : result;
    }
    return PetStoreData;
}

static PetStoreResult meta_replace(Storage* storage, const char* path, MetaKind kind, const PetProfile* profile) {
    char temporary[PATH_CAPACITY];
    char backup[PATH_CAPACITY];
    suffix_path(temporary, path, ".tmp");
    suffix_path(backup, path, ".bak");
    const char* id = profile ? profile->chip_id : NULL;
    PetStoreResult old = meta_read(storage, path, kind, id, NULL);
    if(old == PetStoreIo) return old;
    if(old == PetStoreData && kind != MetaSettings) return old;
    PetStoreResult result = meta_write(storage, temporary, kind, profile);
    if(result != PetStoreOk) return result;
    if(old == PetStoreOk) {
        result = meta_copy(storage, path, backup, kind, id);
        if(result != PetStoreOk) return result;
    }
    /* 1.4.3 rename is REMOVE destination, COPY, REMOVE source, not atomic. */
    if(storage_common_rename(storage, temporary, path) != FSE_OK) return PetStoreIo;
    result = sync_path(storage, path);
    if(result == PetStoreOk) result = meta_read(storage, path, kind, id, NULL);
    if(result == PetStoreOk) result = remove_if_present(storage, backup);
    return result;
}

static bool profile_equal(const PetProfile* a, const PetProfile* b) {
    return a->species == b->species && strcmp(a->name, b->name) == 0 && strcmp(a->chip_id, b->chip_id) == 0;
}

/* Enumerate afresh after every mutation, rather than relying on a FAT directory
 * iterator while its entries are deleted. Only one filename is retained. */
static PetStoreResult next_directory(Storage* storage, const char* cursor, char out[21]) {
    File* directory = storage_file_alloc(storage);
    bool opened = storage_dir_open(directory, PETS_PATH);
    PetStoreResult result = opened ? PetStoreMissing : PetStoreIo;
    out[0] = '\0';
    if(opened) {
        char name[256];
        FileInfo info;
        while(storage_dir_read(directory, &info, name, sizeof(name))) {
            if(name[0] == '.') continue; /* .DS_Store, ._*: left by a computer. */
            size_t length = strlen(name);
            bool staging = length > 4 && strcmp(name + length - 4, ".new") == 0;
            char id[17];
            size_t id_length = staging ? length - 4 : length;
            if(id_length >= sizeof(id)) { result = PetStoreData; break; }
            memcpy(id, name, id_length);
            id[id_length] = '\0';
            if(!file_info_is_dir(&info) || !valid_id(id)) { result = PetStoreData; break; }
            if(strcmp(name, cursor) > 0 && (!out[0] || strcmp(name, out) < 0)) {
                strcpy(out, name);
                result = PetStoreOk;
            }
        }
        if(result != PetStoreData && storage_file_get_error(directory) != FSE_NOT_EXIST) result = PetStoreIo;
    }
    bool closed = storage_dir_close(directory);
    storage_file_free(directory);
    return closed ? result : PetStoreIo;
}

/* Confirmed deletion owns every regular file in this app-private directory.
 * Unexpected nonempty subdirectories are not recursively destroyed. */
static PetStoreResult clear_directory(Storage* storage, const char* path, bool keep_tombstone) {
    for(;;) {
        File* directory = storage_file_alloc(storage);
        bool opened = storage_dir_open(directory, path);
        PetStoreResult result = opened ? PetStoreOk : fs_result(storage_file_get_error(directory));
        char name[256] = {0};
        bool found = false;
        if(opened) {
            while(storage_dir_read(directory, NULL, name, sizeof(name))) {
                if(keep_tombstone && strcmp(name, "delete.ff") == 0) continue;
                found = true;
                break;
            }
            if(!found && storage_file_get_error(directory) != FSE_NOT_EXIST) result = PetStoreIo;
        }
        bool closed = storage_dir_close(directory);
        storage_file_free(directory);
        if(result == PetStoreMissing) return PetStoreOk;
        if(result != PetStoreOk || !closed) return PetStoreIo;
        if(!found) break;
        char child[PATH_CAPACITY + 256];
        snprintf(child, sizeof(child), "%s/%s", path, name);
        result = remove_if_present(storage, child);
        if(result != PetStoreOk) return result;
    }
    if(keep_tombstone) {
        char marker[PATH_CAPACITY];
        snprintf(marker, sizeof(marker), "%s/delete.ff", path);
        PetStoreResult result = remove_if_present(storage, marker);
        if(result != PetStoreOk) return result;
    }
    return remove_if_present(storage, path);
}

static PetStoreResult finish_delete(Storage* storage, const char* id) {
    char path[PATH_CAPACITY];
    pet_path(path, id, true, NULL);
    PetStoreResult result = clear_directory(storage, path, false);
    if(result != PetStoreOk) return result;
    pet_path(path, id, false, NULL);
    return clear_directory(storage, path, true);
}

static PetStoreResult recover_staging(Storage* storage, const char* id) {
    char stage[PATH_CAPACITY];
    char target[PATH_CAPACITY];
    PetProfile proposed;
    pet_path(stage, id, true, "profile.ff");
    PetStoreResult result = meta_read(storage, stage, MetaProfile, id, &proposed);
    if(result == PetStoreIo) return result;
    if(result != PetStoreOk) {
        pet_path(stage, id, true, NULL);
        return clear_directory(storage, stage, false);
    }
    pet_path(target, id, false, "profile.ff");
    PetProfile existing;
    result = meta_read(storage, target, MetaProfile, id, &existing);
    if(result == PetStoreIo) return result;
    if(result == PetStoreOk) {
        if(!profile_equal(&proposed, &existing)) return PetStoreConflict;
    } else {
        const char* protected_files[] = {"history.csv", "profile.ff.bak", "delete.ff"};
        for(size_t i = 0; i < sizeof(protected_files) / sizeof(protected_files[0]); ++i) {
            char path[PATH_CAPACITY];
            pet_path(path, id, false, protected_files[i]);
            PetStoreResult present = fs_result(storage_common_stat(storage, path, NULL));
            if(present == PetStoreOk) return PetStoreConflict;
            if(present != PetStoreMissing) return present;
        }
        char directory[PATH_CAPACITY];
        pet_path(directory, id, false, NULL);
        result = ensure_directory(storage, directory);
        if(result != PetStoreOk) return result;
        result = meta_copy(storage, stage, target, MetaProfile, id);
        if(result != PetStoreOk) return result;
    }
    pet_path(stage, id, true, NULL);
    return clear_directory(storage, stage, false);
}

static PetStoreResult recover_pets(Storage* storage) {
    /* Tombstones win, including over a leftover staging directory. Then finish
     * confirmed creates, and only then diagnose incomplete target profiles. */
    for(unsigned pass = 0; pass < 3; ++pass) {
        char cursor[21] = {0};
        char entry[21];
        for(;;) {
            PetStoreResult result = next_directory(storage, cursor, entry);
            if(result == PetStoreMissing) break;
            if(result != PetStoreOk) return result;
            strcpy(cursor, entry);
            size_t length = strlen(entry);
            bool staging = length > 4 && strcmp(entry + length - 4, ".new") == 0;
            if(staging) entry[length - 4] = '\0';
            if(pass == 1 && staging) {
                result = recover_staging(storage, entry);
            } else if(pass == 0 && !staging) {
                char path[PATH_CAPACITY];
                pet_path(path, entry, false, "delete.ff");
                result = meta_read(storage, path, MetaDelete, entry, NULL);
                if(result == PetStoreOk) result = finish_delete(storage, entry);
                else if(result == PetStoreMissing) result = PetStoreOk;
            } else if(pass == 2 && !staging) {
                char path[PATH_CAPACITY];
                pet_path(path, entry, false, "profile.ff");
                result = meta_recover(storage, path, MetaProfile, entry, NULL);
                if(result == PetStoreMissing) {
                    /* The only safe missing-profile cleanup is an empty dir,
                     * including a power loss after removing a tombstone. */
                    pet_path(path, entry, false, NULL);
                    result = fs_result(storage_common_remove(storage, path));
                    if(result != PetStoreOk) result = PetStoreData;
                }
            }
            if(result != PetStoreOk) return result;
        }
    }
    return PetStoreOk;
}

PetStoreResult pet_store_init(Storage* storage, bool* accepted) {
    if(!storage || !accepted) return PetStoreData;
    *accepted = false;
    /* APP_DATA_PATH("") ends in '/', which FatFS mkdir rejects. */
    PetStoreResult result = ensure_directory(storage, STORAGE_APP_DATA_PATH_PREFIX);
    if(result == PetStoreOk) result = ensure_directory(storage, PETS_PATH);
    if(result == PetStoreOk) result = recover_pets(storage);
    if(result != PetStoreOk) return result;
    result = meta_recover(storage, SETTINGS_PATH, MetaSettings, NULL, NULL);
    if(result == PetStoreMissing) return PetStoreOk;
    if(result == PetStoreOk) *accepted = true;
    return result;
}

PetStoreResult pet_store_accept(Storage* storage) {
    if(!storage) return PetStoreData;
    return meta_replace(storage, SETTINGS_PATH, MetaSettings, NULL);
}

PetStoreResult pet_store_get(Storage* storage, const char* id, PetProfile* profile) {
    if(!storage || !valid_id(id) || !profile) return PetStoreData;
    char path[PATH_CAPACITY];
    pet_path(path, id, false, "delete.ff");
    PetStoreResult result = meta_read(storage, path, MetaDelete, id, NULL);
    if(result == PetStoreOk) return PetStoreMissing;
    if(result != PetStoreMissing) return result;
    pet_path(path, id, false, "profile.ff");
    return meta_recover(storage, path, MetaProfile, id, profile);
}

static int id_compare(const char* a, const char* b) {
    size_t al = strlen(a), bl = strlen(b);
    if(al != bl) return al < bl ? -1 : 1;
    return strcmp(a, b);
}

PetStoreResult pet_store_list(Storage* storage, const char* cursor, bool previous, PetProfilePage* page) {
    if(!storage || !page || (cursor && !valid_id(cursor))) return PetStoreData;
    memset(page, 0, sizeof(*page));
    File* directory = storage_file_alloc(storage);
    bool opened = storage_dir_open(directory, PETS_PATH);
    PetStoreResult result = opened ? PetStoreOk : PetStoreIo;
    if(opened) {
        char name[256];
        FileInfo info;
        while(storage_dir_read(directory, &info, name, sizeof(name))) {
            if(name[0] == '.') continue; /* .DS_Store, ._*: left by a computer. */
            size_t length = strlen(name);
            if(length > 4 && strcmp(name + length - 4, ".new") == 0) continue;
            if(!file_info_is_dir(&info) || !valid_id(name)) { result = PetStoreData; break; }
            if(cursor) {
                int order = id_compare(name, cursor);
                if(previous ? order >= 0 : order <= 0) continue;
            }
            PetProfile profile;
            result = pet_store_get(storage, name, &profile);
            if(result == PetStoreMissing) { result = PetStoreOk; continue; }
            if(result != PetStoreOk) break;
            size_t position = 0;
            while(position < page->count) {
                int order = id_compare(page->items[position].chip_id, profile.chip_id);
                if(previous ? order < 0 : order > 0) break;
                ++position;
            }
            if(page->count == 6) page->has_more = true;
            if(position < 6) {
                if(page->count < 6) ++page->count;
                for(size_t i = page->count - 1; i > position; --i) page->items[i] = page->items[i - 1];
                page->items[position] = profile;
            }
        }
        if(result == PetStoreOk && storage_file_get_error(directory) != FSE_NOT_EXIST) result = PetStoreIo;
    }
    bool closed = storage_dir_close(directory);
    storage_file_free(directory);
    if(!closed) result = PetStoreIo;
    if(result != PetStoreOk) { memset(page, 0, sizeof(*page)); return result; }
    if(previous) {
        for(size_t i = 0; i < page->count / 2; ++i) {
            PetProfile swap = page->items[i];
            page->items[i] = page->items[page->count - i - 1];
            page->items[page->count - i - 1] = swap;
        }
    }
    return PetStoreOk;
}

PetStoreResult pet_store_create(Storage* storage, const PetProfile* profile) {
    if(!storage || !valid_profile(profile)) return PetStoreData;
    char path[PATH_CAPACITY];
    pet_path(path, profile->chip_id, false, NULL);
    PetStoreResult result = fs_result(storage_common_stat(storage, path, NULL));
    bool target_exists = result == PetStoreOk;
    if(result != PetStoreOk && result != PetStoreMissing) return result;
    pet_path(path, profile->chip_id, true, NULL);
    result = fs_result(storage_common_stat(storage, path, NULL));
    if(result == PetStoreOk) {
        char staged_path[PATH_CAPACITY];
        PetProfile staged;
        pet_path(staged_path, profile->chip_id, true, "profile.ff");
        result = meta_read(storage, staged_path, MetaProfile, profile->chip_id, &staged);
        if(result == PetStoreOk) {
            if(!profile_equal(profile, &staged)) return PetStoreConflict;
            return recover_staging(storage, profile->chip_id);
        }
        if(result == PetStoreIo) return result;
        if(target_exists) return PetStoreConflict;
        result = clear_directory(storage, path, false);
    } else if(result == PetStoreMissing) result = PetStoreOk;
    if(result != PetStoreOk) return result;
    if(target_exists) return PetStoreConflict;
    result = ensure_directory(storage, path);
    if(result != PetStoreOk) return result;
    pet_path(path, profile->chip_id, true, "profile.ff");
    result = meta_write(storage, path, MetaProfile, profile);
    if(result != PetStoreOk) return result;
    return recover_staging(storage, profile->chip_id);
}

PetStoreResult pet_store_update(Storage* storage, const PetProfile* profile) {
    if(!storage || !valid_profile(profile)) return PetStoreData;
    PetProfile current;
    PetStoreResult result = pet_store_get(storage, profile->chip_id, &current);
    if(result != PetStoreOk) return result;
    char path[PATH_CAPACITY];
    pet_path(path, profile->chip_id, false, "profile.ff");
    return meta_replace(storage, path, MetaProfile, profile);
}

PetStoreResult pet_store_delete(Storage* storage, const char* id) {
    if(!storage || !valid_id(id)) return PetStoreData;
    char path[PATH_CAPACITY];
    pet_path(path, id, false, "delete.ff");
    PetStoreResult result = meta_read(storage, path, MetaDelete, id, NULL);
    if(result == PetStoreOk) return finish_delete(storage, id);
    if(result != PetStoreMissing) return result;
    PetProfile profile;
    result = pet_store_get(storage, id, &profile);
    if(result != PetStoreOk) return result;
    /* Failed/incomplete tombstones are deliberately not treated as consent. */
    result = meta_write(storage, path, MetaDelete, &profile);
    if(result != PetStoreOk) return result;
    return finish_delete(storage, id);
}

static PetStoreResult stream_history(File* file, PetHistoryParser* parser) {
    uint64_t remaining = storage_file_size(file);
    if(storage_file_get_error(file) != FSE_OK) return PetStoreIo;
    uint8_t buffer[256];
    while(remaining) {
        size_t size = remaining < sizeof(buffer) ? (size_t)remaining : sizeof(buffer);
        if(storage_file_read(file, buffer, size) != size || storage_file_get_error(file) != FSE_OK) return PetStoreIo;
        pet_history_parser_feed(parser, buffer, size);
        remaining -= size;
    }
    pet_history_parser_finish(parser);
    return parser->header_error ? PetStoreData : PetStoreOk;
}

PetStoreResult pet_store_history(Storage* storage, const char* id, PetHistoryParser* parser) {
    if(!storage || !valid_id(id) || !parser || parser->finished || parser->offset) return PetStoreData;
    PetProfile profile;
    PetStoreResult result = pet_store_get(storage, id, &profile);
    if(result != PetStoreOk) return result;
    char path[PATH_CAPACITY];
    pet_path(path, id, false, "history.csv");
    File* file = storage_file_alloc(storage);
    bool opened = storage_file_open(file, path, FSAM_READ, FSOM_OPEN_EXISTING);
    if(opened) result = stream_history(file, parser);
    else result = fs_result(storage_file_get_error(file));
    bool closed = storage_file_close(file);
    storage_file_free(file);
    return !opened || closed ? result : PetStoreIo;
}

static PetStoreResult create_history(Storage* storage, const char* path) {
    char temporary[PATH_CAPACITY];
    suffix_path(temporary, path, ".tmp");
    File* file = storage_file_alloc(storage);
    bool ok = storage_file_open(file, temporary, FSAM_READ_WRITE, FSOM_CREATE_ALWAYS);
    const size_t size = sizeof(PET_HISTORY_CSV_HEADER) - 1;
    if(ok) ok = storage_file_write(file, PET_HISTORY_CSV_HEADER, size) == size && storage_file_sync(file);
    bool closed = storage_file_close(file);
    storage_file_free(file);
    if(!ok || !closed) return PetStoreIo;
    file = storage_file_alloc(storage);
    ok = storage_file_open(file, temporary, FSAM_READ, FSOM_OPEN_EXISTING);
    PetHistoryParser parser;
    pet_history_parser_init(&parser, NULL, NULL);
    PetStoreResult result = ok ? stream_history(file, &parser) : PetStoreIo;
    if(result == PetStoreOk && (parser.offset != size || parser.valid_rows || parser.data_error)) result = PetStoreData;
    closed = storage_file_close(file);
    storage_file_free(file);
    if(result != PetStoreOk || !closed) return !closed ? PetStoreIo : result;
    if(storage_common_rename(storage, temporary, path) != FSE_OK) return PetStoreIo;
    return sync_path(storage, path);
}

/* No successful rollback is inferred from write failure. Reopen, truncate,
 * sync, close and verify the exact old length before permitting a retry. */
static bool rollback_history(Storage* storage, const char* path, uint32_t old_size) {
    File* file = storage_file_alloc(storage);
    bool ok = storage_file_open(file, path, FSAM_READ_WRITE, FSOM_OPEN_EXISTING);
    if(ok) ok = storage_file_size(file) >= old_size && storage_file_get_error(file) == FSE_OK;
    if(ok) ok = storage_file_seek(file, old_size, true) && storage_file_truncate(file) && storage_file_sync(file);
    bool closed = storage_file_close(file);
    storage_file_free(file);
    if(!ok || !closed) return false;
    FileInfo info;
    return storage_common_stat(storage, path, &info) == FSE_OK && !file_info_is_dir(&info) && info.size == old_size;
}

PetStoreResult pet_store_append(Storage* storage, const char* id, const PetReading* reading) {
    if(!storage || !valid_id(id) || !reading) return PetStoreData;
    char row[PET_HISTORY_LINE_MAX + 1];
    size_t row_size = pet_history_format_reading(reading, row, sizeof(row));
    if(!row_size) return PetStoreData;
    PetProfile profile;
    PetStoreResult result = pet_store_get(storage, id, &profile);
    if(result != PetStoreOk) return result;
    char path[PATH_CAPACITY];
    pet_path(path, id, false, "history.csv");
    FileInfo info;
    result = fs_result(storage_common_stat(storage, path, &info));
    if(result == PetStoreMissing) result = create_history(storage, path);
    else if(result == PetStoreOk && file_info_is_dir(&info)) result = PetStoreData;
    if(result != PetStoreOk) return result;

    File* file = storage_file_alloc(storage);
    bool opened = storage_file_open(file, path, FSAM_READ_WRITE, FSOM_OPEN_EXISTING);
    PetHistoryParser parser;
    pet_history_parser_init(&parser, NULL, NULL);
    result = opened ? stream_history(file, &parser) : PetStoreIo;
    if(result == PetStoreOk && parser.last_complete_offset > UINT32_MAX - row_size) result = PetStoreData;
    if(result != PetStoreOk) {
        bool closed = storage_file_close(file);
        storage_file_free(file);
        return closed ? result : PetStoreIo;
    }
    uint32_t old_size = (uint32_t)parser.last_complete_offset;
    bool ok = storage_file_seek(file, old_size, true);
    if(!ok) {
        storage_file_close(file);
        storage_file_free(file);
        return PetStoreIo; /* No bytes have been changed. */
    }
    if(parser.incomplete_tail) ok = storage_file_truncate(file) && storage_file_sync(file);
    if(ok) ok = storage_file_write(file, row, row_size) == row_size && storage_file_sync(file);
    bool closed = storage_file_close(file);
    storage_file_free(file);
    if(ok && closed) return PetStoreOk;
    return rollback_history(storage, path, old_size) ? PetStoreIo : PetStoreUncertain;
}
