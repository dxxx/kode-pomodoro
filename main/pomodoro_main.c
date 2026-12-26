/* SPDX-License-Identifier: GPL-3.0-or-later */
/**
 * @file pomodoro_main.c
 * @brief Pomodoro: pick a label and a length, focus, take a break; every session is logged and counted.
 *
 * One screen at a time, rebuilt from the state below whenever the view
 * changes. The loop polls taps and the pad; nothing here runs in an Active
 * Object, so the file and screen calls may wait.
 */
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "esp_heap_caps.h"
#include "esp_log.h"

#include "kode.h"
#include "pomo_store.h"

/* What the launcher shows, and the category it files this app under. */
KODE_APP_MANIFEST("Pomodoro", "tools");

/* ---- Timing ---- */

#define LOOP_MS            50U       /**< One pass of the loop. */
#define MS_PER_S           1000U     /**< Milliseconds in a second. */
#define S_PER_MIN          60U       /**< Seconds in a minute. */
#define MS_PER_MIN         (MS_PER_S * S_PER_MIN) /**< Milliseconds in a minute. */
#define MIN_STEP           5U        /**< The +/- step of a focus length. */
#define MIN_LOW            5U        /**< The shortest focus. */
#define MIN_HIGH           180U      /**< The longest focus. */
#define MIN_DEFAULT        25U       /**< The first focus length offered. */
#define BREAK_SHORT        5U        /**< Break buttons, in minutes. */
#define BREAK_MEDIUM       10U       /**< Break buttons, in minutes. */
#define BREAK_LONG         15U       /**< Break buttons, in minutes. */

/* ---- Goal ---- */

#define GOAL_DEFAULT       4U        /**< Sessions a day for the streak, at first. */
#define GOAL_LOW           1U        /**< The smallest goal. */
#define GOAL_HIGH          16U       /**< The largest goal. */

/* ---- Settings, kept by kodeOS across runs (no secrets) ---- */

#define SET_GOAL           "pomo_goal"   /**< The daily goal. */
#define SET_MINUTES        "pomo_min"    /**< The last focus length. */
#define SET_NUMBER_BYTES   12U           /**< Bytes of a number kept as a setting. */

/* ---- Sound and light ---- */

#define TONE_END_HZ        880U      /**< The tone when a focus or a break ends. */
#define TONE_END_MS        350U      /**< Its length. */
#define TONE_TAP_HZ        1320U     /**< The short tone when a session starts. */
#define TONE_TAP_MS        60U       /**< Its length. */
#define LED_FOCUS_R        0x60U     /**< The LED while focusing: a dim red. */
#define LED_BREAK_G        0x50U     /**< The LED during a break: a dim green. */

/* ---- ProWebCare palette (0xRRGGBB) ---- */

#define PWC_TEAL           0x1C6B5EU   /**< Accent: buttons. */
#define PWC_MINT           0x8CC9BAU   /**< Light accent: big numbers, titles on canvas. */
#define PWC_PAPER          0xF5F3EEU   /**< Text. */
#define PWC_MUTED          0xA7AEA9U   /**< Quiet text. */
#define PWC_INK            0x111A16U   /**< Canvas background. */

/* ---- The month view ---- */

#define CAL_W              340U      /**< The month canvas's width. */
#define CAL_H              236U      /**< Its height: room for two buttons under it on a bare screen. */
#define CAL_TITLE_Y        6         /**< The month name's top. */
#define CAL_GRID_X         4         /**< The grid's left edge. */
#define CAL_GRID_Y         38        /**< The grid's top edge. */
#define CAL_CELL_W         44        /**< A day's width. */
#define CAL_CELL_H         28        /**< A day's height. */
#define CAL_PITCH_X        48        /**< From one day to the next across. */
#define CAL_PITCH_Y        33        /**< From one week to the next down. */
#define CAL_TEXT_DX        22        /**< The day number's x inside its cell: the middle. */
#define CAL_TEXT_DY        (-3)      /**< The day number's y inside its cell: the font keeps 7 rows free above a digit. */
#define CAL_COLS           7U        /**< Days of a week across. */
#define HEAT_LEVELS        5U        /**< Colours of the heat scale. */
#define HEAT_BRIGHT        3U        /**< From this level a day's number is dark, to be read on the bright colour. */
#define MONTHS             12U       /**< Months in a year. */

/** @brief Upper bounds, in minutes, of each heat level but the last. */
static const uint32_t HEAT_MAX_MIN[HEAT_LEVELS - 1U] = { 0U, 29U, 59U, 119U };

