// Costean OS - Magic Miner 40T front LCD page text (pure, host-testable). See mm40t_lcd_text.h.
#include "mm40t_lcd_text.h"
#include "mm40t_lcd_fontw.h"
#include "mm40t_core.h"
#include <stdio.h>
#include <string.h>
#include <ctype.h>

#define N MM40T_LCD_LINE_LEN

/* ---------- formatting helpers ---------- */
void mm40t_lcd_hashrate(float ghs, char *num, size_t n, const char **unit)
{
    if (!(ghs > 0.0f)) { snprintf(num, n, "0"); *unit = "TH/s"; }
    else if (ghs >= 1e6f) { snprintf(num, n, "%.2f", (double) (ghs / 1e6f)); *unit = "PH/s"; }
    else if (ghs >= 100000.0f) { snprintf(num, n, "%.0f", (double) (ghs / 1000.0f)); *unit = "TH/s"; }
    else if (ghs >= 1000.0f) { snprintf(num, n, "%.2f", (double) (ghs / 1000.0f)); *unit = "TH/s"; }
    else { snprintf(num, n, "%.0f", (double) ghs); *unit = "GH/s"; }
}

void mm40t_lcd_uptime(uint64_t s, char *out, size_t n)
{
    unsigned long long d = s / 86400, h = (s / 3600) % 24, m = (s / 60) % 60;
    if (d) snprintf(out, n, "%llud %lluh", d, h);
    else if (h) snprintf(out, n, "%lluh %llum", h, m);
    else if (m) snprintf(out, n, "%llum %llus", m, (unsigned long long) (s % 60));
    else snprintf(out, n, "%llus", (unsigned long long) s);
}

void mm40t_lcd_host(const char *url, char *out, size_t n)
{
    out[0] = 0;
    if (!url || !n) return;
    const char *p = strstr(url, "://");
    p = p ? p + 3 : url;
    size_t i = 0;
    while (p[i] && p[i] != ':' && p[i] != '/' && i < n - 1) { out[i] = p[i]; i++; }
    out[i] = 0;
}

void mm40t_lcd_pool_name(const char *url, char *out, size_t n)
{
    char host[64];
    mm40t_lcd_host(url, host, sizeof host);
    bool ip = host[0] != 0;
    for (const char *p = host; *p; p++) if (!isdigit((unsigned char) *p) && *p != '.') { ip = false; break; }
    char *last = strrchr(host, '.');
    if (ip || !last) { snprintf(out, n, "%s", host); return; }
    *last = 0;                                  /* drop the TLD; keep the label before it */
    char *prev = strrchr(host, '.');
    snprintf(out, n, "%s", prev ? prev + 1 : host);
}

const char *mm40t_lcd_trip_short(int trip)
{
    switch (trip) {
    case MM40T_TRIP_ASIC_HOT: return "Chip over 80 \xC2\xB0" "C";
    case MM40T_TRIP_BOARD_HOT: return "Board over 105 \xC2\xB0" "C";
    case MM40T_TRIP_PSU_READ: return "PSU not answering";
    case MM40T_TRIP_VREADBACK: return "PSU voltage off by >3%";
    case MM40T_TRIP_FAN: return "Fan stopped (0 rpm)";
    case MM40T_TRIP_CHIP_COUNT: return "ASIC chips missing";
    case MM40T_TRIP_INIT: return "Hashboard init failed";
    case MM40T_TRIP_SENSOR: return "Temp sensor lost";
    case MM40T_TRIP_OVERCURRENT: return "PSU over 140 A";
    case MM40T_TRIP_PSU_OFF_FAIL: return "PSU did not switch off";
    default: return "Safety trip";
    }
}

void mm40t_lcd_diff(double d, char *out, size_t n)
{
    static const char u[] = "KMGTPE";
    if (!(d >= 1000.0)) { snprintf(out, n, "%.0f", d > 0 ? d : 0.0); return; }
    int i = -1;
    while (d >= 1000.0 && i < 5) { d /= 1000.0; i++; }
    snprintf(out, n, "%.*f%c", d >= 100.0 ? 1 : 2, d, u[i]);
}

