/* SPDX-License-Identifier: Apache-2.0 */
#include <assert.h>
#include <setjmp.h>
#include "robot_sender.c"

static int64_t now;
static bool voice_call;
static int camera_calls, range_calls, transmissions, modifications;
static int delay_count, stop_after;
static jmp_buf worker;
static esp_now_send_cb_t callback;
static esp_now_peer_info_t last_peer;
static robot_packet_t transmitted;
static bool fail_send, fail_range, fail_camera;

void vTaskDelay(unsigned ticks) { now += ticks; if (++delay_count >= stop_after) longjmp(worker, 1); }
int64_t esp_timer_get_time(void) { return now * 1000; }
uint32_t esp_random(void) { return 123; }
const char *esp_err_to_name(esp_err_t err) { (void)err; return "fake"; }
bool muse_voice_in_call(void) { return voice_call; }
bool config_get_str(const char *key, char *value, size_t size) { (void)key; (void)value; (void)size; return false; }
bool config_set_str(const char *key, const char *value) { (void)key; (void)value; return true; }
bool config_erase_key(const char *key) { (void)key; return true; }
int xTaskCreateWithCaps(void (*fn)(void *), const char *name, unsigned stack, void *arg,
                       int priority, void *handle, unsigned caps)
{
    assert(fn && name && stack >= 4096 && !arg && priority == 2 && !handle);
    assert(caps == (MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
    return pdPASS;
}
esp_err_t esp_wifi_get_mac(int interface, uint8_t *mac) { (void)interface; memset(mac, 2, 6); return ESP_OK; }
esp_err_t esp_wifi_get_channel(uint8_t *channel, wifi_second_chan_t *secondary)
{ *channel = 6; *secondary = 0; return ESP_OK; }
esp_err_t esp_now_init(void) { return ESP_OK; }
esp_err_t esp_now_register_send_cb(esp_now_send_cb_t fn) { callback = fn; return ESP_OK; }
bool esp_now_is_peer_exist(const uint8_t *mac) { (void)mac; return false; }
esp_err_t esp_now_add_peer(const esp_now_peer_info_t *peer)
{ assert(peer->channel == 0 && peer->ifidx == WIFI_IF_STA); last_peer = *peer; modifications++; return ESP_OK; }
esp_err_t esp_now_mod_peer(const esp_now_peer_info_t *peer) { return esp_now_add_peer(peer); }
esp_err_t esp_now_del_peer(const uint8_t *mac) { (void)mac; return ESP_OK; }
esp_err_t esp_now_send(const uint8_t *mac, const uint8_t *bytes, size_t size)
{
    assert(!memcmp(mac, s_config.peer, 6) && size == 32);
    assert(robot_packet_decode(bytes, size, &transmitted));
    transmissions++;
    return fail_send ? ESP_FAIL : ESP_OK;
}
cJSON *grove_camera_detect(const char **error)
{
    *error = NULL; camera_calls++; now += 350;
    return fail_camera ? NULL : cJSON_Parse("{\"units\":\"fraction\",\"objects\":[{\"label\":\"Face\",\"score\":90,\"x\":0.5,\"w\":0.2}]}");
}
esp_err_t distance_sensor_read(uint16_t *mm)
{ range_calls++; now += 40; *mm = fail_range ? 0 : 1500; return fail_range ? ESP_FAIL : ESP_OK; }

static void run(void (*task)(void *), int delays)
{
    delay_count = 0; stop_after = delays;
    if (!setjmp(worker)) task(NULL);
}
static void sample(void) { run(sampler_task, 1); }
static void transmit(void) { run(sender_task, 2); }
static void ack(void) { callback(NULL, ESP_NOW_SEND_SUCCESS); }

int main(void)
{
    robot_sender_start();
    assert(s_ready && !s_config.enabled && !s_config.following && !robot_sender_active());
    sample(); transmit();
    assert(!camera_calls && !range_calls && !transmissions);
    assert(!robot_sender_console_command("unrelated"));
    robot_sender_console_command("robot_send=1"); assert(!s_config.enabled);
    robot_sender_console_command("robot_peer=ff:ff:ff:ff:ff:ff"); assert(!s_config.have_peer);
    robot_sender_console_command("robot_peer=02:01:02:03:04:05"); assert(s_config.have_peer);
    robot_sender_console_command("robot_send=1"); assert(robot_sender_active());
    robot_sender_console_command("robot_follow=1"); assert(!s_config.following);
    sample(); transmit();
    assert(transmissions == 1 && transmitted.command == ROBOT_STOP && transmitted.flags == 7);
    assert(!last_peer.encrypt && transmitted.distance_mm == 1500);
    transmit(); assert(transmissions == 1); // One send in flight until its callback.
    ack();
    robot_sender_console_command("robot_key=00112233445566778899aabbccddeeff"); assert(!s_config.have_key);
    robot_sender_console_command("robot_send=0");
    robot_sender_console_command("robot_key=00112233445566778899aabbccddeeff"); assert(s_config.have_key);
    robot_sender_console_command("robot_send=1");
    sample(); transmit(); ack();
    assert(last_peer.encrypt && last_peer.lmk[1] == 0x11);
    robot_sender_console_command("robot_follow=1"); assert(s_config.following);
    transmit(); ack(); assert(transmitted.command == ROBOT_STOP); // Need fresh samples after arming.
    sample(); transmit(); ack();
    assert(transmitted.command == ROBOT_FOLLOW && transmitted.score == 90);
    now += 2000; transmit(); ack(); assert(transmitted.command == ROBOT_STOP);
    fail_range = true; sample(); transmit(); ack();
    assert(!(transmitted.flags & ROBOT_RANGE_OK) && transmitted.command == ROBOT_STOP);
    fail_range = false; fail_camera = true; sample(); transmit(); ack();
    assert(!(transmitted.flags & ROBOT_PERSON) && transmitted.command == ROBOT_STOP);
    fail_camera = false;
    sample(); voice_call = true; transmit(); ack(); assert(transmitted.command == ROBOT_STOP);
    voice_call = false;
    robot_sender_console_command("robot_follow=0");
    sample(); transmit(); ack(); assert(transmitted.command == ROBOT_STOP);
    fail_send = true; transmit(); assert(!s_pending && s_last_error == ESP_FAIL);
    robot_sender_console_command("robot_distance=400"); assert(s_config.target_mm == 1000);
    robot_sender_console_command("robot_distance=1200"); assert(s_config.target_mm == 1200);
    robot_sender_console_command("robot_send=0"); assert(!s_config.following);
    int before = camera_calls;
    sample(); assert(camera_calls == before);
    assert(modifications > 0);
    puts("PASS robot sender: configuration, encryption, heartbeat, sensor failures, stale data and disarming");
}
