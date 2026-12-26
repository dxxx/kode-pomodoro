/* SPDX-License-Identifier: GPL-3.0-or-later */
/**
 * @file pomo_store.h
 * @brief The session log and the labels on the card (or the flash), and the statistics read from them.
 *
 * The log is a plain CSV anyone can open: one line a session,
 * `start_unix,date,time,label,planned_min,actual_min,status`. The labels are a
 * text file, one label a line, so a user renames them without a keyboard on
 * the Dot.
 */
#ifndef POMO_STORE_H_
#define POMO_STORE_H_

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* ---- Limits ---- */

#define POMO_LABELS_MAX   6U    /**< Labels offered at the start of a session. */
#define POMO_LABEL_BYTES  24U   /**< Bytes of one label, NUL included. */
#define POMO_HOURS        24U   /**< Hours of a day, for the best-hour count. */
#define POMO_MONTH_DAYS   31U   /**< Days the month view can hold. */

/* ---- Types ---- */

/** @brief How a session ended. */
typedef enum {
    POMO_DONE = 0,   /**< The timer ran out. */
    POMO_STOPPED     /**< The user stopped it early. */
} pomo_end_t;

/** @brief One finished or stopped focus session. */
typedef struct {
    int64_t    start_unix;    /**< When it started, Unix seconds; -1 when the clock was not set. */
    uint16_t   year;          /**< Its local date, 0 when the clock was not set. */
    uint8_t    month;         /**< 1 to 12. */
    uint8_t    day;           /**< 1 to 31. */
    uint8_t    hour;          /**< 0 to 23, local. */
    uint8_t    minute;        /**< 0 to 59, local. */
    uint16_t   planned_min;   /**< The length chosen. */
    uint16_t   actual_min;    /**< The minutes focused. */
    pomo_end_t end;           /**< How it ended. */
} pomo_session_t;

/** @brief Everything the stats screens show, counted from the log. */
typedef struct {
    uint32_t today_done;                       /**< Sessions finished today. */
    uint32_t today_min;                        /**< Minutes focused today. */
    uint32_t streak_days;                      /**< Days in a row, up to today, that met the goal. */
    uint32_t week_done;                        /**< Sessions finished in the last 7 days. */
    uint32_t week_stopped;                     /**< Sessions stopped early in the last 7 days. */
    uint32_t week_min;                         /**< Minutes focused in the last 7 days. */
    uint32_t label_min[POMO_LABELS_MAX + 1U];  /**< Minutes per label, last 30 days; the last slot is any other label. */
    uint32_t hour_min[POMO_HOURS];             /**< Minutes by starting hour, last 30 days. */
    uint32_t month_min[POMO_MONTH_DAYS];       /**< Minutes per day of the month asked for. */
    uint32_t undated;                          /**< Sessions logged while the clock was not set. */
} pomo_stats_t;

/* ---- Calls ---- */

/**
 * @brief Choose the folder (card first, else flash) and write the default labels if there are none.
 * @return true when a folder is ready; false when neither the card nor the flash takes one.
 */
bool pomo_store_init(void);

/**
 * @brief The folder in use, such as "sd/pomodoro".
 * @return The path; "" before pomo_store_init() succeeded.
 */
const char *pomo_store_folder(void);

/**
 * @brief Read the labels file.
 * @param labels Receives up to POMO_LABELS_MAX labels.
 * @return How many labels were read, at least 1.
 */
uint32_t pomo_store_labels(char labels[POMO_LABELS_MAX][POMO_LABEL_BYTES]);

/**
 * @brief Append one session to the log.
 * @param s     The session.
 * @param label Its label; a comma in it is written as a space.
 * @return true when the line is on the card; false otherwise.
 */
bool pomo_store_append(const pomo_session_t *s, const char *label);

/**
 * @brief Count the statistics from the log.
 * @param st         Filled in.
 * @param today      Today's local date (year, month, day used), or NULL when the clock is not set.
 * @param labels     The current labels, to sort minutes by.
 * @param n_labels   How many labels.
 * @param goal       Sessions a day that count towards the streak.
 * @param view_year  The month the month view shows: its year.
 * @param view_month And its month, 1 to 12.
 * @return true when the log was read (an empty or missing log counts); false when it could not be read.
 */
bool pomo_store_stats(pomo_stats_t *st, const pomo_session_t *today,
                      char labels[POMO_LABELS_MAX][POMO_LABEL_BYTES], uint32_t n_labels,
                      uint32_t goal, uint16_t view_year, uint8_t view_month);

/**
 * @brief Days in a month.
 * @param year  The year.
 * @param month 1 to 12.
 * @return 28 to 31.
 */
uint8_t pomo_days_in_month(uint16_t year, uint8_t month);

/**
 * @brief Day of the week of a date.
 * @param year  The year.
 * @param month 1 to 12.
 * @param day   1 to 31.
 * @return 0 = Monday to 6 = Sunday.
 */
uint8_t pomo_weekday_monday0(uint16_t year, uint8_t month, uint8_t day);

#ifdef __cplusplus
}
#endif

#endif /* POMO_STORE_H_ */
