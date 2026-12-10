/* SPDX-License-Identifier: Apache-2.0 */
#include <assert.h>
#include <stdlib.h>
#include <stdio.h>
#include "stackforce_receiver.c"

static int64_t clock_ms;
static esp_now_recv_cb_t callback;
static bool queued;
static size_t item_size;
static uint8_t own[6] = {2, 2, 2, 2, 2, 2};

int64_t esp_timer_get_time(void) { return clock_ms * 1000; }
esp_err_t esp_wifi_get_mac(int interface, uint8_t *mac)
{ (void)interface; memcpy(mac, own, 6); return ESP_OK; }
esp_err_t esp_now_init(void) { return ESP_OK; }
esp_err_t esp_now_register_recv_cb(esp_now_recv_cb_t fn) { callback = fn; return ESP_OK; }
bool esp_now_is_peer_exist(const uint8_t *mac) { (void)mac; return false; }
esp_err_t esp_now_add_peer(const esp_now_peer_info_t *peer)
{ assert(peer->encrypt && peer->channel == 0 && peer->ifidx == WIFI_IF_STA); return ESP_OK; }
esp_err_t esp_now_mod_peer(const esp_now_peer_info_t *peer) { return esp_now_add_peer(peer); }
QueueHandle_t xQueueCreate(unsigned count, unsigned size)
{ assert(count == 1); item_size = size; return malloc(size); }
int xQueueOverwrite(QueueHandle_t queue, const void *item)
{ memcpy(queue, item, item_size); queued = true; return pdTRUE; }
int xQueueReceive(QueueHandle_t queue, void *item, unsigned ticks)
{ assert(!ticks); if (!queued) return pdFALSE; memcpy(item, queue, item_size); queued = false; return pdTRUE; }
void vQueueDelete(QueueHandle_t queue) { free(queue); }

static void deliver(robot_packet_t *p, bool correct_sender, bool unicast)
{
    uint8_t bytes[ROBOT_PACKET_SIZE], stranger[6] = {4}, broadcast[6];
    memset(broadcast, 0xFF, 6);
    robot_packet_encode(p, bytes);
    esp_now_recv_info_t info = {.src_addr = correct_sender ? s_config.sender_mac : stranger,
                                .des_addr = unicast ? own : broadcast};
#if ESP_IDF_VERSION_MAJOR >= 5
    callback(&info, bytes, sizeof(bytes));
#else
    callback(info.src_addr, bytes, sizeof(bytes));
#endif
}
int main(void)
{
    assert(!stackforce_receiver_poll(true).forward_mm_s);
    assert(stackforce_receiver_start(NULL) == ESP_ERR_INVALID_ARG);
    stackforce_receiver_config_t cfg = {.sender_mac = {2, 1, 2, 3, 4, 5}, .have_key = true};
    assert(stackforce_receiver_start(&cfg) == ESP_OK);
    assert(stackforce_receiver_start(&cfg) == ESP_ERR_INVALID_STATE);
    robot_packet_t p = {.session = 123, .sequence = 1, .command = ROBOT_STOP, .flags = 7,
                        .score = 90, .distance_mm = 1500, .target_mm = 1000};
    deliver(&p, false, true); assert(!queued);
#if ESP_IDF_VERSION_MAJOR >= 5
    deliver(&p, true, false); assert(!queued);
#endif
    deliver(&p, true, true); assert(queued);
    assert(!stackforce_receiver_poll(true).forward_mm_s && !queued);
    p.command = ROBOT_FOLLOW; p.sequence++;
    deliver(&p, true, true);
    assert(stackforce_receiver_poll(true).forward_mm_s == 150);
    robot_packet_t telemetry;
    assert(stackforce_receiver_telemetry(&telemetry) && telemetry.sequence == 2);
    assert(!stackforce_receiver_poll(false).forward_mm_s);
    assert(stackforce_receiver_poll(true).forward_mm_s == 150);
    s_config.have_key = false;
    assert(!stackforce_receiver_poll(true).forward_mm_s);
    s_config.have_key = true;
    clock_ms = 399; assert(stackforce_receiver_poll(true).forward_mm_s == 150);
    clock_ms = 400; assert(!stackforce_receiver_poll(true).forward_mm_s);
    deliver(&p, true, true); // Duplicate cannot extend the watchdog.
    assert(!stackforce_receiver_poll(true).forward_mm_s);
    p.sequence++; deliver(&p, true, true);
    assert(stackforce_receiver_poll(true).forward_mm_s == 150);
    uint8_t invalid[32] = {0};
    esp_now_recv_info_t info = {.src_addr = cfg.sender_mac, .des_addr = own};
    receive_bytes(info.src_addr, info.des_addr, invalid, sizeof(invalid));
    assert(!stackforce_receiver_poll(true).forward_mm_s);
    assert(!stackforce_receiver_telemetry(&telemetry));
    p.sequence++; deliver(&p, true, true);
    assert(stackforce_receiver_poll(true).forward_mm_s == 150);
    receive_bytes(info.src_addr, info.des_addr, invalid, 1);
    assert(!stackforce_receiver_poll(true).forward_mm_s);
    vQueueDelete(s_queue);
    puts("PASS robot receiver: source filtering, callback queue, encryption gate, arming and watchdog");
}
