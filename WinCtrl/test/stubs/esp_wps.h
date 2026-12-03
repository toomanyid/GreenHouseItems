#pragma once
#include <esp_wifi.h>
typedef enum { WPS_TYPE_DISABLE = 0, WPS_TYPE_PBC, WPS_TYPE_PIN } wps_type_t;
typedef struct { char manufacturer[65]; char model_number[33]; char model_name[33]; char device_name[33]; } wps_factory_information_t;
typedef struct { wps_type_t wps_type; wps_factory_information_t factory_info; char pin[9]; } esp_wps_config_t;
inline esp_err_t esp_wifi_wps_enable(const esp_wps_config_t*) { return 0; }
inline esp_err_t esp_wifi_wps_disable() { return 0; }
inline esp_err_t esp_wifi_wps_start(int) { return 0; }
