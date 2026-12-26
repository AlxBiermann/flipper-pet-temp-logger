#include "pet_history.h"

#include <inttypes.h>
#include <limits.h>
#include <stdio.h>
#include <string.h>

static bool parse_unsigned(
    const char* text,
    size_t length,
    uint32_t limit,
    uint32_t* value) {
    if(length == 0) return false;
    uint32_t result = 0;
    for(size_t i = 0; i < length; ++i) {
        if(text[i] < '0' || text[i] > '9') return false;
        const uint32_t digit = (uint32_t)(text[i] - '0');
        if(result > (limit - digit) / 10) return false;
        result = result * 10 + digit;
    }
    *value = result;
    return true;
}

static bool parse_reading(const char* line, size_t length, PetReading* reading) {
    size_t comma = 0;
    while(comma < length && line[comma] != ',') ++comma;
    if(comma == length ||
       !parse_unsigned(line, comma, UINT32_MAX, &reading->timestamp)) {
        return false;
    }
    size_t start = comma + 1;
    const bool negative = start < length && line[start] == '-';
    if(negative) ++start;
    if(length < start + 4 || line[length - 3] != '.') return false;
    uint32_t whole;
    uint32_t fraction;
    const uint32_t limit = negative ? (uint32_t)INT32_MAX + 1U : (uint32_t)INT32_MAX;
    if(!parse_unsigned(line + start, length - start - 3, limit / 100, &whole) ||
       !parse_unsigned(line + length - 2, 2, 99, &fraction)) {
        return false;
    }
    if(whole == limit / 100 && fraction > limit % 100) return false;
    const uint32_t magnitude = whole * 100 + fraction;
    reading->temperature_centi = negative ? (int32_t)(-(int64_t)magnitude) :
                                           (int32_t)magnitude;
    return true;
}

void pet_history_parser_init(
    PetHistoryParser* parser,
    PetHistoryRowCallback callback,
    void* context) {
    memset(parser, 0, sizeof(*parser));
    parser->callback = callback;
    parser->context = context;
}

static void parser_complete_line(PetHistoryParser* parser) {
    if(!parser->header_seen) {
        parser->header_seen = true;
        parser->header_valid = !parser->overlong &&
                               parser->line_length == sizeof(PET_HISTORY_CSV_HEADER) - 2 &&
                               memcmp(
                                   parser->line,
                                   PET_HISTORY_CSV_HEADER,
                                   sizeof(PET_HISTORY_CSV_HEADER) - 2) == 0;
        parser->header_error = !parser->header_valid;
    } else if(parser->header_valid) {
        PetReading reading;
        if(!parser->overlong && parse_reading(parser->line, parser->line_length, &reading)) {
            ++parser->valid_rows;
            if(parser->callback) {
                parser->callback(&reading, parser->last_complete_offset, parser->context);
            }
        } else {
            parser->data_error = true;
            ++parser->malformed_rows;
        }
    }
    parser->last_complete_offset = parser->offset;
    parser->line_length = 0;
    parser->overlong = false;
}

void pet_history_parser_feed(PetHistoryParser* parser, const void* bytes, size_t size) {
    if(parser->finished) return;
    const unsigned char* input = bytes;
    for(size_t i = 0; i < size; ++i) {
        ++parser->offset;
        if(input[i] == '\n') {
            parser_complete_line(parser);
        } else if(parser->line_length < PET_HISTORY_LINE_MAX) {
            parser->line[parser->line_length++] = (char)input[i];
        } else {
            parser->overlong = true;
        }
    }
}

void pet_history_parser_finish(PetHistoryParser* parser) {
    parser->finished = true;
    parser->incomplete_tail = parser->offset != parser->last_complete_offset;
    if(!parser->header_seen) parser->header_error = true;
}