/** @brief The heat scale, 0xRRGGBB: none, a little, more, a lot, the most. */
static const uint32_t HEAT_RGB[HEAT_LEVELS] = { 0x22302BU, 0x1C4A41U, 0x1C6B5EU, 0x4E9A89U, 0x8CC9BAU };

/** @brief Month names for the month view's title. */
static const char *const MONTH_NAME[MONTHS] = {
    "January", "February", "March", "April", "May", "June",
    "July", "August", "September", "October", "November", "December",
};

/* ---- Views and their widgets ---- */

/** @brief The screen on the glass. */
typedef enum {
    V_HOME = 0,   /**< Today, streak, Start, Stats. */
    V_LABEL,      /**< Pick what to focus on. */
    V_MINUTES,    /**< Pick how long. */
    V_FOCUS,      /**< The focus countdown. */
    V_STOP_ASK,   /**< Stop the session early? */
    V_DONE,       /**< Saved; pick a break. */
    V_BREAK,      /**< The break countdown. */
    V_MONTH,      /**< The month heatmap. */
    V_WEEK,       /**< The last 7 days and the goal. */
    V_LABELS      /**< Minutes per label and the best hour. */
} view_t;

#define BUTTONS_MAX        (POMO_LABELS_MAX + 2U) /**< Buttons one view holds: every label and Back. */
#define LINE_BYTES         176U                   /**< Bytes of one line of text. */
#define CLOCK_BYTES        24U                    /**< Bytes of "mmm:ss", NUL included, with room the compiler can prove. */

static view_t        s_view;                       /**< The view on the glass. */
static kode_widget_t s_big;                        /**< The view's large number, 0 for none. */
static kode_widget_t s_line;                       /**< The view's line that changes, 0 for none. */
static kode_widget_t s_btn[BUTTONS_MAX];           /**< The view's buttons, by position. */

static char     s_labels[POMO_LABELS_MAX][POMO_LABEL_BYTES]; /**< The labels from the card. */
static uint32_t s_n_labels;                        /**< How many. */
static uint32_t s_label;                           /**< The label of the session being set up or run. */
static uint32_t s_minutes = MIN_DEFAULT;           /**< Its focus length. */
static uint32_t s_goal = GOAL_DEFAULT;             /**< Sessions a day for the streak. */
static bool     s_store_ok;                        /**< A folder for the log was found. */

static pomo_session_t s_session;                   /**< The session running: its start. */
static uint32_t s_run_ms;                          /**< Milliseconds focused before the last resume. */
static uint32_t s_run_from;                        /**< kode_uptime_ms() at the last resume. */
static bool     s_paused;                          /**< The countdown is paused. */
static uint32_t s_break_ms;                        /**< The break's length. */
static uint32_t s_break_from;                      /**< kode_uptime_ms() when it began. */
static uint32_t s_shown_s = UINT32_MAX;            /**< The seconds last drawn, to draw once a second. */
static uint16_t s_view_year;                       /**< The month view's year. */
static uint8_t  s_view_month;                      /**< The month view's month. */
static pomo_stats_t s_stats;                       /**< The last counts. */

/* ---- Helpers ---- */

/**
 * @brief Forget the widgets of the screen that is going away.
 */
static void forget_widgets(void)
{
    s_big = 0U;
    s_line = 0U;
    (void)memset(s_btn, 0, sizeof(s_btn));
}

/**
 * @brief Whether a button of this view was tapped.
 * @param i Its position.
 * @return true on a tap.
 */
static bool tapped(uint32_t i)
{
    bool hit = false;

    if ( (BUTTONS_MAX > i) && (0U != s_btn[i]) )
    {
        hit = kode_widget_was_pressed(s_btn[i]);
    }
    return hit;
}

/**
 * @brief Read a number kept as a setting.
 * @param key      The setting.
 * @param fallback What to use when none is kept.
 * @param low      The smallest allowed.
 * @param high     The largest allowed.
 * @return The value, within low..high.
 */
static uint32_t setting_number(const char *key, uint32_t fallback, uint32_t low, uint32_t high)
{
    const char *v = kode_setting_get(key);
    uint32_t n = fallback;

    if ( (NULL != v) && ('\0' != v[0]) )
    {
        n = (uint32_t)strtoul(v, NULL, 10);
    }
    if ( (low > n) || (high < n) )
    {
        n = fallback;
    }
    return n;
}

/**
 * @brief Keep a number as a setting.
 * @param key The setting.
 * @param n   The value.
 */
static void keep_number(const char *key, uint32_t n)
{
    char v[SET_NUMBER_BYTES];

    (void)snprintf(v, sizeof(v), "%lu", (unsigned long)n);
    (void)kode_setting_set(key, v);
}

