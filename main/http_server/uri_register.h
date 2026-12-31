// Costean OS - checked HTTP URI handler registration.
#pragma once

#include "esp_err.h"
#include "esp_http_server.h"
#include "esp_log.h"

static inline esp_err_t costean_register_uri(httpd_handle_t server, const httpd_uri_t *uri, const char *tag)
{
    esp_err_t err = httpd_register_uri_handler(server, uri);
    if (err != ESP_OK) {
        ESP_LOGE(tag, "Failed to register HTTP handler for %s (method %d): %s", uri->uri, (int) uri->method, esp_err_to_name(err));
    }
    return err;
}