/* days since 1970-01-01 -> civil date (Howard Hinnant's algorithm) */
static void civil(int64_t z, int *y, int *m, int *d)
{
    z += 719468;
    int64_t era = (z >= 0 ? z : z - 146096) / 146097;
    int64_t doe = z - era * 146097, yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
    int64_t yy = yoe + era * 400, doy = doe - (365 * yoe + yoe / 4 - yoe / 100), mp = (5 * doy + 2) / 153;
    *d = (int) (doy - (153 * mp + 2) / 5 + 1);
    *m = (int) (mp < 10 ? mp + 3 : mp - 9);
    *y = (int) (yy + (*m <= 2));
}

static int64_t days_from_civil(int y, int m, int d)
{
    y -= m <= 2;
    int64_t era = (y >= 0 ? y : y - 399) / 400;
    int64_t yoe = y - era * 400, doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1, doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    return era * 146097 + doe - 719468;
}

/* n-th Sunday (n = 1..) of month m, as days since the epoch */
static int64_t nth_sunday(int y, int m, int n)
{
    int64_t first = days_from_civil(y, m, 1);
    int wd = (int) ((first + 4) % 7);   /* 1970-01-01 was a Thursday; 0 = Sunday */
    if (wd < 0) wd += 7;
    return first + ((7 - wd) % 7) + 7 * (n - 1);
}

void mm40t_lcd_et_clock(int64_t utc_s, char *out, size_t n)
{
    if (n) out[0] = 0;
    if (utc_s < 1700000000 || !n) return;    /* clock not synced yet */
    int y, m, d;
    civil(utc_s / 86400, &y, &m, &d);
    /* US DST: from 2:00 local on the 2nd Sunday of March (07:00 UTC) to 2:00 local on the 1st Sunday of November (06:00 UTC) */
    int64_t dst_on = nth_sunday(y, 3, 2) * 86400 + 7 * 3600, dst_off = nth_sunday(y, 11, 1) * 86400 + 6 * 3600;
    bool dst = utc_s >= dst_on && utc_s < dst_off;
    int64_t loc = utc_s + (dst ? -4 : -5) * 3600;
    civil(loc / 86400, &y, &m, &d);
    int sod = (int) (loc % 86400), h = sod / 3600, mi = (sod / 60) % 60;
    static const char *mon[] = {"Jan", "Feb", "Mar", "Apr", "May", "Jun", "Jul", "Aug", "Sep", "Oct", "Nov", "Dec"};
    snprintf(out, n, "%s %d, %d:%02d %s %s", mon[(m - 1) % 12], d, h % 12 ? h % 12 : 12, mi, h < 12 ? "AM" : "PM", dst ? "EDT" : "EST");
}

void mm40t_lcd_spark_pos(int dir, int ndir, int age, int speed, int *dx, int *dy)
{
    /* integer sin/cos from a 16-step table of the unit circle (x1000), ndir directions mapped onto it */
    static const short c16[16] = {1000, 924, 707, 383, 0, -383, -707, -924, -1000, -924, -707, -383, 0, 383, 707, 924};
    int k = (dir * 16 / (ndir > 0 ? ndir : 1)) & 15;
    int cs = c16[k], sn = c16[(k + 12) & 15];
    int r = speed * age * (24 - age / 2) / 24;   /* ease out: fast at first, slowing */
    *dx = r * cs / 1000 / 24;
    *dy = r * sn / 1000 / 24 + age * age / 14;    /* gravity pulls sparks down late in the burst */
}

static void count_str(uint64_t c, char *out, size_t n)
{
    if (c < 10000) snprintf(out, n, "%llu", (unsigned long long) c);
    else if (c < 1000000) snprintf(out, n, "%.1fk", (double) c / 1e3);
    else snprintf(out, n, "%.1fM", (double) c / 1e6);
}

