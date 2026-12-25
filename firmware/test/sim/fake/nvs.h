#pragma once
#include "Arduino.h"
typedef int nvs_handle_t;
enum { NVS_READONLY, NVS_READWRITE };
esp_err_t nvs_open(const char* name, int mode, nvs_handle_t* h);
esp_err_t nvs_get_blob(nvs_handle_t h, const char* key, void* data, size_t* len);
esp_err_t nvs_set_blob(nvs_handle_t h, const char* key, const void* data, size_t len);
esp_err_t nvs_get_u64(nvs_handle_t h, const char* key, uint64_t* v);
esp_err_t nvs_set_u64(nvs_handle_t h, const char* key, uint64_t v);
static inline esp_err_t nvs_commit(nvs_handle_t) { return ESP_OK; }
static inline void nvs_close(nvs_handle_t) {}
