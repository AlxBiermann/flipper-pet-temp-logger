#include "pet_history.h"

#include <assert.h>
#include <limits.h>
#include <string.h>

#define TEST_NOW UINT32_C(1800000000)

typedef struct {
    PetReading readings[16];
    uint64_t offsets[16];
    size_t count;
    PetHistoryStats stats;
    PetHistoryPage page;
} HistoryCapture;

static void capture_row(const PetReading* reading, uint64_t offset, void* context) {
    HistoryCapture* capture = context;
    assert(capture->count < 16);
    capture->readings[capture->count] = *reading;
    capture->offsets[capture->count++] = offset;
    pet_history_stats_add(&capture->stats, reading);
    pet_history_page_add(&capture->page, reading, offset);
}

static void parse_chunks(
    PetHistoryParser* parser,
    HistoryCapture* capture,
    const char* input,
    size_t size,
    size_t chunk) {
    memset(capture, 0, sizeof(*capture));
    pet_history_stats_init(&capture->stats, TEST_NOW);
    pet_history_page_init(&capture->page, PetHistoryOlder, NULL);
    pet_history_parser_init(parser, capture_row, capture);
    for(size_t offset = 0; offset < size;) {
        const size_t amount = size - offset < chunk ? size - offset : chunk;
        pet_history_parser_feed(parser, input + offset, amount);
        offset += amount;
    }
    pet_history_parser_finish(parser);
}

static void test_csv_roundtrip(void) {
    const PetReading expected[] = {
        {0, 0}, {UINT32_MAX, INT32_MIN}, {TEST_NOW, INT32_MAX},
        {TEST_NOW + 1, -1}, {TEST_NOW, 3844}, {TEST_NOW, -100},
    };
    char csv[512] = PET_HISTORY_CSV_HEADER;
    size_t used = strlen(csv);
    uint64_t offsets[sizeof(expected) / sizeof(expected[0])];
    for(size_t i = 0; i < sizeof(expected) / sizeof(expected[0]); ++i) {
        offsets[i] = used;
        const size_t written = pet_history_format_reading(&expected[i], csv + used, sizeof(csv) - used);
        assert(written != 0);
        used += written;
    }
    for(size_t chunk = 1; chunk <= 71; chunk += 7) {
        PetHistoryParser parser;
        HistoryCapture capture;
        parse_chunks(&parser, &capture, csv, used, chunk);
        assert(parser.header_valid && !parser.header_error && !parser.data_error);
        assert(!parser.incomplete_tail && parser.last_complete_offset == used);
        assert(capture.count == sizeof(expected) / sizeof(expected[0]));
        for(size_t i = 0; i < capture.count; ++i) {
            assert(capture.readings[i].timestamp == expected[i].timestamp);
            assert(capture.readings[i].temperature_centi == expected[i].temperature_centi);
            assert(capture.offsets[i] == offsets[i]);
        }
    }
    char formatted[64];
    assert(pet_history_format_reading(&expected[4], formatted, sizeof(formatted)) ==
           strlen("1800000000,38.44\n"));
    assert(strcmp(formatted, "1800000000,38.44\n") == 0);
    const size_t required = strlen(formatted);
    assert(pet_history_format_reading(&expected[4], formatted, required) == 0);
    assert(pet_history_format_reading(&expected[4], formatted, required + 1) == required);
    assert(pet_history_format_reading(NULL, formatted, sizeof(formatted)) == 0);
    assert(pet_history_format_reading(&expected[4], NULL, sizeof(formatted)) == 0);
    assert(pet_history_format_reading(&expected[4], formatted, 0) == 0);
}

