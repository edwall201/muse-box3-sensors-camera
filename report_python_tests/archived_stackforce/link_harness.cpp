#include <cassert>
#include <cstring>
#include <cstdio>
#include "stackforce_link.h"
#include "stackforce_receiver.h"
#include "radio_test_fakes.h"

WiFiClass WiFi;
ESPClass ESP;
static int starts, restarts, modes;
bool WiFiClass::mode(int value) { modes++; return value == WIFI_STA || value == WIFI_OFF; }
void ESPClass::restart() { restarts++; }
int64_t esp_timer_get_time() { return 1000000; }
esp_err_t esp_read_mac(uint8_t *mac, int) { memset(mac, 0x22, 6); return ESP_OK; }
esp_err_t esp_wifi_set_channel(uint8_t, int) { return ESP_OK; }
esp_err_t esp_now_deinit() { return ESP_OK; }
extern "C" esp_err_t stackforce_receiver_start(const stackforce_receiver_config_t *) { starts++; return ESP_OK; }
extern "C" robot_motion_t stackforce_receiver_poll(bool) { return {}; }
extern "C" bool stackforce_receiver_telemetry(robot_packet_t *) { return false; }
extern "C" uint32_t stackforce_receiver_age_ms() { return UINT32_MAX; }

int main()
{
    stackforce_link_begin();
    assert(stackforce_link_hardware_enabled() == !STACKFORCE_BENCH_ONLY);
    assert(starts == 0 && modes == 0); // No WiFi/ESP-NOW at boot.
    int channels[] = {1000, 1000, 1000, 1000, 200, 1000};
    stackforce_link_rc_frame(true);
    float forward = 4, turn = 6;
    bool motor = false, servo = false;
    stackforce_link_apply(&forward, &turn, &motor, &servo, channels, 15, 120);
    if (!STACKFORCE_BENCH_ONLY) {
        assert(motor && servo && forward == 4 && turn == 6);
        stackforce_link_console("link_radio=1");
        assert(starts == 0); // Do not start WiFi while motors are enabled.
    } else {
        assert(!motor && !servo);
    }
    channels[4] = 1800;
    stackforce_link_apply(&forward, &turn, &motor, &servo, channels, 15, 120);
    assert(!motor && !servo);
    stackforce_link_console("link_radio=1");
    assert(starts == 1);
    stackforce_link_console("link_radio=1");
    assert(starts == 1); // Explicit enable is idempotent.
    channels[4] = 200;
    stackforce_link_apply(&forward, &turn, &motor, &servo, channels, 15, 120);
    stackforce_link_console("follow=1");
    assert(!stackforce_link_following()); // Calibration is NOT a manual startup gate.
    channels[4] = 1800;
    stackforce_link_apply(&forward, &turn, &motor, &servo, channels, 15, 120);
    stackforce_link_console("link_radio=0");
    assert(restarts == 1 && !stackforce_link_following());
    puts("PASS manual startup with unverified calibration; radio requires explicit enable");
}
