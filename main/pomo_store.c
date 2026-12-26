/* SPDX-License-Identifier: GPL-3.0-or-later */
/**
 * @file pomo_store.c
 * @brief The session log and the labels file, and the statistics counted from them.
 */
#include "pomo_store.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "kode.h"

/* ---- Files ---- */

#define POMO_FOLDER_CARD   "sd/pomodoro"      /**< The folder on the microSD card, used when a card is in. */
#define POMO_FOLDER_FLASH  "flash/pomodoro"   /**< The folder on the internal flash, without a card. */
#define POMO_LOG_NAME      "sessions.csv"     /**< The session log. */
#define POMO_LABELS_NAME   "labels.txt"       /**< The labels, one a line. */
#define POMO_PATH_BYTES    80U                /**< Bytes of a folder plus a file name. */
#define POMO_FOLDER_BYTES  24U                /**< Bytes of the folder path, NUL included. */
#define POMO_LINE_BYTES    128U               /**< Bytes of one log line, NUL included. */
#define POMO_FIELDS        7U                 /**< Fields of one log line. */
#define POMO_LOG_HEADER    "start_unix,date,time,label,planned_min,actual_min,status\n" /**< The log's first line. */
#define POMO_END_DONE      "done"             /**< The status of a session that ran out. */
#define POMO_END_STOPPED   "stopped"          /**< The status of a session stopped early. */
#define POMO_COMMENT       '#'                /**< A labels line starting with it is a comment. */

/** @brief The labels written when there is no labels file yet. */
#define POMO_LABELS_DEFAULT \
    "# Pomodoro labels: one a line, up to 6, up to 23 characters each.\n" \
    "# Edit this file on a computer; the app reads it at every start.\n" \
    "Work\nStudy\nCode\nRead\nCreate\nOther\n"

/* ---- Windows of the statistics ---- */

#define POMO_WEEK_DAYS     7      /**< The "week" is the last 7 days, today included. */
#define POMO_RECENT_DAYS   30     /**< Labels and best hours count the last 30 days. */
#define POMO_STREAK_DAYS   366    /**< The longest streak counted. */

/* ---- Calendar arithmetic (proleptic Gregorian, days since 1970-01-01) ---- */

#define CAL_DAYS_PER_ERA    146097   /**< Days in 400 years. */
#define CAL_YEARS_PER_ERA   400      /**< Years in an era. */
#define CAL_EPOCH_SHIFT     719468   /**< Days from 0000-03-01 to 1970-01-01. */
#define CAL_MARCH           3U       /**< The algorithm's years start in March. */
#define CAL_FEBRUARY        2U       /**< February. */
#define CAL_MONTH_SHIFT     9U       /**< Moves January and February to the end of the year before. */
#define CAL_DAYS_5_MONTHS   153U     /**< Days in five months from March: the month-length cycle. */
#define CAL_MONTH_DIVISOR   5U       /**< Divides that cycle into months. */
#define CAL_ROUND           2U       /**< Rounds the month cycle to whole days. */
#define CAL_DAYS_PER_YEAR   365U     /**< Days in a common year. */
#define CAL_LEAP_EVERY      4U       /**< A leap year every 4 years ... */
#define CAL_NO_LEAP_EVERY   100U     /**< ... but not every 100 (every 400 again is in CAL_DAYS_PER_ERA). */
#define CAL_THURSDAY_MON0   3        /**< 1970-01-01 was a Thursday: 3 counting from Monday = 0. */
#define CAL_WEEK            7        /**< Days in a week. */

static char s_folder[POMO_FOLDER_BYTES];   /**< The folder in use, "" before pomo_store_init(). */

static int32_t days_from_civil(int32_t year, uint32_t month, uint32_t day);
static void path_of(char *out, const char *name);
static void trim_end(char *s);

/* ---- Calls ---- */

