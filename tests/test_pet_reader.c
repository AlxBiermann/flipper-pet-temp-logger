/* Test-only SDK boundary; exercises production reader, not RF or RTOS scheduling. */
#include "pet_reader.h"
#include "pet_signal.h"
#include <furi.h>
#include <furi_hal_bus.h>
#include <furi_hal_rfid.h>
#include <furi_hal_rtc.h>
#include <lfrfid/lfrfid_worker.h>
#include <stm32wbxx_ll_tim.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

struct FuriMessageQueue { unsigned char bytes[32]; size_t size; bool full; };
struct ProtocolDict { size_t size; };
struct LFRFIDWorker { bool thread, active; LFRFIDWorkerReadCallback callback; void* context; };
const void* const lfrfid_protocols[4] = {0};
static LFRFIDWorker* current_worker;
static ProtocolDict* current_dict;
static DateTime clock_value = {.day = 1, .month = 1, .year = 2027, .weekday = 1};
static uint32_t clock_timestamp = 1800000000;
static const uint8_t payload[11] = {0xA8, 0xB3, 0xDA, 0xE0, 0, 0xA2, 0, 1, 0x11, 0x80, 0};
TIM_TypeDef adapter_tim17;
static bool timer_enabled;
static FuriHalRfidCompCallback edge_callback;
static void* edge_context;

void furi_hal_bus_enable(FuriHalBus bus) { assert(bus == FuriHalBusTIM17 && !timer_enabled); timer_enabled = true; }
void furi_hal_bus_disable(FuriHalBus bus) { assert(bus == FuriHalBusTIM17 && timer_enabled && !edge_callback); timer_enabled = false; }
void furi_hal_rfid_comp_set_callback(FuriHalRfidCompCallback callback, void* context) {
    /* The interrupt must never see a stopped timer. */
    assert(timer_enabled && !current_worker->thread);
    edge_callback = callback; edge_context = context;
}

