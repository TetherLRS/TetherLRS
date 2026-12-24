#pragma once
#include "Arduino.h"
typedef struct { int n; } esp_partition_t;
typedef int esp_ota_img_states_t;
enum { ESP_OTA_IMG_VALID, ESP_OTA_IMG_PENDING_VERIFY };
static inline const esp_partition_t* esp_ota_get_running_partition(void) { return nullptr; }
static inline esp_err_t esp_ota_get_state_partition(const esp_partition_t*, esp_ota_img_states_t* s) { *s = ESP_OTA_IMG_VALID; return ESP_OK; }
static inline esp_err_t esp_ota_mark_app_valid_cancel_rollback(void) { return ESP_OK; }