bool pomo_store_init(void)
{
    char path[POMO_PATH_BYTES];

    if ( true == kode_file_create_folder(POMO_FOLDER_CARD) )
    {
        (void)snprintf(s_folder, sizeof(s_folder), "%s", POMO_FOLDER_CARD);
    }
    else if ( true == kode_file_create_folder(POMO_FOLDER_FLASH) )
    {
        (void)snprintf(s_folder, sizeof(s_folder), "%s", POMO_FOLDER_FLASH);
    }
    else
    {
        s_folder[0] = '\0';
        return false;
    }
    path_of(path, POMO_LABELS_NAME);
    if ( false == kode_file_exists(path) )
    {
        (void)kode_file_write(path, POMO_LABELS_DEFAULT);
    }
    return true;
}

const char *pomo_store_folder(void)
{
    return s_folder;
}

uint32_t pomo_store_labels(char labels[POMO_LABELS_MAX][POMO_LABEL_BYTES])
{
    char path[POMO_PATH_BYTES];
    const char *text;
    const char *p;
    uint32_t n = 0U;

    path_of(path, POMO_LABELS_NAME);
    text = kode_file_read(path);
    p = text;
    while ( (NULL != p) && ('\0' != *p) && (POMO_LABELS_MAX > n) )
    {
        const char *end = strchr(p, '\n');
        size_t len;

        if ( NULL == end )
        {
            len = strlen(p);
        }
        else
        {
            len = (size_t)(end - p);
        }
        if ( (0U < len) && (POMO_COMMENT != *p) )
        {
            if ( (POMO_LABEL_BYTES - 1U) < len )
            {
                len = POMO_LABEL_BYTES - 1U;
            }
            (void)memcpy(labels[n], p, len);
            labels[n][len] = '\0';
            for ( size_t i = 0U; len > i; i++ )
            {
                if ( ',' == labels[n][i] )
                {
                    labels[n][i] = ' ';   /* as the log writes it, so its minutes are found again */
                }
            }
            trim_end(labels[n]);
            if ( '\0' != labels[n][0] )
            {
                n++;
            }
        }
        if ( NULL == end )
        {
            break;
        }
        p = end + 1;
    }
    if ( 0U == n )
    {
        /* A missing or empty file still leaves one label to start with. */
        (void)snprintf(labels[0], POMO_LABEL_BYTES, "%s", "Focus");
        n = 1U;
    }
    return n;
}

bool pomo_store_append(const pomo_session_t *s, const char *label)
{
    char path[POMO_PATH_BYTES];
    char line[POMO_LINE_BYTES];
    char clean[POMO_LABEL_BYTES];
    const char *status = POMO_END_DONE;
    size_t i;

    if ( (NULL == s) || (NULL == label) || ('\0' == s_folder[0]) )
    {
        return false;
    }
    (void)snprintf(clean, sizeof(clean), "%s", label);
    for ( i = 0U; '\0' != clean[i]; i++ )
    {
        if ( ',' == clean[i] )
        {
            clean[i] = ' ';
        }
    }
    if ( POMO_STOPPED == s->end )
    {
        status = POMO_END_STOPPED;
    }
    (void)snprintf(line, sizeof(line), "%lld,%04u-%02u-%02u,%02u:%02u,%s,%u,%u,%s\n",
                   (long long)s->start_unix, (unsigned)s->year, (unsigned)s->month, (unsigned)s->day,
                   (unsigned)s->hour, (unsigned)s->minute, clean, (unsigned)s->planned_min,
                   (unsigned)s->actual_min, status);
    path_of(path, POMO_LOG_NAME);
    if ( false == kode_file_exists(path) )
    {
        if ( false == kode_file_write(path, POMO_LOG_HEADER) )
        {
            return false;
        }
    }
    return kode_file_append(path, line);
}

