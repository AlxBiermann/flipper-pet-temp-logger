#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#define STORAGE_APP_DATA_PATH_PREFIX "/data"
#define APP_DATA_PATH(path) STORAGE_APP_DATA_PATH_PREFIX "/" path

typedef enum { FSE_OK, FSE_NOT_READY, FSE_EXIST, FSE_NOT_EXIST, FSE_INVALID_PARAMETER, FSE_DENIED, FSE_INVALID_NAME, FSE_INTERNAL, FSE_NOT_IMPLEMENTED, FSE_ALREADY_OPEN } FS_Error;
typedef enum { FSAM_READ = 1, FSAM_WRITE = 2, FSAM_READ_WRITE = 3 } FS_AccessMode;
typedef enum { FSOM_OPEN_EXISTING = 1, FSOM_OPEN_ALWAYS = 2, FSOM_OPEN_APPEND = 4, FSOM_CREATE_NEW = 8, FSOM_CREATE_ALWAYS = 16 } FS_OpenMode;
typedef struct { uint8_t flags; uint64_t size; } FileInfo;
typedef struct Storage Storage;
typedef struct File File;
bool file_info_is_dir(const FileInfo* info);
File* storage_file_alloc(Storage* storage);
void storage_file_free(File* file);
bool storage_file_open(File* file, const char* path, FS_AccessMode access, FS_OpenMode mode);
bool storage_file_close(File* file);
size_t storage_file_read(File* file, void* bytes, size_t size);
size_t storage_file_write(File* file, const void* bytes, size_t size);
bool storage_file_sync(File* file);
bool storage_file_seek(File* file, uint32_t offset, bool from_start);
bool storage_file_truncate(File* file);
uint64_t storage_file_size(File* file);
FS_Error storage_file_get_error(File* file);
bool storage_dir_open(File* file, const char* path);
bool storage_dir_close(File* file);
bool storage_dir_read(File* file, FileInfo* info, char* name, uint16_t capacity);
FS_Error storage_common_stat(Storage* storage, const char* path, FileInfo* info);
FS_Error storage_common_mkdir(Storage* storage, const char* path);
FS_Error storage_common_remove(Storage* storage, const char* path);
FS_Error storage_common_copy(Storage* storage, const char* from, const char* to);
FS_Error storage_common_rename(Storage* storage, const char* from, const char* to);