/* ---------- width budget (matches the layout in mm40t_lcd.c) ---------- */
static const struct { short budget; mm40t_lcd_font_t font; } k_line[MM40T_LCD_LINES] = {
    [E_M_HASH] = {96, MM40T_F28},  [E_M_UNIT] = {80, MM40T_F12},  [E_M_PCT] = {96, MM40T_F10},
    [E_M_OK] = {68, MM40T_F16},    [E_M_REJ] = {84, MM40T_F16},   [E_M_POOL] = {154, MM40T_F14},
    [E_M_IP] = {90, MM40T_F14},    [E_M_UP] = {62, MM40T_F14},   [E_M_BLOCKS] = {120, MM40T_F10},
    [E_T_CHIP] = {48, MM40T_F20},  [E_T_BOARD] = {48, MM40T_F20}, [E_T_TARGET] = {136, MM40T_F10}, [E_T_DIE] = {192, MM40T_F10},
    [E_T_FAN1_PCT] = {36, MM40T_F12}, [E_T_FAN1_RPM] = {52, MM40T_F10},
    [E_T_FAN2_PCT] = {36, MM40T_F12}, [E_T_FAN2_RPM] = {52, MM40T_F10},
    [E_P_W] = {118, MM40T_F40},    [E_P_UNIT] = {44, MM40T_F16},  [E_P_PROFILE] = {104, MM40T_F10},
    [E_P_EFF] = {50, MM40T_F20},   [E_P_VOUT] = {56, MM40T_F20},  [E_P_IOUT] = {56, MM40T_F20}, [E_P_VIN] = {56, MM40T_F20},
    [E_P_FOOT] = {300, MM40T_F10},
    [E_PL_NAME0] = {112, MM40T_F12}, [E_PL_NAME1] = {112, MM40T_F12}, [E_PL_NAME2] = {112, MM40T_F12}, [E_PL_NAME3] = {112, MM40T_F12},
    [E_PL_PCT0] = {34, MM40T_F12},   [E_PL_PCT1] = {34, MM40T_F12},   [E_PL_PCT2] = {34, MM40T_F12},   [E_PL_PCT3] = {34, MM40T_F12},
    [E_PL_HEALTH0] = {40, MM40T_F10}, [E_PL_HEALTH1] = {40, MM40T_F10}, [E_PL_HEALTH2] = {40, MM40T_F10}, [E_PL_HEALTH3] = {40, MM40T_F10},
    [E_PL_OK0] = {50, MM40T_F10},    [E_PL_OK1] = {50, MM40T_F10},    [E_PL_OK2] = {50, MM40T_F10},    [E_PL_OK3] = {50, MM40T_F10},
    [E_PL_REJ0] = {30, MM40T_F10},   [E_PL_REJ1] = {30, MM40T_F10},   [E_PL_REJ2] = {30, MM40T_F10},   [E_PL_REJ3] = {30, MM40T_F10},
    [E_PL_SPLIT] = {190, MM40T_F10}, [E_PL_FAILOVER] = {110, MM40T_F10}, [E_PL_TOTAL] = {304, MM40T_F12},
    [E_N_IF] = {146, MM40T_F20},   [E_N_STATE] = {170, MM40T_F10}, [E_N_IP] = {172, MM40T_F20},
    [E_N_HOST] = {172, MM40T_F12}, [E_N_WIFI] = {172, MM40T_F10},  [E_N_URL] = {N, MM40T_F10},  /* QR payload, not drawn */
    [E_F_TITLE] = {300, MM40T_F40}, [E_F_REASON] = {296, MM40T_F16}, [E_F_SUB] = {296, MM40T_F12}, [E_F_FOOT] = {296, MM40T_F10},
    [E_B_TITLE] = {296, MM40T_F28}, [E_B_HEIGHT] = {296, MM40T_F20}, [E_B_POOL] = {296, MM40T_F14}, [E_B_DIFF] = {296, MM40T_F12}, [E_B_FOOT] = {296, MM40T_F10},
    [E_S_TITLE] = {296, MM40T_F28}, [E_S_SUB] = {296, MM40T_F16}, [E_S_DETAIL] = {296, MM40T_F12}, [E_S_FOOT] = {296, MM40T_F10},
};

int mm40t_lcd_line_budget(mm40t_lcd_line_t id) { return k_line[id].budget; }
mm40t_lcd_font_t mm40t_lcd_line_font(mm40t_lcd_line_t id) { return k_line[id].font; }
int mm40t_lcd_font_px(mm40t_lcd_font_t f) { return mm40t_fontw_size[f]; }

static int glyph_w(const unsigned char **pp, mm40t_lcd_font_t f)
{
    const unsigned char *p = *pp;
    if (*p < 0x80) { *pp = p + 1; return (*p >= 0x20 && *p < 0x7F) ? mm40t_fontw[f][*p - 0x20] : 0; }
    if (p[0] == 0xC2 && p[1] == 0xB0) { *pp = p + 2; return mm40t_fontw[f][95]; }                   /* degree */
    if (p[0] == 0xE2 && p[1] == 0x80 && p[2] == 0xA2) { *pp = p + 3; return mm40t_fontw[f][96]; }   /* bullet */
    /* anything else: skip the sequence, count as a wide glyph */
    int len = (*p >= 0xF0) ? 4 : (*p >= 0xE0) ? 3 : 2;
    int i = 1;
    while (i < len && p[i]) i++;
    *pp = p + i;
    return mm40t_fontw_size[f];
}

