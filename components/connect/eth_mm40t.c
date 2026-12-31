// Costean OS: Magic Miner 40T (HQ01) Ethernet, the miner's primary network.
// P4 internal EMAC in RMII mode + RTL8201 PHY, values from the stock firmware's ethernet_init_all (see docs/mm40t).
#include "sdkconfig.h"
#ifdef CONFIG_COSTEAN_BOARD_MM40T
#include <string.h>
#include "esp_eth.h"
#include "esp_eth_mac_esp.h"
#include "esp_event.h"
#include "esp_log.h"
#include "esp_mac.h"
#include "esp_netif.h"
#include "freertos/FreeRTOS.h"
#include "freertos/event_groups.h"
#include "eth_mm40t.h"

static const char *TAG = "eth40t";
#define BIT_LINK BIT0
#define BIT_IP BIT1

esp_eth_phy_t *mm40t_eth_phy_new_rtl8201(const eth_phy_config_t *config);

static EventGroupHandle_t s_ev;
static esp_netif_t *s_netif;
static esp_eth_handle_t s_eth;
static volatile bool s_has_ip;
static mm40t_eth_ip_cb_t s_ip_cb;
static void *s_ip_arg;

static void on_eth(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    switch (id) {
    case ETHERNET_EVENT_CONNECTED: ESP_LOGI(TAG, "Ethernet link up"); xEventGroupSetBits(s_ev, BIT_LINK); break;
    case ETHERNET_EVENT_DISCONNECTED:
        ESP_LOGW(TAG, "Ethernet link down");
        xEventGroupClearBits(s_ev, BIT_LINK | BIT_IP);
        s_has_ip = false;
        if (s_ip_cb) s_ip_cb(s_ip_arg, false, NULL);
        break;
    case ETHERNET_EVENT_START: ESP_LOGI(TAG, "Ethernet started"); break;
    default: break;
    }
}

static void on_ip(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    ip_event_got_ip_t *e = (ip_event_got_ip_t *) data;
    char ip[16];
    snprintf(ip, sizeof(ip), IPSTR, IP2STR(&e->ip_info.ip));
    ESP_LOGI(TAG, "eth0 got IP %s", ip);
    s_has_ip = true;
    xEventGroupSetBits(s_ev, BIT_IP);
    if (s_ip_cb) s_ip_cb(s_ip_arg, true, ip);
}

