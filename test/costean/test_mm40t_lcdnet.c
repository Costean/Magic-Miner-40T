// Host test (plain C, gcc only): 40T LCD network page, incl. the 40t.11 setup-hotspot Wi-Fi join QR.
#include <stdio.h>
#include <string.h>
#include "mm40t_lcd_text.h"
#include "mm40t_core.h"

static int checks, fails;
#define CHECK(c) do { checks++; if (!(c)) { fails++; printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); } } while (0)
#define STREQ(a, b) do { checks++; if (strcmp((a), (b)) != 0) { fails++; printf("FAIL %s:%d: \"%s\" != \"%s\"\n", __FILE__, __LINE__, (a), (b)); } } while (0)

static mm40t_lcd_view_t view(void)
{
    mm40t_lcd_view_t v;
    memset(&v, 0, sizeof v);
    v.hashrate_ghs = 30560; v.expected_ghs = 30600; v.ip = "192.0.2.40"; v.iface = "ethernet"; v.hostname = "MagicMiner40T";
    v.profile = "Power Saving"; v.freq_mhz = 500; v.volt_mv = 11000; v.chip_c = 65; v.board_c = 51; v.target_c = 65;
    v.pool_configured = v.net_up = v.pool_ready = true; v.safety_state = MM40T_STATE_RUNNING;
    return v;
}

int main(void)
{
    static char L[MM40T_LCD_LINES][MM40T_LCD_LINE_LEN];
    mm40t_lcd_gauges_t g;
    mm40t_lcd_view_t v = view();

    /* Ethernet: unchanged from 40t.10 */
    mm40t_lcd_format(&v, L, &g);
    STREQ(L[E_N_IF], "Ethernet"); STREQ(L[E_N_STATE], "CONNECTED"); STREQ(L[E_N_HOST], "MagicMiner40T.local");
    STREQ(L[E_N_WIFI], "Wi-Fi: not used"); STREQ(L[E_N_URL], "http://192.0.2.40/"); STREQ(L[E_M_IP], "192.0.2.40");
    CHECK(mm40t_lcd_lines_fit(L));

    /* setup hotspot, no address yet: hotspot IP, hotspot name and a WIFI: join QR */
    v.ip = ""; v.iface = "hotspot"; v.ap_ssid = "Costean_A1B2"; v.net_up = false;
    mm40t_lcd_format(&v, L, &g);
    STREQ(L[E_N_IF], "Hotspot"); STREQ(L[E_N_STATE], "SETUP HOTSPOT"); STREQ(L[E_N_IP], "192.168.4.1");
    STREQ(L[E_N_HOST], "Costean_A1B2"); STREQ(L[E_N_WIFI], "Scan QR to join the hotspot");
    STREQ(L[E_N_URL], "WIFI:T:nopass;S:Costean_A1B2;;"); STREQ(L[E_M_IP], "192.168.4.1");
    CHECK(mm40t_lcd_lines_fit(L));

    /* hotspot name not known yet: no QR, old hint */
    v.ap_ssid = ""; mm40t_lcd_format(&v, L, &g);
    CHECK(L[E_N_URL][0] == 0); STREQ(L[E_N_WIFI], "Setup hotspot on"); STREQ(L[E_N_HOST], "MagicMiner40T.local");
    v.ap_ssid = NULL; mm40t_lcd_format(&v, L, &g); CHECK(L[E_N_URL][0] == 0);

    /* no network at all: no QR */
    v.iface = "none"; v.ap_ssid = "Costean_A1B2"; mm40t_lcd_format(&v, L, &g);
    CHECK(L[E_N_URL][0] == 0); STREQ(L[E_N_STATE], "WAITING FOR LINK"); STREQ(L[E_M_IP], "--"); STREQ(L[E_N_IP], "no IP yet");

    /* Wi-Fi with an address: the QR is the miner's page again, even if the hotspot is still on for a moment */
    v.iface = "wifi"; v.ip = "10.0.0.66"; v.net_up = true; mm40t_lcd_format(&v, L, &g);
    STREQ(L[E_N_URL], "http://10.0.0.66/"); STREQ(L[E_N_IF], "Wi-Fi"); STREQ(L[E_N_HOST], "MagicMiner40T.local");
    v.iface = "hotspot"; mm40t_lcd_format(&v, L, &g); STREQ(L[E_N_URL], "http://10.0.0.66/"); STREQ(L[E_N_IP], "10.0.0.66");

    /* escaping and buffer bounds */
    char q[64];
    mm40t_lcd_wifi_qr("a;b,c:d\\e\"f", q, sizeof q); STREQ(q, "WIFI:T:nopass;S:a\\;b\\,c\\:d\\\\e\\\"f;;");
    mm40t_lcd_wifi_qr("hansenhouse 2.4", q, sizeof q); STREQ(q, "WIFI:T:nopass;S:hansenhouse 2.4;;");
    char tiny[20]; mm40t_lcd_wifi_qr("Costean_A1B2_long_name", tiny, sizeof tiny); CHECK(strlen(tiny) < sizeof tiny);
    char small[10]; mm40t_lcd_wifi_qr("x", small, sizeof small); CHECK(strlen(small) < sizeof small);
    char one[1]; mm40t_lcd_wifi_qr("x", one, sizeof one); CHECK(one[0] == 0);
    char big[MM40T_LCD_LINE_LEN]; mm40t_lcd_wifi_qr("\"\"\"\"\"\"\"\"\"\"\"\"\"\"\"\"\"\"\"\"\"\"\"\"\"\"\"\"\"\"\"\"", big, sizeof big);
    CHECK(strlen(big) < sizeof big); CHECK(strncmp(big, "WIFI:T:nopass;S:", 16) == 0);

    printf("mm40t LCD network: %d checks, %d failed\n", checks, fails);
    return fails ? 1 : 0;
}