int mm40t_lcd_text_px(const char *text, mm40t_lcd_font_t f)
{
    int best = 0, cur = 0;
    const unsigned char *p = (const unsigned char *) text;
    while (1) {
        if (*p == '\n' || *p == 0) { if (cur > best) best = cur; cur = 0; if (*p == 0) break; p++; continue; }
        cur += glyph_w(&p, f);
    }
    return best;
}

bool mm40t_lcd_lines_fit(char lines[MM40T_LCD_LINES][MM40T_LCD_LINE_LEN])
{
    for (int i = 0; i < MM40T_LCD_LINES; i++) {
        if (i == E_N_URL) continue;
        if (mm40t_lcd_text_px(lines[i], k_line[i].font) > k_line[i].budget) return false;
    }
    return true;
}

/* Cut text (whole UTF-8 glyphs) so it fits the element's budget, with "..." when cut. */
static void fit_line(char *dst, mm40t_lcd_line_t id, const char *text)
{
    mm40t_lcd_font_t f = k_line[id].font;
    int max = k_line[id].budget;
    if (mm40t_lcd_text_px(text, f) <= max) { snprintf(dst, N, "%s", text); return; }
    int dots = 3 * mm40t_fontw[f]['.' - 0x20], w = 0;
    const unsigned char *p = (const unsigned char *) text, *keep = p;
    while (*p) {
        const unsigned char *q = p;
        int gw = glyph_w(&q, f);
        if (w + gw + dots > max) break;
        w += gw; p = q; keep = p;
    }
    size_t len = (size_t) (keep - (const unsigned char *) text);
    if (len > N - 4) len = N - 4;
    memcpy(dst, text, len);
    memcpy(dst + len, "...", 4);
}

static int permille(float v, float lo, float hi)
{
    if (!(hi > lo)) return 0;
    float t = (v - lo) / (hi - lo);
    if (!(t > 0.0f)) return 0;
    if (t > 1.0f) return 1000;
    return (int) (t * 1000.0f + 0.5f);
}

/* "WIFI:" join payload for an open network; \ ; , : and " in the name are escaped (ZXing Wi-Fi QR format). */
void mm40t_lcd_wifi_qr(const char *ssid, char *out, size_t n)
{
    if (n == 0) return;
    size_t o = (size_t) snprintf(out, n, "WIFI:T:nopass;S:");
    for (const char *p = ssid; p && *p && o + 4 < n; p++) {
        if (*p == '\\' || *p == ';' || *p == ',' || *p == ':' || *p == '"') out[o++] = '\\';
        out[o++] = *p;
    }
    if (o + 3 <= n) { out[o++] = ';'; out[o++] = ';'; }
    out[o < n ? o : n - 1] = 0;
}

#define DEG "\xC2\xB0"
#define BUL "\xE2\x80\xA2"