size_t pet_history_format_reading(const PetReading* reading, char* buffer, size_t capacity) {
    if(!reading || !buffer || capacity == 0) return 0;
    const int64_t temperature = reading->temperature_centi;
    const uint32_t magnitude = (uint32_t)(temperature < 0 ? -temperature : temperature);
    const int length = snprintf(
        buffer,
        capacity,
        "%" PRIu32 ",%s%" PRIu32 ".%02" PRIu32 "\n",
        reading->timestamp,
        temperature < 0 ? "-" : "",
        magnitude / 100,
        magnitude % 100);
    return length > 0 && (size_t)length < capacity ? (size_t)length : 0;
}

void pet_history_stats_init(PetHistoryStats* stats, uint32_t now) {
    memset(stats, 0, sizeof(*stats));
    stats->now = now;
}

void pet_history_stats_add(PetHistoryStats* stats, const PetReading* reading) {
    if(reading->timestamp > stats->now) {
        stats->has_future = true;
        return;
    }
    if(stats->now - reading->timestamp > 604800U || stats->overflow) return;
    const int32_t value = reading->temperature_centi;
    if(stats->count == INT64_MAX ||
       (value > 0 && stats->sum_centi > INT64_MAX - value) ||
       (value < 0 && stats->sum_centi < INT64_MIN - value)) {
        stats->overflow = true;
        return;
    }
    if(stats->count == 0 || value < stats->min_centi) stats->min_centi = value;
    if(stats->count == 0 || value > stats->max_centi) stats->max_centi = value;
    stats->sum_centi += value;
    ++stats->count;
}

bool pet_history_stats_mean_deci(const PetHistoryStats* stats, int32_t* mean_deci) {
    if(!mean_deci || stats->count == 0 || stats->overflow) return false;
    /* A half tenth is an integral number of hundredths. Discarding the
     * sub-hundredth fraction cannot cross that rounding boundary. */
    const int64_t mean_centi = stats->sum_centi / (int64_t)stats->count;
    *mean_deci = (int32_t)((mean_centi + (mean_centi < 0 ? -5 : 5)) / 10);
    return true;
}

static int compare_key(uint32_t time_a, uint64_t offset_a, uint32_t time_b, uint64_t offset_b) {
    if(time_a != time_b) return time_a > time_b ? 1 : -1;
    if(offset_a != offset_b) return offset_a > offset_b ? 1 : -1;
    return 0;
}

void pet_history_page_init(
    PetHistoryPage* page,
    PetHistoryDirection direction,
    const PetHistoryCursor* cursor) {
    memset(page, 0, sizeof(*page));
    page->direction = direction;
    page->has_cursor = cursor != NULL;
    if(cursor) page->cursor = *cursor;
}

void pet_history_page_add(PetHistoryPage* page, const PetReading* reading, uint64_t offset) {
    if(page->has_cursor) {
        const int comparison = compare_key(
            reading->timestamp, offset, page->cursor.timestamp, page->cursor.offset);
        if((page->direction == PetHistoryOlder && comparison >= 0) ||
           (page->direction == PetHistoryNewer && comparison <= 0)) {
            return;
        }
    }
    size_t position = 0;
    while(position < page->count &&
          compare_key(
              reading->timestamp,
              offset,
              page->items[position].reading.timestamp,
              page->items[position].offset) < 0) {
        ++position;
    }
    if(page->count == PET_HISTORY_PAGE_SIZE) {
        page->has_more = true;
        if(page->direction == PetHistoryOlder) {
            if(position == PET_HISTORY_PAGE_SIZE) return;
        } else {
            if(position == 0) return;
            for(size_t i = 1; i < page->count; ++i) page->items[i - 1] = page->items[i];
            --position;
        }
        --page->count;
    }
    for(size_t i = page->count; i > position; --i) page->items[i] = page->items[i - 1];
    page->items[position].reading = *reading;
    page->items[position].offset = offset;
    ++page->count;
}

PetHistoryCursor pet_history_entry_cursor(const PetHistoryEntry* entry) {
    const PetHistoryCursor cursor = {entry->reading.timestamp, entry->offset};
    return cursor;
}
