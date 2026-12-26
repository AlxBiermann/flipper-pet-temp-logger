#pragma once

#include "pet_model.h"
#include <stddef.h>
#include <stdint.h>

#define PET_HISTORY_CSV_HEADER "timestamp_local,temperature_c\n"
#define PET_HISTORY_LINE_MAX 64U
#define PET_HISTORY_PAGE_SIZE 4U

/* Offsets are byte positions in the original CSV, including its header. */
typedef void (*PetHistoryRowCallback)(
    const PetReading* reading,
    uint64_t row_offset,
    void* context);

typedef struct {
    PetHistoryRowCallback callback;
    void* context;
    uint64_t offset;
    uint64_t last_complete_offset;
    uint64_t valid_rows;
    uint64_t malformed_rows;
    char line[PET_HISTORY_LINE_MAX];
    size_t line_length;
    bool header_seen;
    bool header_valid;
    bool header_error;
    bool data_error;
    bool incomplete_tail;
    bool overlong;
    bool finished;
} PetHistoryParser;

/* Feed arbitrary chunks. The callback's reading is valid only during the call.
 * Lines allow at most 64 bytes excluding LF; CRLF and extra fields are rejected.
 * finish ignores any unterminated final row and marks incomplete_tail. Missing
 * or unterminated headers are errors, not empty valid histories. I/O failures
 * must be tracked separately by the caller, never passed off as EOF.
 * last_complete_offset includes malformed complete rows: only the unfinished
 * tail may be truncated before append. A header error must prohibit append. */
void pet_history_parser_init(
    PetHistoryParser* parser,
    PetHistoryRowCallback callback,
    void* context);
void pet_history_parser_feed(PetHistoryParser* parser, const void* bytes, size_t size);
void pet_history_parser_finish(PetHistoryParser* parser);

/* Canonical decimal point, exactly two fractional digits, LF and trailing NUL.
 * Returns byte length excluding NUL, or zero if arguments/capacity are invalid. */
size_t pet_history_format_reading(const PetReading* reading, char* buffer, size_t capacity);

typedef struct {
    uint32_t now;
    uint64_t count;
    int64_t sum_centi;
    int32_t min_centi;
    int32_t max_centi;
    bool has_future;
    bool overflow;
} PetHistoryStats;

void pet_history_stats_init(PetHistoryStats* stats, uint32_t now);
void pet_history_stats_add(PetHistoryStats* stats, const PetReading* reading);
/* Rounds the complete mean directly to tenths; ties are away from zero.
 * False means no samples or arithmetic overflow, never a zero-valued mean. */
bool pet_history_stats_mean_deci(const PetHistoryStats* stats, int32_t* mean_deci);

typedef struct {
    uint32_t timestamp;
    uint64_t offset;
} PetHistoryCursor;

typedef struct {
    PetReading reading;
    uint64_t offset;
} PetHistoryEntry;

typedef enum { PetHistoryOlder, PetHistoryNewer } PetHistoryDirection;

typedef struct {
    PetHistoryEntry items[PET_HISTORY_PAGE_SIZE];
    size_t count;
    bool has_more;
    PetHistoryDirection direction;
    bool has_cursor;
    PetHistoryCursor cursor;
} PetHistoryPage;

/* Always outputs newest first, including later CSV offsets first on timestamp
 * ties. Older selects the nearest four strictly below the cursor; Newer selects
 * the nearest four strictly above it. NULL selects newest/oldest respectively.
 * To go older use the last displayed item; to go newer use the first item.
 * has_more describes remaining rows in the requested direction only.
 * Feed each physical CSV row once per pass, in any order. No heap is used. */
void pet_history_page_init(
    PetHistoryPage* page,
    PetHistoryDirection direction,
    const PetHistoryCursor* cursor);
void pet_history_page_add(PetHistoryPage* page, const PetReading* reading, uint64_t offset);
PetHistoryCursor pet_history_entry_cursor(const PetHistoryEntry* entry);