static void test_csv_errors(void) {
    const char* invalid[] = {
        "4294967296,38.00\n", "1,21474836.48\n", "1,-21474836.49\n",
        "1,9999999999999999999999999999.00\n", "9999999999999999999,1.00\n",
        "1\n", ",38.00\n", "1,\n", "1,38\n", "1,38.0\n", "1,38.000\n",
        "1,38,00\n", "1,38.00,2\n", "-1,38.00\n", "+1,38.00\n",
        "1,+38.00\n", "1, 38.00\n", "1,38.00 \n", "1,38.00\r\n",
        "1,.00\n", "1,-.00\n", "\n", "1,NaN\n", "1,3e1.00\n",
    };
    for(size_t i = 0; i < sizeof(invalid) / sizeof(invalid[0]); ++i) {
        char csv[256] = PET_HISTORY_CSV_HEADER "1800000000,38.00\n";
        strcat(csv, invalid[i]);
        strcat(csv, "1800000000,39.00\n");
        PetHistoryParser parser;
        HistoryCapture capture;
        parse_chunks(&parser, &capture, csv, strlen(csv), 3);
        assert(parser.header_valid && !parser.header_error);
        assert(parser.data_error && parser.malformed_rows == 1);
        assert(parser.valid_rows == 2 && capture.count == 2);
        assert(capture.stats.count == 2 && capture.stats.sum_centi == 7700);
        assert(capture.page.count == 2);
        assert(parser.last_complete_offset == strlen(csv));
    }
    const char* bad_headers[] = {
        "", "timestamp_local,temperature_c", "timestamp,temperature_c\n",
        "timestamp_local,temperature_c\r\n", "\n", "1,38.00\n",
    };
    for(size_t i = 0; i < sizeof(bad_headers) / sizeof(bad_headers[0]); ++i) {
        PetHistoryParser parser;
        HistoryCapture capture;
        parse_chunks(&parser, &capture, bad_headers[i], strlen(bad_headers[i]), 1);
        assert(parser.header_error && !parser.header_valid && capture.count == 0);
    }
    PetHistoryParser parser;
    HistoryCapture capture;
    const char empty[] = PET_HISTORY_CSV_HEADER;
    parse_chunks(&parser, &capture, empty, strlen(empty), 4);
    assert(parser.header_valid && !parser.header_error && !parser.data_error);
    assert(capture.count == 0 && !parser.incomplete_tail);
    const char embedded_zero[] = PET_HISTORY_CSV_HEADER "1,38.\0" "00\n2,38.00\n";
    parse_chunks(&parser, &capture, embedded_zero, sizeof(embedded_zero) - 1, 2);
    assert(parser.malformed_rows == 1 && capture.count == 1);
    assert(capture.readings[0].timestamp == 2);

    char long_csv[256] = PET_HISTORY_CSV_HEADER;
    size_t length = strlen(long_csv);
    memset(long_csv + length, '1', PET_HISTORY_LINE_MAX + 50);
    length += PET_HISTORY_LINE_MAX + 50;
    long_csv[length++] = '\n';
    memcpy(long_csv + length, "1,38.00\n", 8);
    length += 8;
    parse_chunks(&parser, &capture, long_csv, length, 13);
    assert(parser.malformed_rows == 1 && parser.valid_rows == 1);
    assert(capture.offsets[0] == length - 8);
    assert(parser.last_complete_offset == length);

    const char truncated[] = PET_HISTORY_CSV_HEADER "1,38.00\n2,39.00";
    parse_chunks(&parser, &capture, truncated, strlen(truncated), 3);
    assert(parser.valid_rows == 1 && !parser.data_error && parser.incomplete_tail);
    assert(parser.last_complete_offset == strlen(PET_HISTORY_CSV_HEADER) + 8);
    assert(capture.count == 1);
    /* Even syntactically complete values without LF cannot be committed rows. */
    pet_history_parser_feed(&parser, "\n", 1);
    assert(parser.valid_rows == 1);
    length = strlen(PET_HISTORY_CSV_HEADER);
    memset(long_csv + length, '9', PET_HISTORY_LINE_MAX + 1);
    length += PET_HISTORY_LINE_MAX + 1;
    parse_chunks(&parser, &capture, long_csv, length, 8);
    assert(parser.incomplete_tail && !parser.data_error && parser.valid_rows == 0);
    assert(parser.last_complete_offset == strlen(PET_HISTORY_CSV_HEADER));
}