/**
 * @brief Today's local date and time, if the clock is set.
 * @param[out] out Filled with the date (year 0 when the clock is not set).
 * @return true when the clock is set.
 */
static bool now_local(pomo_session_t *out)
{
    kode_time_t t;
    bool ok = kode_time_local(&t);

    (void)memset(out, 0, sizeof(*out));
    out->start_unix = -1;
    if ( true == ok )
    {
        out->start_unix = kode_time_unix();
        out->year = t.year;
        out->month = t.month;
        out->day = t.day;
        out->hour = t.hour;
        out->minute = t.minute;
    }
    return ok;
}

/**
 * @brief Count the statistics for today and the month view.
 */
static void recount(void)
{
    pomo_session_t today;
    const pomo_session_t *when = NULL;

    if ( true == now_local(&today) )
    {
        when = &today;
    }
    if ( false == pomo_store_stats(&s_stats, when, s_labels, s_n_labels, s_goal, s_view_year, s_view_month) )
    {
        (void)memset(&s_stats, 0, sizeof(s_stats));
    }
}

/**
 * @brief Milliseconds focused so far in the running session.
 * @return The count.
 */
static uint32_t focused_ms(void)
{
    uint32_t ms = s_run_ms;

    if ( false == s_paused )
    {
        ms += kode_uptime_ms() - s_run_from;
    }
    return ms;
}

/**
 * @brief Write a countdown as "mm:ss".
 * @param[out] out    CLOCK_BYTES or more.
 * @param left_ms     Milliseconds left.
 */
static void clock_text(char *out, uint32_t left_ms)
{
    uint32_t s = (left_ms + MS_PER_S - 1U) / MS_PER_S;   /* round up: 0:00 only at the end */

    (void)snprintf(out, CLOCK_BYTES, "%02lu:%02lu", (unsigned long)(s / S_PER_MIN),
                   (unsigned long)(s % S_PER_MIN));
}

/**
 * @brief Log the running session.
 * @param end How it ended.
 */
static void save_session(pomo_end_t end)
{
    s_session.planned_min = (uint16_t)s_minutes;
    s_session.end = end;
    if ( POMO_DONE == end )
    {
        s_session.actual_min = (uint16_t)s_minutes;
    }
    else
    {
        s_session.actual_min = (uint16_t)(focused_ms() / MS_PER_MIN);
    }
    if ( true == s_store_ok )
    {
        (void)pomo_store_append(&s_session, s_labels[s_label]);
    }
}

/**
 * @brief A palette colour as a kode colour.
 * @param rgb 0xRRGGBB.
 * @return The colour.
 */
static kode_color_t pal(uint32_t rgb)
{
    return kode_rgb((uint8_t)(rgb >> 16), (uint8_t)(rgb >> 8), (uint8_t)rgb);
}

/**
 * @brief Paint the view's widgets in the palette: buttons teal, the big number mint, the line paper.
 */
static void paint(void)
{
    for ( uint32_t i = 0U; BUTTONS_MAX > i; i++ )
    {
        if ( 0U != s_btn[i] )
        {
            (void)kode_widget_set_color(s_btn[i], pal(PWC_TEAL));
        }
    }
    if ( 0U != s_big )
    {
        (void)kode_widget_set_color(s_big, pal(PWC_MINT));
    }
    if ( 0U != s_line )
    {
        (void)kode_widget_set_color(s_line, pal(PWC_PAPER));
    }
}

/* ---- The hello face, at start ---- */

#define FACE_CX            205     /**< The face's centre across the glass. */
#define FACE_CY            230     /**< Its centre down the glass. */
#define FACE_R             150     /**< The face circle's radius. */
#define FACE_RGB           0x17211DU /**< The face's own colour. */
#define FACE_RING          3       /**< The mint ring around it. */
#define BROW_HALF          70      /**< Half the brow's width. */
#define BROW_T             14      /**< The brow's thickness. */
#define BROW_Y             (-40)   /**< The brow's line, from the centre. */
#define BROW_PEAK          16      /**< The brace's middle point, above the line. */
#define BROW_CURL          26      /**< How far the brace's ends turn down. */
#define MOUTH_W            46      /**< The mouth's width. */
#define MOUTH_H            46      /**< The mouth's height at rest. */
#define MOUTH_Y            24      /**< The mouth's top, from the centre. */
#define FACE_FRAMES        6U      /**< Frames of the greeting. */
#define FACE_FRAME_MS      140U    /**< Each frame's time. */
#define FACE_HOLD_MS       600U    /**< The face stays this long after the greeting. */