bool pomo_store_stats(pomo_stats_t *st, const pomo_session_t *today,
                      char labels[POMO_LABELS_MAX][POMO_LABEL_BYTES], uint32_t n_labels,
                      uint32_t goal, uint16_t view_year, uint8_t view_month)
{
    static uint16_t done_by_age[POMO_STREAK_DAYS];   /**< Sessions finished, by days before today. */
    char path[POMO_PATH_BYTES];
    const char *text;
    const char *p;
    int32_t today_days = 0;
    bool dated_today = false;
    int32_t age;

    if ( NULL == st )
    {
        return false;
    }
    (void)memset(st, 0, sizeof(*st));
    (void)memset(done_by_age, 0, sizeof(done_by_age));
    if ( 0U == goal )
    {
        goal = 1U;
    }
    if ( (NULL != today) && (0U != today->year) )
    {
        today_days = days_from_civil((int32_t)today->year, today->month, today->day);
        dated_today = true;
    }

    path_of(path, POMO_LOG_NAME);
    if ( false == kode_file_exists(path) )
    {
        return true;   /* No session yet: every count is 0. */
    }
    text = kode_file_read(path);
    if ( NULL == text )
    {
        return false;
    }

    for ( p = text; '\0' != *p; )
    {
        char line[POMO_LINE_BYTES];
        char *field[POMO_FIELDS];
        const char *end = strchr(p, '\n');
        size_t len;
        uint32_t n = 0U;
        char *q;
        unsigned int year;
        unsigned int month;
        unsigned int day;
        uint32_t hour;
        uint32_t actual;
        bool done;
        uint32_t li;

        if ( NULL == end )
        {
            len = strlen(p);
        }
        else
        {
            len = (size_t)(end - p);
        }
        if ( (POMO_LINE_BYTES - 1U) < len )
        {
            len = POMO_LINE_BYTES - 1U;
        }
        (void)memcpy(line, p, len);
        line[len] = '\0';
        trim_end(line);
        if ( NULL == end )
        {
            p += strlen(p);
        }
        else
        {
            p = end + 1;
        }

        field[n++] = line;
        for ( q = line; ('\0' != *q) && (POMO_FIELDS > n); q++ )
        {
            if ( ',' == *q )
            {
                *q = '\0';
                field[n++] = q + 1;
            }
        }
        if ( (POMO_FIELDS != n) || ('-' == field[0][0] && '1' == field[0][1] && '\0' == field[0][2]) )
        {
            if ( POMO_FIELDS == n )
            {
                st->undated++;
            }
            continue;   /* The header, a broken line, or a session without a date. */
        }
        if ( 3 != sscanf(field[1], "%4u-%2u-%2u", &year, &month, &day) )
        {
            continue;
        }
        hour = (uint32_t)strtoul(field[2], NULL, 10);
        actual = (uint32_t)strtoul(field[5], NULL, 10);
        done = (0 == strcmp(field[6], POMO_END_DONE));

        if ( (view_year == year) && (view_month == month) && (1U <= day) && (POMO_MONTH_DAYS >= day) )
        {
            st->month_min[day - 1U] += actual;
        }
        if ( false == dated_today )
        {
            continue;
        }
        age = today_days - days_from_civil((int32_t)year, month, day);
        if ( 0 > age )
        {
            continue;   /* A date after today: the clock was wrong then or is now. */
        }
        if ( 0 == age )
        {
            st->today_min += actual;
            if ( true == done )
            {
                st->today_done++;
            }
        }
        if ( POMO_WEEK_DAYS > age )
        {
            st->week_min += actual;
            if ( true == done )
            {
                st->week_done++;
            }
            else
            {
                st->week_stopped++;
            }
        }
        if ( POMO_RECENT_DAYS > age )
        {
            li = n_labels;   /* "any other label" unless it matches one */
            for ( uint32_t i = 0U; n_labels > i; i++ )
            {
                if ( 0 == strcmp(field[3], labels[i]) )
                {
                    li = i;
                    break;
                }
            }
            if ( POMO_LABELS_MAX < li )
            {
                li = POMO_LABELS_MAX;
            }
            st->label_min[li] += actual;
            if ( POMO_HOURS > hour )
            {
                st->hour_min[hour] += actual;
            }
        }
        if ( (POMO_STREAK_DAYS > age) && (true == done) && (UINT16_MAX > done_by_age[age]) )
        {
            done_by_age[age]++;
        }
    }

    if ( true == dated_today )
    {
        /* Today still open does not break the streak: count from yesterday until it meets the goal. */
        int32_t first = 0;

        if ( goal > done_by_age[0] )
        {
            first = 1;
        }
        for ( age = first; POMO_STREAK_DAYS > age; age++ )
        {
            if ( goal > done_by_age[age] )
            {
                break;
            }
            st->streak_days++;
        }
    }
    return true;
}

