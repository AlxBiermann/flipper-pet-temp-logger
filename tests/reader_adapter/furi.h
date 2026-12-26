#pragma once
#include <assert.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#define furi_check assert
typedef struct FuriMessageQueue FuriMessageQueue;
typedef enum { FuriStatusOk, FuriStatusErrorResource } FuriStatus;
FuriMessageQueue* furi_message_queue_alloc(uint32_t capacity, uint32_t size);
FuriStatus furi_message_queue_put(FuriMessageQueue* queue, const void* value, uint32_t timeout);
FuriStatus furi_message_queue_get(FuriMessageQueue* queue, void* value, uint32_t timeout);
FuriStatus furi_message_queue_reset(FuriMessageQueue* queue);
void furi_message_queue_free(FuriMessageQueue* queue);