esp_err_t mm40t_eth_start(const char *hostname, mm40t_eth_ip_cb_t cb, void *arg)
{
    s_ip_cb = cb; s_ip_arg = arg;
    s_ev = xEventGroupCreate();
    if (!s_ev) return ESP_ERR_NO_MEM;

    eth_mac_config_t mac_cfg = ETH_MAC_DEFAULT_CONFIG();
    mac_cfg.sw_reset_timeout_ms = 100;
    mac_cfg.rx_task_stack_size = 4096;
    mac_cfg.rx_task_prio = 15;
    eth_esp32_emac_config_t emac = ETH_ESP32_EMAC_DEFAULT_CONFIG();
    emac.smi_gpio.mdc_num = MM40T_ETH_MDC_GPIO;
    emac.smi_gpio.mdio_num = MM40T_ETH_MDIO_GPIO;
    emac.interface = EMAC_DATA_INTERFACE_RMII;
    emac.clock_config.rmii.clock_mode = EMAC_CLK_EXT_IN;
    emac.clock_config.rmii.clock_gpio = MM40T_ETH_REFCLK_GPIO;
    emac.emac_dataif_gpio.rmii.tx_en_num = 40;
    emac.emac_dataif_gpio.rmii.txd0_num = 41;
    emac.emac_dataif_gpio.rmii.txd1_num = 42;
    emac.emac_dataif_gpio.rmii.crs_dv_num = 45;
    emac.emac_dataif_gpio.rmii.rxd0_num = 46;
    emac.emac_dataif_gpio.rmii.rxd1_num = 47;
    emac.clock_config_out_in.rmii.clock_mode = EMAC_CLK_EXT_IN;
    emac.clock_config_out_in.rmii.clock_gpio = -1;
    esp_eth_mac_t *mac = esp_eth_mac_new_esp32(&emac, &mac_cfg);

    eth_phy_config_t phy_cfg = ETH_PHY_DEFAULT_CONFIG();
    phy_cfg.phy_addr = MM40T_ETH_PHY_ADDR;
    phy_cfg.reset_gpio_num = MM40T_ETH_PHY_RESET_GPIO;
    phy_cfg.reset_timeout_ms = 100;
    phy_cfg.autonego_timeout_ms = 4000;
    esp_eth_phy_t *phy = mm40t_eth_phy_new_rtl8201(&phy_cfg);
    if (!mac || !phy) {
        ESP_LOGE(TAG, "Ethernet MAC/PHY create failed");
        if (mac) mac->del(mac);
        if (phy) phy->del(phy);
        return ESP_FAIL;
    }
    esp_eth_config_t cfg = ETH_DEFAULT_CONFIG(mac, phy);
    esp_err_t err = esp_eth_driver_install(&cfg, &s_eth);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "Ethernet driver install failed: %s", esp_err_to_name(err));
        mac->del(mac); phy->del(phy);
        return err;
    }
    esp_netif_config_t ncfg = ESP_NETIF_DEFAULT_ETH();
    s_netif = esp_netif_new(&ncfg);
    if (!s_netif) return ESP_ERR_NO_MEM;
    if (hostname && hostname[0]) esp_netif_set_hostname(s_netif, hostname);
    /* 40t.11: Wi-Fi may now run next to Ethernet. lwIP picks the default route by route_prio, and the Wi-Fi station's
     * default (100) beats Ethernet's (50), so pool traffic would have left over Wi-Fi. Ethernet wins while it is up. */
    esp_netif_set_route_prio(s_netif, 200);
    esp_netif_attach(s_netif, esp_eth_new_netif_glue(s_eth));
    esp_event_handler_register(ETH_EVENT, ESP_EVENT_ANY_ID, on_eth, NULL);
    esp_event_handler_register(IP_EVENT, IP_EVENT_ETH_GOT_IP, on_ip, NULL);
    err = esp_eth_start(s_eth);
    if (err != ESP_OK) ESP_LOGE(TAG, "esp_eth_start failed: %s", esp_err_to_name(err));
    return err;
}

bool mm40t_eth_wait(int link_ms, int dhcp_ms)
{
    if (!s_ev) return false;
    ESP_LOGI(TAG, "Checking the Ethernet link (max %d s)...", link_ms / 1000);
    if (!(xEventGroupWaitBits(s_ev, BIT_LINK, pdFALSE, pdTRUE, pdMS_TO_TICKS(link_ms)) & BIT_LINK)) {
        ESP_LOGW(TAG, "No Ethernet link (cable unplugged?)");
        return false;
    }
    ESP_LOGI(TAG, "Ethernet link up, waiting for DHCP (max %d s)...", dhcp_ms / 1000);
    if (!(xEventGroupWaitBits(s_ev, BIT_IP, pdFALSE, pdTRUE, pdMS_TO_TICKS(dhcp_ms)) & BIT_IP)) {
        ESP_LOGW(TAG, "No DHCP lease on Ethernet yet (it keeps trying)");
        return false;
    }
    return true;
}

bool mm40t_eth_has_ip(void) { return s_has_ip; }
esp_netif_t *mm40t_eth_netif(void) { return s_netif; }

esp_err_t mm40t_eth_get_mac(uint8_t mac[6])
{
    if (s_eth && esp_eth_ioctl(s_eth, ETH_CMD_G_MAC_ADDR, mac) == ESP_OK) return ESP_OK;
    return esp_read_mac(mac, ESP_MAC_ETH);
}

esp_err_t mm40t_eth_apply_hostname(const char *hostname)
{
    if (!s_netif || !hostname || !hostname[0]) return ESP_ERR_INVALID_STATE;
    esp_err_t err = esp_netif_set_hostname(s_netif, hostname);
    if (err == ESP_OK && s_has_ip) {      /* bounce DHCP so option 12 carries the new name */
        esp_netif_dhcpc_stop(s_netif);
        esp_netif_dhcpc_start(s_netif);
    }
    return err;
}
#endif
