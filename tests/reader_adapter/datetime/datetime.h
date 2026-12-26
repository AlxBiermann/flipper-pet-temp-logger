#pragma once
#include <stdint.h>
#include <stdbool.h>
typedef struct { uint8_t hour, minute, second, day, month; uint16_t year; uint8_t weekday; } DateTime;
bool datetime_validate_datetime(DateTime* datetime);
bool datetime_is_leap_year(uint16_t year);
uint8_t datetime_get_days_per_month(bool leap, uint8_t month);
uint32_t datetime_datetime_to_timestamp(DateTime* datetime);
