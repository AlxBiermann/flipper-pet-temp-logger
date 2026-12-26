/* Test-only SDK boundary adapter. Files live on a private real filesystem.
 * In particular rename uses destination deletion + partial-capable copy +
 * source deletion, never POSIX rename. This tests the production state machine,
 * not FatFS, firmware FlipperFormat parsing, or physical power-loss durability. */
#define _POSIX_C_SOURCE 200809L
#ifdef __APPLE__
#define _DARWIN_C_SOURCE
#endif
#include "store_adapter.h"
#include <flipper_format/flipper_format.h>
#include <assert.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

struct Storage {
    char root[256];
    AdapterFault fault;
    char fault_path[128];
    unsigned skip;
    bool disconnect;
    bool offline;
    unsigned replacements;
    unsigned handles;
};
struct File {
    Storage* storage;
    int fd;
    DIR* directory;
    FS_Error error;
    char path[128];
};
struct FuriString { char bytes[513]; };
struct FlipperFormat { File* file; bool strict; };

static FS_Error error_code(void) {
    if(errno == ENOENT) return FSE_NOT_EXIST;
    if(errno == EEXIST) return FSE_EXIST;
    return FSE_DENIED;
}
static void real_path(Storage* storage, const char* path, char out[512]) {
    assert(path[0] == '/' && strstr(path, "..") == NULL);
    assert(snprintf(out, 512, "%s%s", storage->root, path) < 512);
}
static bool fault(Storage* storage, AdapterFault kind, const char* path) {
    if(storage->fault != kind || strcmp(storage->fault_path, path) != 0) return false;
    if(storage->skip) { --storage->skip; return false; }
    storage->fault = AdapterNoFault;
    if(storage->disconnect) storage->offline = true;
    return true;
}
static void remove_tree(const char* path) {
    DIR* directory = opendir(path);
    if(!directory) { assert(unlink(path) == 0); return; }
    struct dirent* entry;
    while((entry = readdir(directory))) {
        if(!strcmp(entry->d_name, ".") || !strcmp(entry->d_name, "..")) continue;
        char child[1024];
        assert(snprintf(child, sizeof(child), "%s/%s", path, entry->d_name) < (int)sizeof(child));
        remove_tree(child);
    }
    assert(closedir(directory) == 0);
    assert(rmdir(path) == 0);
}
Storage* store_adapter_alloc(void) {
    Storage* storage = calloc(1, sizeof(*storage));
    assert(storage);
    strcpy(storage->root, "/tmp/pet-store-XXXXXX");
    assert(mkdtemp(storage->root));
    return storage;
}
void store_adapter_free(Storage* storage) {
    assert(storage->handles == 0);
    remove_tree(storage->root);
    free(storage);
}
void store_adapter_fault(Storage* storage, AdapterFault kind, const char* path, unsigned skip, bool disconnect) {
    assert(strlen(path) < sizeof(storage->fault_path));
    storage->fault = kind;
    strcpy(storage->fault_path, path);
    storage->skip = skip;
    storage->disconnect = disconnect;
}
void store_adapter_reconnect(Storage* storage) { storage->offline = false; storage->fault = AdapterNoFault; }
unsigned store_adapter_nonatomic_replacements(Storage* storage) { return storage->replacements; }
bool file_info_is_dir(const FileInfo* info) { return (info->flags & 1) != 0; }
File* storage_file_alloc(Storage* storage) {
    File* file = calloc(1, sizeof(*file));
    assert(file);
    file->storage = storage;
    file->fd = -1;
    ++storage->handles;
    return file;
}
void storage_file_free(File* file) {
    assert(file->fd == -1 && file->directory == NULL);
    --file->storage->handles;
    free(file);
}
bool storage_file_open(File* file, const char* path, FS_AccessMode access, FS_OpenMode mode) {
    assert(file->fd == -1 && !file->directory);
    assert(strlen(path) < sizeof(file->path));
    strcpy(file->path, path);
    if(file->storage->offline) { file->error = FSE_NOT_READY; return false; }
    int flags = access == FSAM_READ ? O_RDONLY : access == FSAM_WRITE ? O_WRONLY : O_RDWR;
    if(mode == FSOM_CREATE_ALWAYS) flags |= O_CREAT | O_TRUNC;
    if(mode == FSOM_CREATE_NEW) flags |= O_CREAT | O_EXCL;
    if(mode == FSOM_OPEN_ALWAYS || mode == FSOM_OPEN_APPEND) flags |= O_CREAT;
    char actual[512];
    real_path(file->storage, path, actual);
    file->fd = open(actual, flags, 0600);
    file->error = file->fd < 0 ? error_code() : FSE_OK;
    if(file->fd >= 0 && mode == FSOM_OPEN_APPEND) assert(lseek(file->fd, 0, SEEK_END) >= 0);
    return file->fd >= 0;
}
bool storage_file_close(File* file) {
    bool injected = fault(file->storage, AdapterCloseFailure, file->path);
    bool ok = file->fd >= 0 && close(file->fd) == 0;
    file->fd = -1;
    return ok && !injected && !file->storage->offline;
}
size_t storage_file_read(File* file, void* bytes, size_t size) {
    if(file->storage->offline || fault(file->storage, AdapterReadFailure, file->path)) { file->error = FSE_NOT_READY; return 0; }
    ssize_t count = read(file->fd, bytes, size);
    file->error = count < 0 ? error_code() : FSE_OK;
    return count < 0 ? 0 : (size_t)count;
}
size_t storage_file_write(File* file, const void* bytes, size_t size) {
    if(file->storage->offline) { file->error = FSE_NOT_READY; return 0; }
    bool partial = fault(file->storage, AdapterPartialWrite, file->path);
    ssize_t count = write(file->fd, bytes, partial ? size / 2 : size);
    file->error = partial || count < 0 ? FSE_INTERNAL : FSE_OK;
    return count < 0 ? 0 : (size_t)count;
}
bool storage_file_sync(File* file) {
    if(file->storage->offline || fault(file->storage, AdapterSyncFailure, file->path)) { file->error = FSE_NOT_READY; return false; }
    bool ok = fsync(file->fd) == 0;
    file->error = ok ? FSE_OK : error_code();
    return ok;
}
bool storage_file_seek(File* file, uint32_t offset, bool from_start) {
    bool ok = !file->storage->offline && lseek(file->fd, offset, from_start ? SEEK_SET : SEEK_CUR) >= 0;
    file->error = ok ? FSE_OK : FSE_NOT_READY;
    return ok;
}
bool storage_file_truncate(File* file) {
    bool ok = !file->storage->offline && ftruncate(file->fd, lseek(file->fd, 0, SEEK_CUR)) == 0;
    file->error = ok ? FSE_OK : FSE_NOT_READY;
    return ok;
}
uint64_t storage_file_size(File* file) {
    struct stat info;
    bool ok = !file->storage->offline && fstat(file->fd, &info) == 0;
    file->error = ok ? FSE_OK : FSE_NOT_READY;
    return ok ? (uint64_t)info.st_size : 0;
}
FS_Error storage_file_get_error(File* file) { return file->error; }
FS_Error storage_common_stat(Storage* storage, const char* path, FileInfo* info) {
    if(storage->offline) return FSE_NOT_READY;
    char actual[512];
    real_path(storage, path, actual);
    struct stat value;
    if(stat(actual, &value) != 0) return error_code();
    if(info) { info->flags = S_ISDIR(value.st_mode) ? 1 : 0; info->size = (uint64_t)value.st_size; }
    return FSE_OK;
}
FS_Error storage_common_mkdir(Storage* storage, const char* path) {
    if(storage->offline) return FSE_NOT_READY;
    /* Firmware 1.4.3/FatFS rejects a directory-creation path ending in '/'. */
    size_t length = strlen(path);
    if(length && path[length - 1] == '/') return FSE_INVALID_NAME;
    char actual[512];
    real_path(storage, path, actual);
    return mkdir(actual, 0700) == 0 ? FSE_OK : error_code();
}
FS_Error storage_common_remove(Storage* storage, const char* path) {
    if(storage->offline || fault(storage, AdapterRemoveFailure, path)) return FSE_NOT_READY;
    FileInfo info;
    FS_Error error = storage_common_stat(storage, path, &info);
    if(error != FSE_OK) return error;
    char actual[512];
    real_path(storage, path, actual);
    int result = file_info_is_dir(&info) ? rmdir(actual) : unlink(actual);
    return result == 0 ? FSE_OK : error_code();
}
bool storage_dir_open(File* file, const char* path) {
    assert(strlen(path) < sizeof(file->path));
    strcpy(file->path, path);
    if(file->storage->offline) { file->error = FSE_NOT_READY; return false; }
    char actual[512];
    real_path(file->storage, path, actual);
    file->directory = opendir(actual);
    file->error = file->directory ? FSE_OK : error_code();
    return file->directory != NULL;
}
bool storage_dir_close(File* file) {
    bool ok = file->directory && closedir(file->directory) == 0;
    file->directory = NULL;
    return ok && !file->storage->offline;
}
bool storage_dir_read(File* file, FileInfo* info, char* name, uint16_t capacity) {
    if(file->storage->offline) { file->error = FSE_NOT_READY; return false; }
    struct dirent* entry;
    while((entry = readdir(file->directory))) {
        if(!strcmp(entry->d_name, ".") || !strcmp(entry->d_name, "..")) continue;
        if(name) { assert(strlen(entry->d_name) < capacity); strcpy(name, entry->d_name); }
        char child[512];
        assert(snprintf(child, sizeof(child), "%s/%s", file->path, entry->d_name) < (int)sizeof(child));
        file->error = storage_common_stat(file->storage, child, info);
        return file->error == FSE_OK;
    }
    file->error = FSE_NOT_EXIST;
    return false;
}
FS_Error storage_common_copy(Storage* storage, const char* from, const char* to) {
    File* source = storage_file_alloc(storage);
    File* target = storage_file_alloc(storage);
    bool ok = storage_file_open(source, from, FSAM_READ, FSOM_OPEN_EXISTING) && storage_file_open(target, to, FSAM_WRITE, FSOM_CREATE_NEW);
    bool partial = ok && fault(storage, AdapterPartialCopy, to);
    if(ok) {
        char bytes[512];
        ssize_t count;
        while((count = read(source->fd, bytes, sizeof(bytes))) > 0) {
            size_t amount = partial ? (size_t)count / 2 : (size_t)count;
            ok = write(target->fd, bytes, amount) == (ssize_t)amount;
            if(partial || !ok) break;
        }
        if(count < 0 || partial) ok = false;
    }
    storage_file_close(source);
    storage_file_close(target);
    storage_file_free(source);
    storage_file_free(target);
    return ok ? FSE_OK : FSE_INTERNAL;
}
FS_Error storage_common_rename(Storage* storage, const char* from, const char* to) {
    if(storage_common_stat(storage, to, NULL) == FSE_OK) {
        ++storage->replacements;
        FS_Error result = storage_common_remove(storage, to);
        if(result != FSE_OK) return result;
    }
    FS_Error result = storage_common_copy(storage, from, to);
    if(result == FSE_OK) result = storage_common_remove(storage, from);
    return result;
}
void store_adapter_put(Storage* storage, const char* path, const char* bytes) {
    File* file = storage_file_alloc(storage);
    assert(storage_file_open(file, path, FSAM_READ_WRITE, FSOM_CREATE_ALWAYS));
    size_t size = strlen(bytes);
    assert(storage_file_write(file, bytes, size) == size);
    assert(storage_file_sync(file));
    assert(storage_file_close(file));
    storage_file_free(file);
}
void store_adapter_mkdir(Storage* storage, const char* path) {
    FS_Error result = storage_common_mkdir(storage, path);
    assert(result == FSE_OK || result == FSE_EXIST);
}
size_t store_adapter_read(Storage* storage, const char* path, char* out, size_t capacity) {
    File* file = storage_file_alloc(storage);
    assert(storage_file_open(file, path, FSAM_READ, FSOM_OPEN_EXISTING));
    uint64_t size = storage_file_size(file);
    assert(size < capacity);
    assert(storage_file_read(file, out, (size_t)size) == size);
    out[size] = '\0';
    assert(storage_file_close(file));
    storage_file_free(file);
    return (size_t)size;
}
bool store_adapter_exists(Storage* storage, const char* path) { return storage_common_stat(storage, path, NULL) == FSE_OK; }
FuriString* furi_string_alloc(void) { FuriString* value = calloc(1, sizeof(*value)); assert(value); return value; }
void furi_string_free(FuriString* value) { free(value); }
const char* furi_string_get_cstr(const FuriString* value) { return value->bytes; }
size_t furi_string_size(const FuriString* value) { return strlen(value->bytes); }
FlipperFormat* flipper_format_file_alloc(Storage* storage) {
    FlipperFormat* format = calloc(1, sizeof(*format));
    assert(format);
    format->file = storage_file_alloc(storage);
    return format;
}
void flipper_format_free(FlipperFormat* format) { storage_file_free(format->file); free(format); }
void flipper_format_set_strict_mode(FlipperFormat* format, bool strict) { format->strict = strict; }
bool flipper_format_file_open_existing(FlipperFormat* format, const char* path) { return storage_file_open(format->file, path, FSAM_READ_WRITE, FSOM_OPEN_EXISTING); }
bool flipper_format_file_open_always(FlipperFormat* format, const char* path) { return storage_file_open(format->file, path, FSAM_READ_WRITE, FSOM_CREATE_ALWAYS); }
bool flipper_format_file_close(FlipperFormat* format) { return storage_file_close(format->file); }
bool flipper_format_read_string(FlipperFormat* format, const char* key, FuriString* value) {
    assert(format->strict);
    char line[513];
    size_t length = 0;
    for(;;) {
        char byte;
        if(storage_file_read(format->file, &byte, 1) != 1) return false;
        if(byte == '\n') break;
        if(length == sizeof(line) - 1) return false;
        line[length++] = byte;
    }
    line[length] = '\0';
    size_t key_size = strlen(key);
    if(length < key_size + 2 || strncmp(line, key, key_size) || line[key_size] != ':' || line[key_size + 1] != ' ') return false;
    strcpy(value->bytes, line + key_size + 2);
    return true;
}
bool flipper_format_read_header(FlipperFormat* format, FuriString* type, uint32_t* version) {
    FuriString text;
    if(!flipper_format_read_string(format, "Filetype", type) || !flipper_format_read_string(format, "Version", &text)) return false;
    char* end;
    unsigned long number = strtoul(text.bytes, &end, 10);
    if(*end || number > UINT32_MAX) return false;
    *version = (uint32_t)number;
    return true;
}
bool flipper_format_read_bool(FlipperFormat* format, const char* key, bool* value, uint16_t count) {
    assert(count == 1);
    FuriString text;
    if(!flipper_format_read_string(format, key, &text)) return false;
    if(!strcmp(text.bytes, "true")) *value = true;
    else if(!strcmp(text.bytes, "false")) *value = false;
    else return false;
    return true;
}
bool flipper_format_write_string_cstr(FlipperFormat* format, const char* key, const char* value) {
    char line[513];
    int size = snprintf(line, sizeof(line), "%s: %s\n", key, value);
    assert(size > 0 && size < (int)sizeof(line));
    return storage_file_write(format->file, line, (size_t)size) == (size_t)size;
}
bool flipper_format_write_header_cstr(FlipperFormat* format, const char* type, uint32_t version) {
    char number[16];
    snprintf(number, sizeof(number), "%u", (unsigned)version);
    return flipper_format_write_string_cstr(format, "Filetype", type) && flipper_format_write_string_cstr(format, "Version", number);
}
bool flipper_format_write_bool(FlipperFormat* format, const char* key, const bool* value, uint16_t count) {
    assert(count == 1);
    return flipper_format_write_string_cstr(format, key, *value ? "true" : "false");
}