/** @brief The greeting: brow lift (px up) and mouth height (percent), frame by frame. */
static const int32_t FACE_BROW_UP[FACE_FRAMES] = { 0, 12, 0, 8, 0, 0 };
static const int32_t FACE_MOUTH_PCT[FACE_FRAMES] = { 100, 40, 112, 100, 100, 100 };

/* The part that moves: brow and mouth, well inside the circle, copied to the glass as one block. */
#define PART_X             125     /**< Its left edge. */
#define PART_Y             150     /**< Its top edge. */
#define PART_W             160     /**< Its width. */
#define PART_H             152     /**< Its height. */

/**
 * @brief Fill a rectangle of the moving part; glass coordinates, clipped.
 * @param px  The part's pixels.
 * @param x   Left column on the glass.
 * @param y   Top row on the glass.
 * @param w   Width.
 * @param h   Height.
 * @param c   The colour, RGB565.
 */
static void part_rect(uint16_t *px, int32_t x, int32_t y, int32_t w, int32_t h, uint16_t c)
{
    for ( int32_t j = y - PART_Y; (y - PART_Y + h) > j; j++ )
    {
        for ( int32_t i = x - PART_X; (x - PART_X + w) > i; i++ )
        {
            if ( (0 <= i) && (PART_W > i) && (0 <= j) && (PART_H > j) )
            {
                px[(j * PART_W) + i] = c;
            }
        }
    }
}

/**
 * @brief Fill a disc of the moving part; glass coordinates, clipped.
 * @param px  The part's pixels.
 * @param cx  Centre column on the glass.
 * @param cy  Centre row on the glass.
 * @param r   Radius.
 * @param c   The colour, RGB565.
 */
static void part_disc(uint16_t *px, int32_t cx, int32_t cy, int32_t r, uint16_t c)
{
    for ( int32_t j = -r; r >= j; j++ )
    {
        for ( int32_t i = -r; r >= i; i++ )
        {
            if ( ((i * i) + (j * j)) <= (r * r) )
            {
                part_rect(px, cx + i, cy + j, 1, 1, c);
            }
        }
    }
}

/**
 * @brief A palette colour as RGB565.
 * @param rgb 0xRRGGBB.
 * @return The colour.
 */
static uint16_t pal565(uint32_t rgb)
{
    return (uint16_t)(((rgb >> 8) & 0xF800U) | ((rgb >> 5) & 0x07E0U) | ((rgb >> 3) & 0x001FU));
}

/**
 * @brief Compose the brow and the mouth, then copy them to the glass in one call.
 * @param c        The canvas, the whole glass.
 * @param px       PART_W by PART_H pixels to work in.
 * @param brow_up  Pixels the brow is lifted.
 * @param mouth_pc The mouth's height in percent of rest.
 */
static void draw_part(kode_canvas_t c, uint16_t *px, int32_t brow_up, int32_t mouth_pc)
{
    int32_t by = FACE_CY + BROW_Y - brow_up;
    int32_t mh = (MOUTH_H * mouth_pc) / 100;
    uint16_t ink = pal565(PWC_PAPER);

    part_rect(px, PART_X, PART_Y, PART_W, PART_H, pal565(FACE_RGB));
    /* brace: two arms, a peak in the middle, ends curling down */
    part_rect(px, FACE_CX - BROW_HALF, by, (BROW_HALF * 2), BROW_T, ink);
    part_rect(px, FACE_CX - (BROW_T / 2), by - BROW_PEAK, BROW_T, BROW_PEAK + BROW_T, ink);
    part_disc(px, FACE_CX, by - BROW_PEAK, BROW_T / 2, ink);
    part_rect(px, FACE_CX - BROW_HALF, by, BROW_T, BROW_CURL, ink);
    part_rect(px, FACE_CX + BROW_HALF - BROW_T, by, BROW_T, BROW_CURL, ink);
    part_disc(px, FACE_CX - BROW_HALF + (BROW_T / 2), by + BROW_CURL, BROW_T / 2, ink);
    part_disc(px, FACE_CX + BROW_HALF - (BROW_T / 2), by + BROW_CURL, BROW_T / 2, ink);
    /* mouth: a square that squashes from its top */
    part_rect(px, FACE_CX - (MOUTH_W / 2), FACE_CY + MOUTH_Y + (MOUTH_H - mh), MOUTH_W, mh, ink);
    (void)kode_draw_pixels(c, PART_X, PART_Y, PART_W, PART_H, px, PART_W);
}