FuriMessageQueue* furi_message_queue_alloc(uint32_t capacity, uint32_t size) {
    assert(capacity == 1 && size <= 32);
    FuriMessageQueue* queue = calloc(1, sizeof(*queue));
    assert(queue); queue->size = size; return queue;
}
FuriStatus furi_message_queue_put(FuriMessageQueue* queue, const void* value, uint32_t timeout) {
    assert(timeout == 0);
    if(queue->full) return FuriStatusErrorResource;
    memcpy(queue->bytes, value, queue->size); queue->full = true; return FuriStatusOk;
}
FuriStatus furi_message_queue_get(FuriMessageQueue* queue, void* value, uint32_t timeout) {
    assert(timeout == 0);
    if(!queue->full) return FuriStatusErrorResource;
    memcpy(value, queue->bytes, queue->size); queue->full = false; return FuriStatusOk;
}
FuriStatus furi_message_queue_reset(FuriMessageQueue* queue) { queue->full = false; return FuriStatusOk; }
void furi_message_queue_free(FuriMessageQueue* queue) { free(queue); }
ProtocolDict* protocol_dict_alloc(const void* const* protocols, size_t count) {
    assert(protocols == &lfrfid_protocols[LFRFIDProtocolFDXB] && count == 1);
    current_dict = malloc(sizeof(*current_dict)); assert(current_dict);
    current_dict->size = sizeof(payload); return current_dict;
}
void protocol_dict_free(ProtocolDict* dict) { free(dict); current_dict = NULL; }
size_t protocol_dict_get_data_size(ProtocolDict* dict, ProtocolId protocol) {
    assert(protocol == 0 && !current_worker->active && !current_worker->thread); return dict->size;
}
void protocol_dict_get_data(ProtocolDict* dict, ProtocolId protocol, uint8_t* out, size_t size) {
    assert(protocol == 0 && size == sizeof(payload) && dict->size == size);
    assert(!current_worker->active && !current_worker->thread); memcpy(out, payload, size);
}
LFRFIDWorker* lfrfid_worker_alloc(ProtocolDict* dict) {
    assert(dict == current_dict); current_worker = calloc(1, sizeof(*current_worker)); assert(current_worker); return current_worker;
}
void lfrfid_worker_free(LFRFIDWorker* worker) { assert(!worker->active && !worker->thread); free(worker); current_worker = NULL; }
void lfrfid_worker_start_thread(LFRFIDWorker* worker) { assert(!worker->active && !worker->thread); worker->thread = true; }
void lfrfid_worker_stop_thread(LFRFIDWorker* worker) { assert(!worker->active && worker->thread); worker->thread = false; }
void lfrfid_worker_stop(LFRFIDWorker* worker) {
    assert(worker->active); worker->active = false;
    /* SDK may report end events while stopping, before the join. */
    worker->callback(LFRFIDWorkerReadSenseCardEnd, 0, worker->context);
    worker->callback(LFRFIDWorkerReadSenseEnd, -1, worker->context);
}
void lfrfid_worker_read_start(LFRFIDWorker* worker, LFRFIDWorkerReadType type, LFRFIDWorkerReadCallback callback, void* context) {
    assert(worker->thread && !worker->active && type == LFRFIDWorkerReadTypeASKOnly);
    worker->callback = callback; worker->context = context; worker->active = true;
}
void furi_hal_rtc_get_datetime(DateTime* datetime) { *datetime = clock_value; }
bool datetime_validate_datetime(DateTime* datetime) {
    return datetime->year >= 2000 && datetime->year <= 2099 && datetime->month >= 1 && datetime->month <= 12 && datetime->day >= 1 && datetime->day <= 31;
}
bool datetime_is_leap_year(uint16_t year) { return year % 4 == 0 && (year % 100 != 0 || year % 400 == 0); }
uint8_t datetime_get_days_per_month(bool leap, uint8_t month) {
    static const uint8_t days[] = {31,28,31,30,31,30,31,31,30,31,30,31};
    assert(month >= 1 && month <= 12); return days[month - 1] + (month == 2 && leap);
}
uint32_t datetime_datetime_to_timestamp(DateTime* datetime) { (void)datetime; return clock_timestamp; }
static void emit(LFRFIDWorkerReadResult result, ProtocolId protocol) {
    assert(current_worker->active); current_worker->callback(result, protocol, current_worker->context);
}
static void progress(void) {
    emit(LFRFIDWorkerReadSenseStart, -1);
    emit(LFRFIDWorkerReadSenseCardStart, 0);
    emit(LFRFIDWorkerReadSenseCardEnd, 0);
    emit(LFRFIDWorkerReadSenseEnd, -1);
}
/* 100 ms of chip edges; spread 128 covers the whole grid like noise. */
static void edges(uint32_t spread) {
    for(uint32_t i = 0; i < 600; ++i) {
        adapter_tim17.CNT = (uint16_t)(i * PET_SIGNAL_GRID_US + 50 + i * 37 % spread);
        edge_callback(i & 1U, edge_context);
    }
}
static void signal_levels(PetReader* reader) {
    pet_reader_start(reader);
    assert(pet_reader_signal(reader) == 0);
    edges(1);
    assert(pet_reader_signal(reader) == PET_SIGNAL_MAX);
    assert(pet_reader_signal(reader) == 0); /* Each window is reported once. */
    edges(PET_SIGNAL_GRID_US);
    assert(pet_reader_signal(reader) == 0);
    edges(1);
    pet_reader_start(reader); /* Unread edges must not signal in the next scan. */
    assert(pet_reader_signal(reader) == 0);
    pet_reader_cancel(reader);
    assert(!timer_enabled && !edge_callback);
}
int main(void) {
    PetReader* reader = pet_reader_alloc();
    PetReadResult result;
    signal_levels(reader);
    pet_reader_start(reader);
    for(unsigned i = 0; i < 1000; ++i) progress();
    assert(!pet_reader_poll(reader, &result));
    emit(LFRFIDWorkerReadDone, 1);
    assert(!pet_reader_poll(reader, &result));
    emit(LFRFIDWorkerReadDone, 0);
    clock_timestamp++;
    for(unsigned i = 0; i < 1000; ++i) progress();
    assert(pet_reader_poll(reader, &result));
    assert(result.clock_valid && result.data_valid && result.timestamp == 1800000000);
    assert(memcmp(result.data, payload, sizeof(payload)) == 0);
    assert(!pet_reader_poll(reader, &result));
    for(unsigned i = 0; i < 20; ++i) {
        pet_reader_start(reader);
        emit(LFRFIDWorkerReadDone, 0);
        pet_reader_cancel(reader);
        pet_reader_start(reader);
        assert(!pet_reader_poll(reader, &result));
        pet_reader_cancel(reader);
    }
    pet_reader_start(reader);
    current_dict->size = 12;
    emit(LFRFIDWorkerReadDone, 0);
    assert(pet_reader_poll(reader, &result) && !result.data_valid);
    current_dict->size = sizeof(payload);
    clock_value.month = 2; clock_value.day = 31;
    pet_reader_start(reader); emit(LFRFIDWorkerReadDone, 0);
    assert(pet_reader_poll(reader, &result) && !result.clock_valid);
    pet_reader_free(reader);
    puts("pet_reader: signal windows, progress flood/result isolation, cancellation and restart passed");
    return 0;
}
