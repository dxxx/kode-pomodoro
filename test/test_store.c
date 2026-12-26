/* Host test of the log and the statistics against sessions whose answers are worked out by hand.
 * Run: test/run.sh */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include "kode.h"
#include "pomo_store.h"
static char root[200], buf[1 << 20];
static const char *P(const char *p) { static char b[400]; snprintf(b, sizeof b, "%s/%s", root, p); return b; }
bool kode_file_create_folder(const char *p) { char b[400]; snprintf(b, sizeof b, "%s", P(p)); char *s = strrchr(b, '/'); *s = 0; mkdir(b, 0755); *s = '/'; mkdir(b, 0755); return true; }
bool kode_file_exists(const char *p) { struct stat s; return 0 == stat(P(p), &s); }
static bool put(const char *p, const char *t, const char *m) { FILE *f = fopen(P(p), m); if (!f) return false; fputs(t, f); return 0 == fclose(f); }
bool kode_file_write(const char *p, const char *t) { return put(p, t, "w"); }
bool kode_file_append(const char *p, const char *t) { return put(p, t, "a"); }
const char *kode_file_read(const char *p) { FILE *f = fopen(P(p), "r"); if (!f) return NULL; size_t n = fread(buf, 1, sizeof buf - 1, f); buf[n] = 0; fclose(f); return buf; }
static int bad, n;
#define EQ(a, b) do { long x = (long)(a), y = (long)(b); n++; if (x != y) { bad++; printf("FAIL line %d: %s = %ld, want %ld\n", __LINE__, #a, x, y); } } while (0)
static void add(int y, int mo, int d, int h, int min, pomo_end_t e, const char *l) {
    pomo_session_t s = { .start_unix = 1700000000, .year = y, .month = mo, .day = d, .hour = h, .planned_min = 25, .actual_min = min, .end = e };
    EQ(pomo_store_append(&s, l), 1); }
int main(int c, char **v) {
    (void)c; snprintf(root, sizeof root, "%s", v[1]);
    char lab[POMO_LABELS_MAX][POMO_LABEL_BYTES]; pomo_stats_t st; pomo_session_t today = { .year = 2027, .month = 1, .day = 2 };
    EQ(pomo_store_init(), 1); uint32_t nl = pomo_store_labels(lab);
    EQ(nl, 6); EQ(strcmp(lab[0], "Work"), 0); EQ(strcmp(lab[5], "Other"), 0);
    EQ(pomo_store_stats(&st, &today, lab, nl, 2, 2027, 1), 1); EQ(st.today_done, 0); EQ(st.streak_days, 0);
    add(2027, 1, 2, 9, 25, POMO_DONE, "Work");      /* today, one of goal 2 */
    add(2027, 1, 1, 9, 25, POMO_DONE, "Work");  add(2027, 1, 1, 10, 50, POMO_DONE, "Code");
    add(2026, 12, 31, 9, 25, POMO_DONE, "Read"); add(2026, 12, 31, 14, 30, POMO_DONE, "Read"); add(2026, 12, 31, 15, 7, POMO_STOPPED, "Read");
    add(2026, 12, 30, 9, 25, POMO_DONE, "Work");    /* only one: the streak ends here */
    add(2026, 12, 26, 9, 10, POMO_DONE, "Gone");    /* 7 days ago: outside the week, inside 30 days */
    add(2026, 12, 3, 9, 100, POMO_DONE, "Work");    /* 30 days ago: outside the 30 */
    add(2027, 1, 5, 9, 60, POMO_DONE, "Work");      /* after today: month only */
    add(0, 0, 0, 0, 25, POMO_DONE, "Work");
    EQ(pomo_store_stats(&st, &today, lab, nl, 2, 2027, 1), 1);
    EQ(st.today_done, 1); EQ(st.today_min, 25); EQ(st.streak_days, 2);
    EQ(st.week_done, 6); EQ(st.week_stopped, 1); EQ(st.week_min, 187);
    EQ(st.label_min[0], 75); EQ(st.label_min[2], 50); EQ(st.label_min[3], 62); EQ(st.label_min[6], 10);
    EQ(st.hour_min[9], 110); EQ(st.hour_min[14], 30);
    EQ(st.month_min[0], 75); EQ(st.month_min[1], 25); EQ(st.month_min[4], 60); EQ(st.month_min[30], 0);
    /* a label with a comma must still find its own minutes */
    pomo_store_append(&(pomo_session_t){ .start_unix = 1, .year = 2027, .month = 1, .day = 2, .hour = 8, .planned_min = 25, .actual_min = 25 }, "Mail, calls");
    kode_file_write("sd/pomodoro/labels.txt", "Work\r\nMail, calls\n"); nl = pomo_store_labels(lab); EQ(nl, 2); pomo_store_stats(&st, &today, lab, nl, 2, 2027, 1); EQ(st.label_min[1], 25);
    /* a session with the clock never set is start_unix -1 */
    pomo_store_append(&(pomo_session_t){ .start_unix = -1, .planned_min = 25, .actual_min = 25 }, "Work");
    pomo_store_stats(&st, &today, lab, nl, 2, 2027, 1); EQ(st.undated, 1); EQ(st.today_done, 2);
    EQ(pomo_days_in_month(2028, 2), 29); EQ(pomo_days_in_month(2027, 2), 28); EQ(pomo_days_in_month(2026, 12), 31);
    EQ(pomo_weekday_monday0(2026, 12, 26), 5); EQ(pomo_weekday_monday0(1970, 1, 1), 3);
    printf("%d checks, %d failed\n", n, bad); return bad != 0; }
