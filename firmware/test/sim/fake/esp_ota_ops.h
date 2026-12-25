#pragma once
#include "Arduino.h"
typedef struct { uint32_t address, size; } esp_partition_t;
typedef enum { ESP_OTA_IMG_NEW, ESP_OTA_IMG_PENDING_VERIFY, ESP_OTA_IMG_VALID, ESP_OTA_IMG_INVALID, ESP_OTA_IMG_ABORTED } esp_ota_img_states_t;
typedef struct { uint8_t app_elf_sha256[32]; } esp_app_desc_t;
const esp_partition_t* esp_ota_get_running_partition(void);
const esp_partition_t* esp_ota_get_next_update_partition(const esp_partition_t*);
const esp_app_desc_t* esp_ota_get_app_description(void);
esp_err_t esp_ota_get_partition_description(const esp_partition_t* p, esp_app_desc_t* d);
esp_err_t esp_ota_get_state_partition(const esp_partition_t* p, esp_ota_img_states_t* s);
esp_err_t esp_ota_set_boot_partition(const esp_partition_t* p);
esp_err_t esp_ota_mark_app_valid_cancel_rollback(void);
esp_err_t esp_ota_mark_app_invalid_rollback_and_reboot(void);
esp_err_t esp_partition_erase_range(const esp_partition_t* p, size_t at, size_t len);
esp_err_t esp_partition_read(const esp_partition_t* p, size_t at, void* data, size_t len);
typedef enum { ESP_PARTITION_TYPE_APP, ESP_PARTITION_TYPE_DATA } esp_partition_type_t;
typedef enum { ESP_PARTITION_SUBTYPE_DATA_SPIFFS = 0x82 } esp_partition_subtype_t;
const esp_partition_t* esp_partition_find_first(esp_partition_type_t type, esp_partition_subtype_t subtype, const char* label);
esp_err_t esp_partition_write(const esp_partition_t* p, size_t at, const void* data, size_t len);