static void test_history_statistics(void) {
    PetHistoryStats stats;
    int32_t mean = -999;
    pet_history_stats_init(&stats, TEST_NOW);
    assert(!pet_history_stats_mean_deci(&stats, &mean) && mean == -999);
    const PetReading boundaries[] = {
        {TEST_NOW + 1, 4100}, {TEST_NOW - 604801, 4000},
        {TEST_NOW, 3900}, {TEST_NOW - 604800, 3800},
    };
    for(size_t i = 0; i < sizeof(boundaries) / sizeof(boundaries[0]); ++i) {
        pet_history_stats_add(&stats, &boundaries[i]);
    }
    assert(stats.count == 2 && stats.sum_centi == 7700);
    assert(stats.min_centi == 3800 && stats.max_centi == 3900 && stats.has_future);
    assert(pet_history_stats_mean_deci(&stats, &mean) && mean == 385);
    /* A backward clock adjustment excludes, but flags, formerly current data. */
    pet_history_stats_init(&stats, TEST_NOW - 1);
    for(size_t i = 0; i < sizeof(boundaries) / sizeof(boundaries[0]); ++i) {
        pet_history_stats_add(&stats, &boundaries[i]);
    }
    assert(stats.count == 2 && stats.sum_centi == 7800 && stats.has_future);
    pet_history_stats_init(&stats, 3);
    const PetReading early[] = {{0, 3800}, {3, 3900}, {UINT32_MAX, 4000}};
    for(size_t i = 0; i < 3; ++i) pet_history_stats_add(&stats, &early[i]);
    assert(stats.count == 2 && stats.has_future);
    assert(pet_history_stats_mean_deci(&stats, &mean) && mean == 385);

    pet_history_stats_init(&stats, TEST_NOW);
    PetReading reading = {TEST_NOW, INT32_MAX};
    for(size_t i = 0; i < 100000; ++i) pet_history_stats_add(&stats, &reading);
    assert(stats.count == 100000 && stats.sum_centi == INT64_C(214748364700000));
    assert(!stats.overflow && pet_history_stats_mean_deci(&stats, &mean));
    assert(mean == 214748365);
    pet_history_stats_init(&stats, TEST_NOW);
    reading.temperature_centi = 3804;
    pet_history_stats_add(&stats, &reading);
    reading.temperature_centi = 3805;
    pet_history_stats_add(&stats, &reading);
    assert(pet_history_stats_mean_deci(&stats, &mean) && mean == 380);
    pet_history_stats_init(&stats, TEST_NOW);
    pet_history_stats_add(&stats, &reading);
    assert(pet_history_stats_mean_deci(&stats, &mean) && mean == 381);
    reading.temperature_centi = -5;
    pet_history_stats_init(&stats, TEST_NOW);
    pet_history_stats_add(&stats, &reading);
    assert(pet_history_stats_mean_deci(&stats, &mean) && mean == -1);

    /* A corrupt complete middle row and unfinished tail affect neither totals
     * nor pagination; future rows remain visible even though excluded above. */
    const char csv[] = PET_HISTORY_CSV_HEADER
                      "1799395200,38.00\n"
                      "1800000000,39.00\n"
                      "broken,row\n"
                      "1799395199,40.00\n"
                      "1800000001,41.00\n"
                      "1800000000,99.00";
    PetHistoryParser parser;
    HistoryCapture capture;
    parse_chunks(&parser, &capture, csv, strlen(csv), 11);
    assert(parser.data_error && parser.incomplete_tail && parser.valid_rows == 4);
    assert(capture.stats.count == 2 && capture.stats.sum_centi == 7700);
    assert(capture.stats.has_future && capture.page.count == 4);
    assert(capture.page.items[0].reading.temperature_centi == 4100);
    assert(pet_history_stats_mean_deci(&capture.stats, &mean) && mean == 385);
}