uint8_t pomo_days_in_month(uint16_t year, uint8_t month)
{
    int32_t next_days;

    if ( 12U == month )
    {
        next_days = days_from_civil((int32_t)year + 1, 1U, 1U);
    }
    else
    {
        next_days = days_from_civil((int32_t)year, (uint32_t)month + 1U, 1U);
    }
    return (uint8_t)(next_days - days_from_civil((int32_t)year, month, 1U));
}

uint8_t pomo_weekday_monday0(uint16_t year, uint8_t month, uint8_t day)
{
    int32_t d = days_from_civil((int32_t)year, month, day) + CAL_THURSDAY_MON0;
    int32_t w = d % CAL_WEEK;

    if ( 0 > w )
    {
        w += CAL_WEEK;
    }
    return (uint8_t)w;
}

/* ---- Helpers ---- */

/**
 * @brief Days from 1970-01-01 to a date (H. Hinnant's days_from_civil).
 * @param year  The year.
 * @param month 1 to 12.
 * @param day   1 to 31.
 * @return The days, negative before 1970.
 */
static int32_t days_from_civil(int32_t year, uint32_t month, uint32_t day)
{
    int32_t era;
    uint32_t yoe;
    uint32_t doy;
    uint32_t doe;

    if ( CAL_FEBRUARY >= month )
    {
        year -= 1;
    }
    if ( 0 <= year )
    {
        era = year / CAL_YEARS_PER_ERA;
    }
    else
    {
        era = (year - (CAL_YEARS_PER_ERA - 1)) / CAL_YEARS_PER_ERA;
    }
    yoe = (uint32_t)(year - (era * CAL_YEARS_PER_ERA));
    if ( CAL_FEBRUARY < month )
    {
        doy = (((CAL_DAYS_5_MONTHS * (month - CAL_MARCH)) + CAL_ROUND) / CAL_MONTH_DIVISOR) + day - 1U;
    }
    else
    {
        doy = (((CAL_DAYS_5_MONTHS * (month + CAL_MONTH_SHIFT)) + CAL_ROUND) / CAL_MONTH_DIVISOR) + day - 1U;
    }
    doe = (yoe * CAL_DAYS_PER_YEAR) + (yoe / CAL_LEAP_EVERY) - (yoe / CAL_NO_LEAP_EVERY) + doy;
    return (era * CAL_DAYS_PER_ERA) + (int32_t)doe - CAL_EPOCH_SHIFT;
}

/**
 * @brief Build the path of a file in the folder in use.
 * @param[out] out  At least POMO_PATH_BYTES.
 * @param name      The file's name.
 */
static void path_of(char *out, const char *name)
{
    (void)snprintf(out, POMO_PATH_BYTES, "%s/%s", s_folder, name);
}

/**
 * @brief Cut spaces, tabs and a carriage return off the end of a string.
 * @param s The string, changed in place.
 */
static void trim_end(char *s)
{
    size_t n = strlen(s);

    while ( (0U < n) && ((' ' == s[n - 1U]) || ('\t' == s[n - 1U]) || ('\r' == s[n - 1U])) )
    {
        s[--n] = '\0';
    }
}
