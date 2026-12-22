#pragma once
// 문법 확인용 가짜 SNTP
#include <sys/time.h>
typedef void (*sntp_sync_time_cb_t)(struct timeval* tv);
inline void sntp_set_time_sync_notification_cb(sntp_sync_time_cb_t) {}