/**
 * @brief Show the hello face greeting full screen, then return.
 *
 * The circle is drawn once; each frame copies only the part that moves.
 */
static void splash(void)
{
    uint16_t *px = heap_caps_malloc(PART_W * PART_H * sizeof(uint16_t), MALLOC_CAP_SPIRAM);
    kode_canvas_t c = 0U;

    if ( NULL != px )
    {
        (void)kode_screen_new(NULL);
        c = kode_screen_add_canvas(KODE_CANVAS_WIDTH_MAX, KODE_CANVAS_HEIGHT_MAX);
    }
    if ( 0U != c )
    {
        (void)kode_canvas_fill(c, pal(PWC_INK));
        (void)kode_fill_circle(c, FACE_CX, FACE_CY, FACE_R + FACE_RING, pal(PWC_MINT));
        (void)kode_fill_circle(c, FACE_CX, FACE_CY, FACE_R, pal(FACE_RGB));
        uint32_t t0 = kode_uptime_ms();

        for ( uint32_t f = 0U; FACE_FRAMES > f; f++ )
        {
            draw_part(c, px, FACE_BROW_UP[f], FACE_MOUTH_PCT[f]);
            kode_delay(FACE_FRAME_MS);
        }
        ESP_LOGI("pomodoro", "start face: %u frames in %lu ms", (unsigned)FACE_FRAMES,
                 (unsigned long)(kode_uptime_ms() - t0));
        kode_delay(FACE_HOLD_MS);
    }
    heap_caps_free(px);
}

/* ---- Views ---- */

static void show(view_t v);

/**
 * @brief Draw the month heatmap on a canvas.
 * @param c The canvas.
 */
static void draw_month(kode_canvas_t c)
{
    char title[LINE_BYTES];
    uint8_t days = pomo_days_in_month(s_view_year, s_view_month);
    uint8_t first = pomo_weekday_monday0(s_view_year, s_view_month, 1U);

    (void)kode_canvas_fill(c, pal(PWC_INK));
    (void)snprintf(title, sizeof(title), "< %s %u >", MONTH_NAME[s_view_month - 1U], (unsigned)s_view_year);
    (void)kode_draw_text(c, (int32_t)(CAL_W / 2U), CAL_TITLE_Y, title, pal(PWC_MINT),
                         KODE_ALIGN_CENTER);
    for ( uint8_t d = 1U; days >= d; d++ )
    {
        uint32_t cell = (uint32_t)first + (uint32_t)d - 1U;
        int32_t x = CAL_GRID_X + ((int32_t)(cell % CAL_COLS) * CAL_PITCH_X);
        int32_t y = CAL_GRID_Y + ((int32_t)(cell / CAL_COLS) * CAL_PITCH_Y);
        uint32_t min = s_stats.month_min[d - 1U];
        uint32_t level = HEAT_LEVELS - 1U;
        uint32_t ink = PWC_PAPER;
        uint32_t rgb;
        char num[4];

        for ( uint32_t i = 0U; (HEAT_LEVELS - 1U) > i; i++ )
        {
            if ( HEAT_MAX_MIN[i] >= min )
            {
                level = i;
                break;
            }
        }
        rgb = HEAT_RGB[level];
        if ( HEAT_BRIGHT <= level )
        {
            ink = PWC_INK;
        }
        (void)kode_fill_rect(c, x, y, CAL_CELL_W, CAL_CELL_H,
                             kode_rgb((uint8_t)(rgb >> 16), (uint8_t)(rgb >> 8), (uint8_t)rgb));
        (void)snprintf(num, sizeof(num), "%u", (unsigned)d);
        (void)kode_draw_text(c, x + CAL_TEXT_DX, y + CAL_TEXT_DY, num, pal(ink), KODE_ALIGN_CENTER);
    }
}

/**
 * @brief Put a view on the glass, built from the state.
 * @param v The view.
 */
