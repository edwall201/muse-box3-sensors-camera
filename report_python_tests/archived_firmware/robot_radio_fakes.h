/* SPDX-License-Identifier: Apache-2.0 */
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
typedef int esp_err_t;
typedef int portMUX_TYPE;
typedef int wifi_second_chan_t;
typedef int esp_now_send_status_t;
typedef struct { int unused; } esp_now_send_info_t;
typedef struct { uint8_t *src_addr, *des_addr; void *rx_ctrl; } esp_now_recv_info_t;
typedef struct { uint8_t peer_addr[6], lmk[16], channel; int ifidx; bool encrypt; void *priv; } esp_now_peer_info_t;
typedef void (*esp_now_send_cb_t)(const esp_now_send_info_t *, esp_now_send_status_t);
#ifndef ESP_IDF_VERSION_MAJOR
#define ESP_IDF_VERSION_MAJOR 6
#endif
#if ESP_IDF_VERSION_MAJOR >= 5
typedef void (*esp_now_recv_cb_t)(const esp_now_recv_info_t *, const uint8_t *, int);
#else
typedef void (*esp_now_recv_cb_t)(const uint8_t *, const uint8_t *, int);
#endif
typedef void *QueueHandle_t;
#define ESP_OK 0
#define ESP_FAIL -1
#define ESP_ERR_NO_MEM 0x101
#define ESP_ERR_INVALID_ARG 0x102
#define ESP_ERR_INVALID_STATE 0x103
#define ESP_NOW_SEND_SUCCESS 0
#define WIFI_IF_STA 0
#define MALLOC_CAP_SPIRAM 1
#define MALLOC_CAP_8BIT 2
#define pdPASS 1
#define pdTRUE 1
#define pdFALSE 0
#define pdMS_TO_TICKS(ms) (ms)
#define portMUX_INITIALIZER_UNLOCKED 0
#define taskENTER_CRITICAL(lock) ((void)(lock))
#define taskEXIT_CRITICAL(lock) ((void)(lock))
#define ESP_LOGI(tag, ...) ((void)(tag))
#define ESP_LOGE(tag, ...) ((void)(tag))
void vTaskDelay(unsigned);
int64_t esp_timer_get_time(void);
uint32_t esp_random(void);
const char *esp_err_to_name(esp_err_t);
bool muse_voice_in_call(void);
bool config_get_str(const char *, char *, size_t);
bool config_set_str(const char *, const char *);
bool config_erase_key(const char *);
int xTaskCreateWithCaps(void (*)(void *), const char *, unsigned, void *, int, void *, unsigned);
esp_err_t esp_wifi_get_mac(int, uint8_t *);
esp_err_t esp_wifi_get_channel(uint8_t *, wifi_second_chan_t *);
esp_err_t esp_now_init(void);
esp_err_t esp_now_register_send_cb(esp_now_send_cb_t);
esp_err_t esp_now_register_recv_cb(esp_now_recv_cb_t);
bool esp_now_is_peer_exist(const uint8_t *);
esp_err_t esp_now_add_peer(const esp_now_peer_info_t *);
esp_err_t esp_now_mod_peer(const esp_now_peer_info_t *);
esp_err_t esp_now_del_peer(const uint8_t *);
esp_err_t esp_now_send(const uint8_t *, const uint8_t *, size_t);
QueueHandle_t xQueueCreate(unsigned, unsigned);
int xQueueOverwrite(QueueHandle_t, const void *);
int xQueueReceive(QueueHandle_t, void *, unsigned);
void vQueueDelete(QueueHandle_t);
