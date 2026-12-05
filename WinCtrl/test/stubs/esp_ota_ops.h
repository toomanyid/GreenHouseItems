#pragma once
#include <stdint.h>
typedef struct { uint32_t address; uint32_t size; } esp_partition_t;
inline const esp_partition_t* esp_ota_get_next_update_partition(const esp_partition_t*) { return nullptr; }
typedef int esp_err_t;
#ifndef ESP_OK
#define ESP_OK 0
#endif
typedef enum { ESP_OTA_IMG_NEW, ESP_OTA_IMG_PENDING_VERIFY, ESP_OTA_IMG_VALID, ESP_OTA_IMG_INVALID, ESP_OTA_IMG_ABORTED, ESP_OTA_IMG_UNDEFINED } esp_ota_img_states_t;
inline const esp_partition_t* esp_ota_get_running_partition() { return nullptr; }
inline const esp_partition_t* esp_ota_get_last_invalid_partition() { return nullptr; }
inline esp_err_t esp_ota_get_state_partition(const esp_partition_t*, esp_ota_img_states_t*) { return -1; }
inline esp_err_t esp_ota_mark_app_valid_cancel_rollback() { return ESP_OK; }
#define ESP_FAIL -1
inline esp_err_t esp_ota_set_boot_partition(const esp_partition_t*) { return ESP_OK; }
typedef void* esp_partition_iterator_t;
enum { ESP_PARTITION_TYPE_APP = 0, ESP_PARTITION_SUBTYPE_ANY = 0xff };
inline esp_partition_iterator_t esp_partition_find(int, int, const char*) { return nullptr; }
inline esp_partition_iterator_t esp_partition_next(esp_partition_iterator_t) { return nullptr; }
inline const esp_partition_t* esp_partition_get(esp_partition_iterator_t) { return nullptr; }
inline void esp_partition_iterator_release(esp_partition_iterator_t) {}