static const uint32_t page_times[] = {
    150, 400, 50, 200, UINT32_MAX, 0, 100, 150, 300, 150, 80,
};
static const size_t page_order[] = {4, 1, 8, 3, 9, 7, 0, 6, 10, 2, 5};

static void feed_page(PetHistoryPage* page, size_t permutation) {
    for(size_t i = 0; i < 11; ++i) {
        const size_t index = (i * permutation) % 11;
        const PetReading reading = {page_times[index], (int32_t)(3800 + index)};
        pet_history_page_add(page, &reading, (uint64_t)index * 16 + 29);
    }
}

static void assert_page(const PetHistoryPage* page, size_t start, size_t count, bool more) {
    assert(page->count == count && page->has_more == more);
    for(size_t i = 0; i < count; ++i) {
        const size_t expected = page_order[start + i];
        assert(page->items[i].reading.timestamp == page_times[expected]);
        assert(page->items[i].reading.temperature_centi == (int32_t)(3800 + expected));
        assert(page->items[i].offset == expected * 16 + 29);
    }
}

static void test_history_paging(void) {
    for(size_t permutation = 1; permutation < 11; ++permutation) {
        PetHistoryPage page;
        pet_history_page_init(&page, PetHistoryOlder, NULL);
        feed_page(&page, permutation);
        assert_page(&page, 0, 4, true);
        PetHistoryCursor cursor = pet_history_entry_cursor(&page.items[3]);
        pet_history_page_init(&page, PetHistoryOlder, &cursor);
        feed_page(&page, permutation);
        assert_page(&page, 4, 4, true);
        cursor = pet_history_entry_cursor(&page.items[3]);
        pet_history_page_init(&page, PetHistoryOlder, &cursor);
        feed_page(&page, permutation);
        assert_page(&page, 8, 3, false);
        cursor = pet_history_entry_cursor(&page.items[0]);
        pet_history_page_init(&page, PetHistoryNewer, &cursor);
        feed_page(&page, permutation);
        assert_page(&page, 4, 4, true);
        cursor = pet_history_entry_cursor(&page.items[0]);
        pet_history_page_init(&page, PetHistoryNewer, &cursor);
        feed_page(&page, permutation);
        assert_page(&page, 0, 4, false);
        cursor = pet_history_entry_cursor(&page.items[0]);
        pet_history_page_init(&page, PetHistoryNewer, &cursor);
        feed_page(&page, permutation);
        assert_page(&page, 0, 0, false);

        pet_history_page_init(&page, PetHistoryNewer, NULL);
        feed_page(&page, permutation);
        assert_page(&page, 7, 4, true);
        cursor = pet_history_entry_cursor(&page.items[3]);
        pet_history_page_init(&page, PetHistoryOlder, &cursor);
        feed_page(&page, permutation);
        assert_page(&page, 0, 0, false);
    }
    PetHistoryPage page;
    pet_history_page_init(&page, PetHistoryOlder, NULL);
    assert_page(&page, 0, 0, false);
    /* A page of only equal timestamps is still ordered by save position. */
    for(uint64_t offset = 0; offset < 9; ++offset) {
        const PetReading reading = {TEST_NOW, (int32_t)offset};
        pet_history_page_add(&page, &reading, offset);
    }
    assert(page.count == 4 && page.has_more);
    for(size_t i = 0; i < 4; ++i) assert(page.items[i].offset == 8 - i);
    const PetHistoryCursor cursor = pet_history_entry_cursor(&page.items[3]);
    pet_history_page_init(&page, PetHistoryOlder, &cursor);
    for(uint64_t offset = 0; offset < 9; ++offset) {
        const PetReading reading = {TEST_NOW, (int32_t)offset};
        pet_history_page_add(&page, &reading, offset);
    }
    for(size_t i = 0; i < 4; ++i) assert(page.items[i].offset == 4 - i);
}

void test_pet_history(void) {
    test_csv_roundtrip();
    test_csv_errors();
    test_history_statistics();
    test_history_paging();
}
