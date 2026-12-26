#include "pet_reader.h"
#include "pet_signal.h"

#include <datetime/datetime.h>
#include <furi.h>
#include <furi_hal_bus.h>
#include <furi_hal_rfid.h>
#include <furi_hal_rtc.h>
#include <lfrfid/lfrfid_worker.h>
#include <stdlib.h>
#include <stm32wbxx_ll_tim.h>

/* The single-protocol dictionary uses local index zero, not LFRFIDProtocolFDXB. */
enum { PetReaderProtocol = 0 };

typedef struct {
    uint32_t timestamp;
    bool clock_valid;
} PetReaderEvent;

struct PetReader {
    ProtocolDict* dict;
    LFRFIDWorker* worker;
    FuriMessageQueue* events;
    /* Free-running counters: only the comparator interrupt writes edges, the
     * app thread diffs them against seen. */
    volatile uint32_t edges[2][PET_SIGNAL_PHASES];
    uint32_t seen[2][PET_SIGNAL_PHASES];
    /* App-thread owned; the worker callback shares only the events queue. */
    bool active;
};

bool pet_reader_clock(uint32_t* timestamp) {
    if(!timestamp) return false;
    *timestamp = 0;
    DateTime datetime;
    furi_hal_rtc_get_datetime(&datetime);
    if(!datetime_validate_datetime(&datetime)) return false;
    if(datetime.day >
       datetime_get_days_per_month(datetime_is_leap_year(datetime.year), datetime.month)) {
        return false;
    }
    *timestamp = datetime_datetime_to_timestamp(&datetime);
    return true;
}

static void pet_reader_callback(
    LFRFIDWorkerReadResult result,
    ProtocolId protocol,
    void* context) {
    PetReader* reader = context;
    if(result != LFRFIDWorkerReadDone || protocol != PetReaderProtocol) return;
    PetReaderEvent event = {0};
    event.clock_valid = pet_reader_clock(&event.timestamp);
    /* Never wait on the app thread: cancellation must be able to join this worker. */
    (void)furi_message_queue_put(reader->events, &event, 0);
}

/* Interrupt context. TIM17 wraps at a multiple of the grid, so phase is seamless. */
static void pet_reader_edge(bool level, void* context) {
    PetReader* reader = context;
    const uint32_t phase = LL_TIM_GetCounter(TIM17) % PET_SIGNAL_GRID_US;
    ++reader->edges[level][phase / (PET_SIGNAL_GRID_US / PET_SIGNAL_PHASES)];
}

/* The SDK worker owns the capture timer and the cycle counter stops in sleep.
 * TIM17 shares the carrier's 64 MHz clock and is otherwise used only by NFC. */
static void pet_reader_edges_start(PetReader* reader) {
    furi_hal_bus_enable(FuriHalBusTIM17);
    LL_TIM_SetPrescaler(TIM17, 64 - 1);
    LL_TIM_SetAutoReload(TIM17, UINT16_MAX);
    LL_TIM_GenerateEvent_UPDATE(TIM17);
    LL_TIM_EnableCounter(TIM17);
    furi_hal_rfid_comp_set_callback(pet_reader_edge, reader);
}

static void pet_reader_edges_stop(void) {
    furi_hal_rfid_comp_set_callback(NULL, NULL);
    furi_hal_bus_disable(FuriHalBusTIM17);
}

PetReader* pet_reader_alloc(void) {
    PetReader* reader = calloc(1, sizeof(PetReader));
    furi_check(reader);
    reader->dict = protocol_dict_alloc(&lfrfid_protocols[LFRFIDProtocolFDXB], 1);
    reader->worker = lfrfid_worker_alloc(reader->dict);
    reader->events = furi_message_queue_alloc(1, sizeof(PetReaderEvent));
    return reader;
}

static void pet_reader_stop(PetReader* reader) {
    if(!reader->active) return;
    /* stop_thread alone does not stop an active ASK scan. */
    lfrfid_worker_stop(reader->worker);
    lfrfid_worker_stop_thread(reader->worker);
    pet_reader_edges_stop();
    reader->active = false;
}

void pet_reader_cancel(PetReader* reader) {
    furi_check(reader);
    pet_reader_stop(reader);
    /* Only reset after join: no callback can enqueue a stale result afterward. */
    furi_check(furi_message_queue_reset(reader->events) == FuriStatusOk);
}

void pet_reader_start(PetReader* reader) {
    furi_check(reader);
    pet_reader_cancel(reader);
    (void)pet_reader_signal(reader); /* Drop edges left over from the last scan. */
    pet_reader_edges_start(reader);
    lfrfid_worker_start_thread(reader->worker);
    reader->active = true;
    lfrfid_worker_read_start(
        reader->worker, LFRFIDWorkerReadTypeASKOnly, pet_reader_callback, reader);
}

unsigned pet_reader_signal(PetReader* reader) {
    furi_check(reader);
    PetSignalEdges window;
    for(unsigned polarity = 0; polarity < 2; ++polarity) {
        for(unsigned i = 0; i < PET_SIGNAL_PHASES; ++i) {
            const uint32_t count = reader->edges[polarity][i];
            window.count[polarity][i] = count - reader->seen[polarity][i];
            reader->seen[polarity][i] = count;
        }
    }
    return pet_signal_level(&window);
}

bool pet_reader_poll(PetReader* reader, PetReadResult* out) {
    furi_check(reader);
    furi_check(out);
    if(!reader->active) return false;
    PetReaderEvent event;
    if(furi_message_queue_get(reader->events, &event, 0) != FuriStatusOk) return false;

    pet_reader_stop(reader);
    *out = (PetReadResult){
        .timestamp = event.timestamp,
        .clock_valid = event.clock_valid,
    };
    if(protocol_dict_get_data_size(reader->dict, PetReaderProtocol) == sizeof(out->data)) {
        protocol_dict_get_data(reader->dict, PetReaderProtocol, out->data, sizeof(out->data));
        out->data_valid = true;
    }
    return true;
}

void pet_reader_free(PetReader* reader) {
    if(!reader) return;
    pet_reader_cancel(reader);
    lfrfid_worker_free(reader->worker);
    protocol_dict_free(reader->dict);
    furi_message_queue_free(reader->events);
    free(reader);
}
