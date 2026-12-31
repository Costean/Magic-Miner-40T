set(connect_extra_requires "")
if(IDF_TARGET STREQUAL "esp32p4")
    list(APPEND connect_extra_requires "espressif__esp_hosted")   # 40t.11: co-processor version for the API
endif()

idf_component_register(
SRCS
    "connect.c"
    "eth_mm40t.c"
    "eth_rtl8201.c"

INCLUDE_DIRS 
    "include"

REQUIRES
    "asic"
    "nvs_flash"
    "esp_wifi"
    "esp_eth"
    "esp_netif"
    "esp_event"
    "stratum"
    "stratum_v2"
    "espressif__mdns"
    ${connect_extra_requires}
)

target_include_directories(${COMPONENT_LIB} PRIVATE
    "${CMAKE_CURRENT_LIST_DIR}/../../main"
    "${CMAKE_CURRENT_LIST_DIR}/../../main/tasks"
)