static void show(view_t v)
{
    char a[LINE_BYTES];
    char b[LINE_BYTES];

    forget_widgets();
    s_view = v;
    /* A press the last view did not use must not act on this one: the minutes once opened at 20 instead of 25. */
    (void)kode_button_was_pressed(KODE_BUTTON_UP);
    (void)kode_button_was_pressed(KODE_BUTTON_DOWN);
    (void)kode_button_was_pressed(KODE_BUTTON_LEFT);
    (void)kode_button_was_pressed(KODE_BUTTON_RIGHT);
    s_shown_s = UINT32_MAX;
    switch ( v )
    {
        case V_HOME:
        {
            pomo_session_t today;
            bool clock = now_local(&today);

            (void)kode_led_set_color(kode_rgb(0U, 0U, 0U));
            if ( true == clock )
            {
                s_view_year = today.year;
                s_view_month = today.month;
            }
            recount();
            (void)kode_screen_new("Pomodoro");
            (void)snprintf(a, sizeof(a), "%lu/%lu", (unsigned long)s_stats.today_done, (unsigned long)s_goal);
            s_big = kode_screen_add_value(a, "today");
            (void)snprintf(b, sizeof(b), "Streak %lu days, %lu min today", (unsigned long)s_stats.streak_days,
                           (unsigned long)s_stats.today_min);
            (void)kode_screen_add_text(b);
            if ( false == clock )
            {
                (void)kode_screen_add_text("Clock not set: connect kodeOS to Wi-Fi once");
            }
            if ( false == s_store_ok )
            {
                (void)kode_screen_add_text("No card or flash folder: sessions are not saved");
            }
            s_btn[0] = kode_screen_add_button("Start");
            s_btn[1] = kode_screen_add_button("Stats");

            break;
        }
        case V_LABEL:
        {
            (void)kode_screen_new("Focus on");
            for ( uint32_t i = 0U; s_n_labels > i; i++ )
            {
                s_btn[i] = kode_screen_add_button(s_labels[i]);
            }
            s_btn[POMO_LABELS_MAX] = kode_screen_add_button("Back");
            break;
        }
        case V_MINUTES:
        {
            (void)kode_screen_new(s_labels[s_label]);
            (void)snprintf(a, sizeof(a), "%lu", (unsigned long)s_minutes);
            s_big = kode_screen_add_value(a, "min");
            s_btn[0] = kode_screen_add_button("- 5");
            s_btn[1] = kode_screen_add_button("+ 5");
            s_btn[2] = kode_screen_add_button("Go");
            s_btn[3] = kode_screen_add_button("Back");
            break;
        }
        case V_FOCUS:
        {
            (void)kode_screen_new(s_labels[s_label]);
            clock_text(a, (s_minutes * MS_PER_MIN) - focused_ms());
            s_big = kode_screen_add_value(a, NULL);
            if ( true == s_paused )
            {
                s_line = kode_screen_add_text("Paused");
                s_btn[0] = kode_screen_add_button("Resume");
            }
            else
            {
                s_line = kode_screen_add_text("Focus");
                s_btn[0] = kode_screen_add_button("Pause");
            }
            s_btn[1] = kode_screen_add_button("Stop");
            break;
        }
        case V_STOP_ASK:
        {
            (void)kode_screen_new("Stop session?");
            (void)kode_screen_add_text("It is saved as stopped, with the minutes so far.");
            s_btn[0] = kode_screen_add_button("Stop session");
            s_btn[1] = kode_screen_add_button("Keep going");
            break;
        }
        case V_DONE:
        {
            (void)kode_screen_new("Done");
            (void)snprintf(a, sizeof(a), "%s: %lu min saved", s_labels[s_label], (unsigned long)s_minutes);
            (void)kode_screen_add_text(a);
            s_btn[0] = kode_screen_add_button("5 min break");
            s_btn[1] = kode_screen_add_button("10 min break");
            s_btn[2] = kode_screen_add_button("15 min break");
            s_btn[3] = kode_screen_add_button("Skip break");
            break;
        }
        case V_BREAK:
        {
            (void)kode_led_set_color(kode_rgb(0U, LED_BREAK_G, 0U));
            (void)kode_screen_new("Break");
            clock_text(a, s_break_ms);
            s_big = kode_screen_add_value(a, NULL);
            s_btn[0] = kode_screen_add_button("End break");
            break;
        }
        case V_MONTH:
        {
            kode_canvas_t c;

            recount();
            (void)kode_screen_new(NULL);
            c = kode_screen_add_canvas(CAL_W, CAL_H);
            if ( 0U != c )
            {
                draw_month(c);
            }
            else
            {
                (void)snprintf(a, sizeof(a), "%s %u", MONTH_NAME[s_view_month - 1U], (unsigned)s_view_year);
                (void)kode_screen_add_text(a);
            }
            s_btn[0] = kode_screen_add_button("More stats");
            s_btn[1] = kode_screen_add_button("Back");
            break;
        }
        case V_WEEK:
        {
            recount();
            (void)kode_screen_new("Last 7 days");
            (void)snprintf(a, sizeof(a), "%lu", (unsigned long)s_stats.week_min);
            s_big = kode_screen_add_value(a, "min");
            (void)snprintf(b, sizeof(b), "Finished %lu, stopped %lu", (unsigned long)s_stats.week_done,
                           (unsigned long)s_stats.week_stopped);
            (void)kode_screen_add_text(b);
            (void)snprintf(b, sizeof(b), "Daily goal %lu, streak %lu days", (unsigned long)s_goal,
                           (unsigned long)s_stats.streak_days);
            s_line = kode_screen_add_text(b);
            s_btn[0] = kode_screen_add_button("Goal -");
            s_btn[1] = kode_screen_add_button("Goal +");
            s_btn[2] = kode_screen_add_button("Labels");
            s_btn[3] = kode_screen_add_button("Back");
            break;
        }
        case V_LABELS:
        {
            uint32_t best = 0U;
            uint32_t best_min = 0U;

            recount();
            (void)kode_screen_new("Last 30 days");
            for ( uint32_t i = 0U; s_n_labels > i; i++ )
            {
                (void)snprintf(a, sizeof(a), "%s %lu min", s_labels[i], (unsigned long)s_stats.label_min[i]);
                (void)kode_screen_add_text(a);
            }
            if ( 0U != s_stats.label_min[s_n_labels] )
            {
                (void)snprintf(a, sizeof(a), "Other labels %lu min", (unsigned long)s_stats.label_min[s_n_labels]);
                (void)kode_screen_add_text(a);
            }
            for ( uint32_t h = 0U; POMO_HOURS > h; h++ )
            {
                if ( best_min < s_stats.hour_min[h] )
                {
                    best_min = s_stats.hour_min[h];
                    best = h;
                }
            }
            if ( 0U != best_min )
            {
                (void)snprintf(a, sizeof(a), "Best hour: %02lu:00", (unsigned long)best);
                (void)kode_screen_add_text(a);
            }
            s_btn[0] = kode_screen_add_button("Back");
            break;
        }
        default:
        {
            break;
        }
    }
    paint();
}

