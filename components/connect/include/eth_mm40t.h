// Costean OS: Magic Miner 40T Ethernet (P4 EMAC RMII + RTL8201), pins from the stock firmware.
#pragma once
#include <stdbool.h>
#include <stdint.h>
#include "esp_err.h"
#include "esp_netif.h"

#define MM40T_ETH_MDC_GPIO 50
#define MM40T_ETH_MDIO_GPIO 49
#define MM40T_ETH_REFCLK_GPIO 44      /* 50 MHz RMII reference clock IN (from the PHY / oscillator) */
#define MM40T_ETH_PHY_ADDR 1
#define MM40T_ETH_PHY_RESET_GPIO 43
#define MM40T_ETH_LINK_WAIT_MS 3000
#define MM40T_ETH_DHCP_WAIT_MS 30000

typedef void (*mm40t_eth_ip_cb_t)(void *arg, bool up, const char *ip);
esp_err_t mm40t_eth_start(const char *hostname, mm40t_eth_ip_cb_t cb, void *arg);
bool mm40t_eth_wait(int link_ms, int dhcp_ms);   /* true = link up and DHCP lease */
bool mm40t_eth_has_ip(void);
esp_netif_t *mm40t_eth_netif(void);
esp_err_t mm40t_eth_get_mac(uint8_t mac[6]);
esp_err_t mm40t_eth_apply_hostname(const char *hostname);
