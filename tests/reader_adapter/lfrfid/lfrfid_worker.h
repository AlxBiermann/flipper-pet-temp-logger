#pragma once
#include <stddef.h>
#include <stdint.h>
typedef int ProtocolId;
typedef struct ProtocolDict ProtocolDict;
typedef struct LFRFIDWorker LFRFIDWorker;
typedef enum {
    LFRFIDWorkerReadSenseStart, LFRFIDWorkerReadSenseEnd,
    LFRFIDWorkerReadSenseCardStart, LFRFIDWorkerReadSenseCardEnd,
    LFRFIDWorkerReadStartASK, LFRFIDWorkerReadStartPSK, LFRFIDWorkerReadDone,
} LFRFIDWorkerReadResult;
typedef enum { LFRFIDWorkerReadTypeAuto, LFRFIDWorkerReadTypeASKOnly, LFRFIDWorkerReadTypePSKOnly } LFRFIDWorkerReadType;
typedef void (*LFRFIDWorkerReadCallback)(LFRFIDWorkerReadResult result, ProtocolId protocol, void* context);
enum { LFRFIDProtocolFDXB = 3 };
extern const void* const lfrfid_protocols[4];
ProtocolDict* protocol_dict_alloc(const void* const* protocols, size_t count);
void protocol_dict_free(ProtocolDict* dict);
size_t protocol_dict_get_data_size(ProtocolDict* dict, ProtocolId protocol);
void protocol_dict_get_data(ProtocolDict* dict, ProtocolId protocol, uint8_t* out, size_t size);
LFRFIDWorker* lfrfid_worker_alloc(ProtocolDict* dict);
void lfrfid_worker_free(LFRFIDWorker* worker);
void lfrfid_worker_start_thread(LFRFIDWorker* worker);
void lfrfid_worker_stop_thread(LFRFIDWorker* worker);
void lfrfid_worker_stop(LFRFIDWorker* worker);
void lfrfid_worker_read_start(LFRFIDWorker* worker, LFRFIDWorkerReadType type, LFRFIDWorkerReadCallback callback, void* context);