/**
 * @brief Move the month view by one month.
 * @param forward true for the next month, false for the one before.
 */
static void step_month(bool forward)
{
    if ( true == forward )
    {
        if ( MONTHS == s_view_month )
        {
            s_view_month = 1U;
            s_view_year++;
        }
        else
        {
            s_view_month++;
        }
    }
    else
    {
        if ( 1U == s_view_month )
        {
            s_view_month = (uint8_t)MONTHS;
            s_view_year--;
        }
        else
        {
            s_view_month--;
        }
    }
    show(V_MONTH);
}

/**
 * @brief Start a focus session with the chosen label and length.
 */
static void start_focus(void)
{
    keep_number(SET_MINUTES, s_minutes);
    (void)now_local(&s_session);
    s_run_ms = 0U;
    s_run_from = kode_uptime_ms();
    s_paused = false;
    (void)kode_audio_tone((uint16_t)TONE_TAP_HZ, TONE_TAP_MS);
    (void)kode_led_set_color(kode_rgb(0U, LED_FOCUS_R, LED_FOCUS_R));
    show(V_FOCUS);
}

/**
 * @brief One pass of the view's input and clock.
 */
static void step(void)
{
    char a[CLOCK_BYTES];

    switch ( s_view )
    {
        case V_HOME:
        {
            if ( true == tapped(0U) )
            {
                show(V_LABEL);
            }
            else if ( true == tapped(1U) )
            {
                show(V_MONTH);
            }
            break;
        }
        case V_LABEL:
        {
            for ( uint32_t i = 0U; s_n_labels > i; i++ )
            {
                if ( true == tapped(i) )
                {
                    s_label = i;
                    show(V_MINUTES);
                    return;
                }
            }
            if ( true == tapped(POMO_LABELS_MAX) )
            {
                show(V_HOME);
            }
            break;
        }
        case V_MINUTES:
        {
            bool less = tapped(0U) || kode_button_was_pressed(KODE_BUTTON_DOWN);
            bool more = tapped(1U) || kode_button_was_pressed(KODE_BUTTON_UP);

            if ( (true == less) && (MIN_LOW < s_minutes) )
            {
                s_minutes -= MIN_STEP;
            }
            if ( (true == more) && (MIN_HIGH > s_minutes) )
            {
                s_minutes += MIN_STEP;
            }
            if ( (true == less) || (true == more) )
            {
                (void)kode_widget_set_text(s_big, "%lu", (unsigned long)s_minutes);
            }
            if ( true == tapped(2U) )
            {
                start_focus();
            }
            else if ( true == tapped(3U) )
            {
                show(V_LABEL);
            }
            break;
        }
        case V_FOCUS:
        case V_STOP_ASK:
        {
            uint32_t total = s_minutes * MS_PER_MIN;
            uint32_t done_ms = focused_ms();

            if ( total <= done_ms )
            {
                save_session(POMO_DONE);
                (void)kode_led_set_color(kode_rgb(0U, 0U, 0U));
                (void)kode_audio_tone((uint16_t)TONE_END_HZ, TONE_END_MS);
                show(V_DONE);
                break;
            }
            if ( V_FOCUS == s_view )
            {
                uint32_t left_s = (total - done_ms) / MS_PER_S;

                if ( left_s != s_shown_s )
                {
                    s_shown_s = left_s;
                    clock_text(a, total - done_ms);
                    (void)kode_widget_set_text(s_big, "%s", a);
                }
                if ( true == tapped(0U) )
                {
                    if ( true == s_paused )
                    {
                        s_run_from = kode_uptime_ms();
                        s_paused = false;
                    }
                    else
                    {
                        s_run_ms = focused_ms();
                        s_paused = true;
                    }
                    show(V_FOCUS);
                }
                else if ( true == tapped(1U) )
                {
                    show(V_STOP_ASK);
                }
            }
            else
            {
                if ( true == tapped(0U) )
                {
                    save_session(POMO_STOPPED);
                    show(V_HOME);
                }
                else if ( true == tapped(1U) )
                {
                    show(V_FOCUS);
                }
            }
            break;
        }
        case V_DONE:
        {
            static const uint32_t BREAK_MIN[3] = { BREAK_SHORT, BREAK_MEDIUM, BREAK_LONG };

            for ( uint32_t i = 0U; 3U > i; i++ )
            {
                if ( true == tapped(i) )
                {
                    s_break_ms = BREAK_MIN[i] * MS_PER_MIN;
                    s_break_from = kode_uptime_ms();
                    show(V_BREAK);
                    return;
                }
            }
            if ( true == tapped(3U) )
            {
                show(V_HOME);
            }
            break;
        }
        case V_BREAK:
        {
            uint32_t gone = kode_uptime_ms() - s_break_from;

            if ( (s_break_ms <= gone) || (true == tapped(0U)) )
            {
                if ( s_break_ms <= gone )
                {
                    (void)kode_audio_tone((uint16_t)TONE_END_HZ, TONE_END_MS);
                }
                show(V_HOME);
            }
            else if ( ((s_break_ms - gone) / MS_PER_S) != s_shown_s )
            {
                s_shown_s = (s_break_ms - gone) / MS_PER_S;
                clock_text(a, s_break_ms - gone);
                (void)kode_widget_set_text(s_big, "%s", a);
            }
            break;
        }
        case V_MONTH:
        {
            if ( true == kode_button_was_pressed(KODE_BUTTON_LEFT) )
            {
                step_month(false);
            }
            else if ( true == kode_button_was_pressed(KODE_BUTTON_RIGHT) )
            {
                step_month(true);
            }
            else if ( true == tapped(0U) )
            {
                show(V_WEEK);
            }
            else if ( true == tapped(1U) )
            {
                show(V_HOME);
            }
            break;
        }
        case V_WEEK:
        {
            bool changed = false;

            if ( (true == tapped(0U)) && (GOAL_LOW < s_goal) )
            {
                s_goal--;
                changed = true;
            }
            else if ( (true == tapped(1U)) && (GOAL_HIGH > s_goal) )
            {
                s_goal++;
                changed = true;
            }
            else if ( true == tapped(2U) )
            {
                show(V_LABELS);
            }
            else if ( true == tapped(3U) )
            {
                show(V_MONTH);
            }
            if ( true == changed )
            {
                keep_number(SET_GOAL, s_goal);
                show(V_WEEK);   /* the streak depends on the goal: count again */
            }
            break;
        }
        case V_LABELS:
        {
            if ( true == tapped(0U) )
            {
                show(V_WEEK);
            }
            break;
        }
        default:
        {
            break;
        }
    }
}

/* ---- Entry ---- */

/**
 * @brief ESP-IDF's entry point: read the labels and settings, then run the views.
 */
void app_main(void)
{
    kode_init();

    s_store_ok = pomo_store_init();
    s_n_labels = pomo_store_labels(s_labels);
    s_goal = setting_number(SET_GOAL, GOAL_DEFAULT, GOAL_LOW, GOAL_HIGH);
    s_minutes = setting_number(SET_MINUTES, MIN_DEFAULT, MIN_LOW, MIN_HIGH);
    s_view_year = 0U;
    s_view_month = 1U;

    splash();
    show(V_HOME);
    for ( ;; )
    {
        step();
        kode_delay(LOOP_MS);
    }
}
