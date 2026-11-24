/* SPDX-License-Identifier: Apache-2.0 */
#include <assert.h>
#include "grove_camera.c"

enum mode { HEALTHY, NACK, NO_REPLY, SENSOR_ERROR, SAMPLE_ERROR, BAD_IMAGE,
            BAD_BASE64, BAD_EVENT, OVERSIZED_AVAILABLE, ALLOC_FAIL, PADDED_JPEG,
            BAD_IMAGE_ONCE };
static enum mode mode;
static char queue[8192];
static size_t pending, cursor, requested;
static int last_operation, create_fail, device_fail, task_fail, task_deleted;
static int command_count, sample_count;
static int capture_samples, decode_delay_ms;
static int64_t now_ms;
static void (*created_task)(void *);

void vTaskDelay(unsigned ms) { now_ms += ms; }
void vTaskDeleteWithCaps(void *arg) { assert(!arg); task_deleted++; }
int64_t esp_timer_get_time(void) { return now_ms * 1000; }
const char *esp_err_to_name(int e) { (void)e; return "test"; }
void *heap_caps_malloc(size_t n, unsigned caps) {
    assert(caps == (MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
    return mode == ALLOC_FAIL ? NULL : malloc(n);
}
int xTaskCreateWithCaps(void (*fn)(void *), const char *name, unsigned stack,
                       void *arg, int priority, void *handle, unsigned caps) {
    assert(!strcmp(name, "grove_test") && stack == 8192 && !arg && priority == 4 && !handle);
    assert(caps == (MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
    created_task = fn;
    return !task_fail;
}
i2c_bus_handle_t i2c_bus_create(i2c_port_t port, const i2c_config_t *cfg) {
    assert(port == I2C_NUM_SW_0 && cfg->mode == I2C_MODE_MASTER);
    assert(cfg->sda_io_num == 39 && cfg->scl_io_num == 21);
    assert(cfg->sda_pullup_en && cfg->scl_pullup_en && cfg->master.clk_speed == 200000);
    return create_fail ? NULL : (void *)1;
}
i2c_bus_device_handle_t i2c_bus_device_create(i2c_bus_handle_t bus, unsigned address, unsigned hz) {
    assert(bus == (void *)1 && address == 0x62 && hz == 200000);
    return device_fail ? NULL : (void *)2;
}
static void enqueue(const char *text) {
    size_t n = strlen(text); assert(pending + n < sizeof(queue));
    memcpy(queue + pending, text, n); pending += n;
}
int i2c_bus_write_bytes(i2c_bus_device_handle_t dev, uint8_t mem, size_t n, const uint8_t *p) {
    assert(dev == (void *)2 && mem == NULL_I2C_MEM_ADDR && n >= 6 && p[0] == 0x10);
    if (mode == NACK) return ESP_FAIL;
    size_t size = (size_t)p[2] << 8 | p[3];
    last_operation = p[1]; requested = size;
    if (p[1] == SSCMA_CMD_WRITE) {
        assert(size + 6 == n && p[n - 1] == 0 && p[n - 2] == 0);
        char at[251]; assert(size < sizeof(at)); memcpy(at, p + 4, size); at[size] = 0;
        command_count++;
        if (mode == NO_REPLY) return ESP_OK;
        if (!strcmp(at, "AT+BREAK\r\n")) {
            pending = cursor = 0;
            /* A stale event ahead of BREAK must never become the new photo. */
            enqueue("\r{\"type\":1,\"name\":\"SAMPLE\",\"code\":0,\"data\":{\"image\":\"stale\"}}\n");
            enqueue("\r{\"type\":0,\"name\":\"BREAK\",\"code\":0}\n");
        } else if (!strcmp(at, "AT+SENSOR=1,1,2\r\n")) {
            enqueue(mode == SENSOR_ERROR ? "\r{\"type\":0,\"name\":\"SENSOR\",\"code\":4}\n"
                                        : "\r{\"type\":0,\"name\":\"SENSOR\",\"code\":0}\n");
        } else if (!strcmp(at, "AT+SAMPLE=1\r\n")) {
            sample_count++;
            capture_samples++;
            if (mode == SAMPLE_ERROR) enqueue("\r{\"type\":0,\"name\":\"SAMPLE\",\"code\":4}\n");
            else {
                enqueue("\r{\"type\":0,\"name\":\"SAMPLE\",\"code\":0}\n");
                enqueue(mode == BAD_EVENT ? "\r{\"type\":1,\"name\":\"SAMPLE\",\"code\":4,\"data\":{\"image\":\"/9j/2Q==\"}}\n"
                                         : mode == PADDED_JPEG ? "\r{\"type\":1,\"name\":\"SAMPLE\",\"code\":0,\"data\":{\"image\":\"/9j/2QAA\",\"padding\":\""
                                         : "\r{\"type\":1,\"name\":\"SAMPLE\",\"code\":0,\"data\":{\"image\":\"/9j/2Q==\",\"padding\":\"");
                if (mode != BAD_EVENT) {
                    for (int i = 0; i < 600; i++) enqueue("x");
                    enqueue("\"}}\n");
                }
            }
        } else assert(0);
    } else {
        assert(n == 6 && p[4] == 0 && p[5] == 0);
        assert(p[1] == SSCMA_CMD_READ || p[1] == SSCMA_CMD_AVAILABLE);
    }
    return ESP_OK;
}
int i2c_bus_read_bytes(i2c_bus_device_handle_t dev, uint8_t mem, size_t n, uint8_t *p) {
    assert(dev == (void *)2 && mem == NULL_I2C_MEM_ADDR);
    if (last_operation == SSCMA_CMD_AVAILABLE) {
        assert(n == 2 && !requested);
        size_t remain = mode == OVERSIZED_AVAILABLE ? 65535 : pending - cursor;
        p[0] = remain >> 8; p[1] = remain & 255;
    } else {
        assert(last_operation == SSCMA_CMD_READ && requested == n);
        assert(n <= 250 && n <= pending - cursor);
        memcpy(p, queue + cursor, n); cursor += n;
    }
    return ESP_OK;
}
/* The decoder is an external library. Stub its known fixture and failure
 * contracts; the transport, framing, JSON and image checks are real code. */
int mbedtls_base64_decode(unsigned char *dst, size_t cap, size_t *got,
                          const unsigned char *src, size_t n) {
    assert(n == 8 && !memcmp(src, mode == PADDED_JPEG ? "/9j/2QAA" : "/9j/2Q==", 8) && cap >= 6);
    if (mode == BAD_BASE64) return -1;
    now_ms += decode_delay_ms;
    bool invalid = mode == BAD_IMAGE || (mode == BAD_IMAGE_ONCE && capture_samples == 1);
    dst[0] = 255; dst[1] = 216; dst[2] = 255; dst[3] = invalid ? 0 : 217;
    *got = 4;
    if (mode == PADDED_JPEG) { dst[4] = dst[5] = 0; *got = 6; }
    return 0;
}
int mbedtls_base64_encode(unsigned char *dst, size_t cap, size_t *got,
                          const unsigned char *src, size_t n) {
    assert(n == 4 && src[0] == 255 && src[1] == 216 && src[2] == 255 && src[3] == 217);
    assert(cap >= 9); memcpy(dst, "/9j/2Q==", 9); *got = 8; return 0;
}
static bool capture(enum mode selected) {
    mode = selected; pending = cursor = 0; now_ms = 0; capture_samples = 0;
    char *photo = (void *)1; const char *error = (void *)1;
    bool ok = grove_camera_capture(&photo, &error);
    assert(!atomic_load(&s_busy) && !s_rx.buf);
    if (ok) { assert(!error && !strcmp(photo, "/9j/2Q==")); free(photo); }
    else assert(!photo && error);
    return ok;
}
int main(void) {
    create_fail = 1; assert(!capture(HEALTHY)); create_fail = 0;
    device_fail = 1; assert(!capture(HEALTHY)); device_fail = 0;
    assert(capture(HEALTHY)); assert(command_count == 3 && sample_count == 1);
    assert(!capture(NACK));
    assert(!capture(NO_REPLY)); assert(now_ms >= 4000 && now_ms < CAPTURE_MS);
    assert(!capture(SENSOR_ERROR)); assert(!capture(SAMPLE_ERROR));
    assert(!capture(BAD_IMAGE)); assert(!capture(BAD_BASE64));
    assert(!capture(BAD_EVENT)); assert(!capture(OVERSIZED_AVAILABLE));
    assert(!capture(ALLOC_FAIL)); assert(capture(HEALTHY)); /* unplug/failure recovery */
    assert(capture(PADDED_JPEG)); /* factory firmware padding is removed */
    assert(capture(BAD_IMAGE_ONCE) && capture_samples == 2);
    assert(!capture(BAD_IMAGE) && capture_samples == 2); /* only one retry */
    decode_delay_ms = CAPTURE_MS - 1000;
    assert(!capture(BAD_IMAGE_ONCE) && capture_samples == 1); /* no new deadline */
    decode_delay_ms = 0;
    assert(capture(HEALTHY) && capture_samples == 1);
    atomic_store(&s_busy, true);
    char *photo; const char *error;
    assert(!grove_camera_capture(&photo, &error) && !strcmp(error, "camera busy"));
    atomic_store(&s_busy, false);
    assert(!grove_camera_console_command("unrelated"));
    task_fail = 1; assert(grove_camera_console_command("camera_test"));
    assert(!atomic_load(&s_console_busy)); task_fail = 0;
    assert(grove_camera_console_command("camera_test"));
    assert(grove_camera_console_command("camera_test")); /* no duplicate task */
    mode = HEALTHY; created_task(NULL);
    assert(task_deleted == 1 && !atomic_load(&s_console_busy));
    puts("PASS Grove: 3.3V pins, fragmented I2C, stale frames, NACK, deadlines, errors, JPEG validation, busy and recovery");
    return 0;
}