void mm40t_lcd_format(const mm40t_lcd_view_t *v, char L[MM40T_LCD_LINES][MM40T_LCD_LINE_LEN], mm40t_lcd_gauges_t *g)
{
    char t[N], a[24], b[24];
    for (int i = 0; i < MM40T_LCD_LINES; i++) L[i][0] = 0;
    memset(g, 0, sizeof *g);
    const bool have_ip = v->ip && v->ip[0];
    const char *ip = have_ip ? v->ip : "no IP yet";
    /* 40t.11: setup hotspot up and no Ethernet / Wi-Fi address yet: the hotspot's own address is the way in. */
    const char *ifc = v->iface ? v->iface : "none";
    const bool eth = strcmp(ifc, "ethernet") == 0, wifi = strcmp(ifc, "wifi") == 0, hot = strcmp(ifc, "hotspot") == 0;
    const bool setup_ap = hot && !have_ip;

    /* ---- main ---- */
    const char *unit;
    mm40t_lcd_hashrate(v->hashrate_ghs, t, sizeof t, &unit);
    fit_line(L[E_M_HASH], E_M_HASH, t);
    snprintf(L[E_M_UNIT], N, "%s", unit);
    if (v->expected_ghs > 1.0f) {
        char e[16]; const char *eu;
        mm40t_lcd_hashrate(v->expected_ghs, e, sizeof e, &eu);
        float pct = v->hashrate_ghs / v->expected_ghs * 100.0f;
        if (pct < 0) pct = 0;
        snprintf(t, sizeof t, "%.1f%% of %s", (double) (pct > 999.9f ? 999.9f : pct), e);
        fit_line(L[E_M_PCT], E_M_PCT, t);
        g->gauge = permille(v->hashrate_ghs, 0, v->expected_ghs);
    }
    count_str(v->shares_ok, a, sizeof a); snprintf(t, sizeof t, "%s ok", a); fit_line(L[E_M_OK], E_M_OK, t);
    count_str(v->shares_rej, a, sizeof a); snprintf(t, sizeof t, "%s rej", a); fit_line(L[E_M_REJ], E_M_REJ, t);
    if (!v->pool_configured) snprintf(t, sizeof t, "no pool set");
    else if (!v->net_up) snprintf(t, sizeof t, "no network");
    else if (v->npools > 0) {
        mm40t_lcd_pool_name(v->pools[0].host, a, sizeof a);
        if (v->npools > 1) snprintf(t, sizeof t, "%s +%d", a, v->npools - 1); else snprintf(t, sizeof t, "%s", a);
    } else snprintf(t, sizeof t, "connecting...");
    if (v->pool_configured && v->net_up && !v->pool_ready) snprintf(t, sizeof t, "connecting...");
    fit_line(L[E_M_POOL], E_M_POOL, t);
    if (v->block_count) { snprintf(t, sizeof t, "BLOCKS FOUND  %u", (unsigned) v->block_count); fit_line(L[E_M_BLOCKS], E_M_BLOCKS, t); }
    fit_line(L[E_M_IP], E_M_IP, have_ip ? v->ip : setup_ap ? MM40T_HOTSPOT_IP : "--");
    mm40t_lcd_uptime(v->uptime_s, t, sizeof t); fit_line(L[E_M_UP], E_M_UP, t);

    /* ---- thermals ---- */
    float target = v->target_c > 0 ? v->target_c : 65.0f;
    if (v->chip_c > 0) snprintf(t, sizeof t, "%.0f", (double) v->chip_c); else snprintf(t, sizeof t, "--");
    fit_line(L[E_T_CHIP], E_T_CHIP, t);
    if (v->board_c > 0) snprintf(t, sizeof t, "%.0f", (double) v->board_c); else snprintf(t, sizeof t, "--");
    fit_line(L[E_T_BOARD], E_T_BOARD, t);
    snprintf(t, sizeof t, "target %.0f " DEG "C", (double) target);
    fit_line(L[E_T_TARGET], E_T_TARGET, t);
    if (v->die_max_c > 0.0f && v->die_max_chip > 0) {
        snprintf(t, sizeof t, "DIE MAX #%u %.1f" DEG "C (EXP)", (unsigned) v->die_max_chip, (double) v->die_max_c);
        fit_line(L[E_T_DIE], E_T_DIE, t);
    }
    g->chip_bar = permille(v->chip_c, 0, 100.0f);
    g->target_mark = permille(target, 0, 100.0f);
    g->board_bar = permille(v->board_c, 0, 120.0f);
    g->fan_bar = permille(v->fan_pct, 0, 100.0f);
    snprintf(t, sizeof t, "%.0f%%", (double) (v->fan_pct < 0 ? 0 : v->fan_pct));
    fit_line(L[E_T_FAN1_PCT], E_T_FAN1_PCT, t);
    fit_line(L[E_T_FAN2_PCT], E_T_FAN2_PCT, t);
    snprintf(t, sizeof t, "%u rpm", (unsigned) v->fan_rpm); fit_line(L[E_T_FAN1_RPM], E_T_FAN1_RPM, t);
    snprintf(t, sizeof t, "%u rpm", (unsigned) v->fan2_rpm); fit_line(L[E_T_FAN2_RPM], E_T_FAN2_RPM, t);

    /* ---- power ---- */
    const bool pw = v->power_w > 0.5f;
    if (pw) snprintf(t, sizeof t, "%.0f", (double) v->power_w); else snprintf(t, sizeof t, "--"); fit_line(L[E_P_W], E_P_W, t);
    snprintf(L[E_P_UNIT], N, "%s", (pw && v->power_estimated) ? "W est" : "W");
    snprintf(t, sizeof t, "%s", v->profile ? v->profile : "Custom");
    for (char *p = t; *p; p++) *p = (char) toupper((unsigned char) *p);
    fit_line(L[E_P_PROFILE], E_P_PROFILE, t);
    if (pw && v->hashrate_ghs > 1.0f) snprintf(t, sizeof t, "%.1f", (double) (v->power_w / (v->hashrate_ghs / 1000.0f)));
    else snprintf(t, sizeof t, "--");
    fit_line(L[E_P_EFF], E_P_EFF, t);
    if (v->psu_v > 0.1f) snprintf(t, sizeof t, "%.2f", (double) v->psu_v); else snprintf(t, sizeof t, "--"); fit_line(L[E_P_VOUT], E_P_VOUT, t);
    if (v->psu_a > 0.05f) snprintf(t, sizeof t, "%.1f", (double) v->psu_a); else snprintf(t, sizeof t, "--"); fit_line(L[E_P_IOUT], E_P_IOUT, t);
    if (v->ac_v > 1.0f) snprintf(t, sizeof t, "%.0f", (double) v->ac_v); else snprintf(t, sizeof t, "--"); fit_line(L[E_P_VIN], E_P_VIN, t);
    snprintf(t, sizeof t, "%.0f MHz  " BUL "  %u mV  " BUL "  %s", (double) v->freq_mhz, (unsigned) v->volt_mv,
             !pw ? "no power reading" : v->power_estimated ? "estimated power" : "real PSU reading");
    fit_line(L[E_P_FOOT], E_P_FOOT, t);

    /* ---- pools ---- */
    int np = v->npools < 0 ? 0 : v->npools > MM40T_LCD_POOLS ? MM40T_LCD_POOLS : v->npools;
    g->npools = np;
    int sum = 0;
    for (int i = 0; i < np; i++) sum += v->pools[i].effective_pct;
    int acc = 0;
    char split[64] = "SPLIT";
    size_t sl = strlen(split);
    for (int i = 0; i < np; i++) {
        const mm40t_lcd_pool_t *p = &v->pools[i];
        if (sum > 0) { g->pool_w[i] = (i == np - 1) ? 1000 - acc : (int) (p->effective_pct * 1000 / sum); acc += g->pool_w[i]; }
        mm40t_lcd_pool_name(p->host, a, sizeof a); fit_line(L[E_PL_NAME0 + i], E_PL_NAME0 + i, a[0] ? a : "--");
        snprintf(t, sizeof t, "%u%%", (unsigned) p->effective_pct); fit_line(L[E_PL_PCT0 + i], E_PL_PCT0 + i, t);
        fit_line(L[E_PL_HEALTH0 + i], E_PL_HEALTH0 + i, p->backup ? "backup" : p->healthy ? "healthy" : "down");
        count_str(p->ok, a, sizeof a); snprintf(t, sizeof t, "%s ok", a); fit_line(L[E_PL_OK0 + i], E_PL_OK0 + i, t);
        count_str(p->rej, a, sizeof a); snprintf(t, sizeof t, "%s rej", a); fit_line(L[E_PL_REJ0 + i], E_PL_REJ0 + i, t);
        sl += snprintf(split + sl, sizeof split - sl, "%s%u", i ? " / " : " ", (unsigned) p->effective_pct);
        if (sl >= sizeof split) sl = sizeof split - 1;
    }
    if (np == 0) snprintf(split, sizeof split, "%s", v->pool_configured ? "POOL CONNECTING" : "NO POOL SET");
    else if (!v->split_on || np == 1) snprintf(split, sizeof split, "SINGLE POOL");
    fit_line(L[E_PL_SPLIT], E_PL_SPLIT, split);
    fit_line(L[E_PL_FAILOVER], E_PL_FAILOVER, v->failover ? "failover: ACTIVE" : "failover: none");
    count_str(v->shares_ok, a, sizeof a); count_str(v->shares_rej, b, sizeof b);
    snprintf(t, sizeof t, "Shares total  %s ok  " BUL "  %s rej", a, b);
    fit_line(L[E_PL_TOTAL], E_PL_TOTAL, t);

    /* ---- network ---- */
    fit_line(L[E_N_IF], E_N_IF, eth ? "Ethernet" : wifi ? "Wi-Fi" : hot ? "Hotspot" : "No network");
    fit_line(L[E_N_STATE], E_N_STATE, v->net_up ? "CONNECTED" : setup_ap ? "SETUP HOTSPOT" : have_ip ? "LINK DOWN" : "WAITING FOR LINK");
    fit_line(L[E_N_IP], E_N_IP, setup_ap ? MM40T_HOTSPOT_IP : ip);
    const bool ap_named = v->ap_ssid && v->ap_ssid[0];
    if (setup_ap && ap_named) fit_line(L[E_N_HOST], E_N_HOST, v->ap_ssid);
    else if (v->hostname && v->hostname[0]) { snprintf(t, sizeof t, "%.60s.local", v->hostname); fit_line(L[E_N_HOST], E_N_HOST, t); }
    else fit_line(L[E_N_HOST], E_N_HOST, "--");
    fit_line(L[E_N_WIFI], E_N_WIFI, eth ? "Wi-Fi: not used" : wifi ? "Ethernet: not used" : setup_ap && ap_named ? "Scan QR to join the hotspot" : hot ? "Setup hotspot on" : "Plug in Ethernet");
    /* QR: the miner's page once it has an address; during setup, a Wi-Fi join code for the open hotspot (phones
     * offer to join it, then the setup page opens at 192.168.4.1). */
    if (have_ip) snprintf(L[E_N_URL], N, "http://%.64s/", v->ip);
    else if (setup_ap && ap_named) mm40t_lcd_wifi_qr(v->ap_ssid, L[E_N_URL], N);

    /* ---- fault override ---- */
    g->fault = v->safety_state == MM40T_STATE_FAULT || v->safety_state == MM40T_STATE_COOLING;
    if (g->fault) {
        const bool cool = v->safety_state == MM40T_STATE_COOLING;
        fit_line(L[E_F_TITLE], E_F_TITLE, cool ? "COOLING" : "FAULT");
        fit_line(L[E_F_REASON], E_F_REASON, mm40t_lcd_trip_short(v->last_trip));
        fit_line(L[E_F_SUB], E_F_SUB, cool ? "PSU off  " BUL "  fans 100%  " BUL "  waiting" : "Hashboard stopped  " BUL "  PSU off");
        snprintf(t, sizeof t, "See web UI  " BUL "  %s", ip);
        fit_line(L[E_F_FOOT], E_F_FOOT, t);
    }

    /* ---- 40t.17 shutdown screen: below FAULT (a failed shutdown is a FAULT), above BLOCK FOUND ---- */
    /* 40t.3: scheduled standby uses the same frame once the board is safely off (or was never powered at boot) */
    const bool stby = v->standby && (v->sd_phase == MM40T_SD_SAFE || v->sd_phase == MM40T_SD_NONE);
    g->shutdown = ((v->sd_phase != MM40T_SD_NONE && v->sd_phase != MM40T_SD_FAILED) || stby) && !g->fault;
    g->sd_standby = g->shutdown && stby;
    g->sd_safe = g->shutdown && v->sd_phase == MM40T_SD_SAFE && !stby;
    if (g->sd_standby) {
        fit_line(L[E_S_TITLE], E_S_TITLE, "STANDBY");
        fit_line(L[E_S_SUB], E_S_SUB, "Scheduled  " BUL "  hashboard off");
        if (v->resume_min >= 0 && v->resume_min < 1440)
            snprintf(t, sizeof t, "Resumes at %02d:%02d  " BUL "  fans %d%%", v->resume_min / 60, v->resume_min % 60, MM40T_FAN_MANUAL_MIN);
        else if (v->standby == 2) snprintf(t, sizeof t, "Waiting for network time  " BUL "  fans %d%%", MM40T_FAN_MANUAL_MIN);
        else snprintf(t, sizeof t, "Resumes when the window ends  " BUL "  fans %d%%", MM40T_FAN_MANUAL_MIN);
        fit_line(L[E_S_DETAIL], E_S_DETAIL, t);
        snprintf(t, sizeof t, "Mining starts by itself  " BUL "  %s", ip);
        fit_line(L[E_S_FOOT], E_S_FOOT, t);
    } else if (g->shutdown) {
        const bool safe = v->sd_phase == MM40T_SD_SAFE, cooling = v->sd_phase == MM40T_SD_COOLING;
        const bool board = v->board_c > 0;
        fit_line(L[E_S_TITLE], E_S_TITLE, safe ? "SAFE TO UNPLUG" : "SHUTTING DOWN");
        if (safe) snprintf(t, sizeof t, "Hashboard off  " BUL "  rail %.1f V", v->sd_rail_mv / 1000.0);
        else if (cooling) snprintf(t, sizeof t, "Hashboard off  " BUL "  fans cooling");
        else if (v->sd_phase == MM40T_SD_RAIL_OFF) snprintf(t, sizeof t, "Switching the hashboard off");
        else snprintf(t, sizeof t, "Stopping  " BUL "  ramping down");
        fit_line(L[E_S_SUB], E_S_SUB, t);
        if (safe && board) snprintf(t, sizeof t, "Fans at minimum  " BUL "  board %.0f " DEG "C", (double) v->board_c);
        else if (safe) snprintf(t, sizeof t, "Fans at minimum");
        else if (cooling && board) snprintf(t, sizeof t, "Board %.0f " DEG "C, cooling to %.0f " DEG "C  " BUL "  %us", (double) v->board_c, (double) MM40T_SD_COOL_C, (unsigned) v->sd_cool_s);
        else snprintf(t, sizeof t, "Do not unplug yet");
        fit_line(L[E_S_DETAIL], E_S_DETAIL, t);
        snprintf(t, sizeof t, "%s  " BUL "  %s", safe ? "Restart in the web UI to mine" : "Wait for SAFE TO UNPLUG", ip);
        fit_line(L[E_S_FOOT], E_S_FOOT, t);
    }

    /* ---- BLOCK FOUND takeover (the driver only sets block_show; FAULT outranks it in mm40t_lcd_pages_update) ---- */
    g->block = v->block_show && !g->fault && !g->shutdown;
    if (v->block_show) {
        fit_line(L[E_B_TITLE], E_B_TITLE, "BLOCK FOUND!");
        if (v->block_height) snprintf(t, sizeof t, "Block %u", (unsigned) v->block_height); else snprintf(t, sizeof t, "A block is solved");
        fit_line(L[E_B_HEIGHT], E_B_HEIGHT, t);
        char when[40];
        mm40t_lcd_et_clock(v->block_epoch_s, when, sizeof when);
        if (v->block_pool[0] && when[0]) snprintf(t, sizeof t, "%s  " BUL "  %s", v->block_pool, when);
        else snprintf(t, sizeof t, "%s", v->block_pool[0] ? v->block_pool : when[0] ? when : "pool unknown");
        fit_line(L[E_B_POOL], E_B_POOL, t);
        mm40t_lcd_diff(v->block_diff, a, sizeof a); mm40t_lcd_diff(v->block_net_diff, b, sizeof b);
        snprintf(t, sizeof t, "Share diff %s  " BUL "  network %s", a, b);
        fit_line(L[E_B_DIFF], E_B_DIFF, t);
        if (v->block_test) { fit_line(L[E_B_FOOT], E_B_FOOT, "TEST SCREEN  " BUL "  no block was really found"); }
        else {
            mm40t_lcd_hashrate(v->hashrate_ghs, a, sizeof a, &unit);
            snprintf(t, sizeof t, "%s %s  " BUL "  blocks found %u", a, unit, (unsigned) v->block_count);
            fit_line(L[E_B_FOOT], E_B_FOOT, t);
        }
    }
}

/* ---------- sparkline ---------- */
void mm40t_spark_push(mm40t_spark_t *s, float v)
{
    s->v[s->head] = v;
    s->head = (s->head + 1) % MM40T_LCD_SPARK;
    if (s->count < MM40T_LCD_SPARK) s->count++;
}

int mm40t_spark_scaled(const mm40t_spark_t *s, int out[MM40T_LCD_SPARK])
{
    int start = (s->head - s->count + MM40T_LCD_SPARK) % MM40T_LCD_SPARK;
    float lo = 0, hi = 0;
    for (int i = 0; i < s->count; i++) {
        float x = s->v[(start + i) % MM40T_LCD_SPARK];
        if (i == 0 || x < lo) lo = x;
        if (i == 0 || x > hi) hi = x;
    }
    float span = hi - lo, pad = span * 0.1f;
    if (span < hi * 0.02f) pad = hi * 0.02f + 1.0f;   /* flat line: keep it mid-height, not jittering */
    lo -= pad; hi += pad;
    for (int i = 0; i < s->count; i++) out[i] = permille(s->v[(start + i) % MM40T_LCD_SPARK], lo, hi);
    return s->count;
}
