/* SPDX-License-Identifier: Apache-2.0 */
#include <assert.h>
#include "grove_camera.c"

enum mode { HEALTHY, NACK, NO_REPLY, SENSOR_ERROR, SAMPLE_ERROR, BAD_IMAGE,
            BAD_BASE64, BAD_EVENT, OVERSIZED_AVAILABLE, ALLOC_FAIL, PADDED_JPEG,
            BAD_IMAGE_ONCE,
            /* AT+INVOKE detection */
            INFO_PLAIN, INFO_ERROR, INFO_SILENT, NO_MODEL, INVOKE_EVENT_ERROR,
            BAD_BOXES, NO_DATA, CLASSIFY, MANY_BOXES, NO_RESOLUTION, POINTS,
            REAL_EMPTY, REAL_FACE,
            /* I2C faults seen on the BOX-3 */
            LOST_REPLY_ONCE, LOST_EVENT_ONCE, INVOKE_NACK };
/* {"name":"Person Detection","classes":["person","cat"]}, as SenseCraft stores it. */
#define INFO_BASE64 "eyJuYW1lIjoiUGVyc29uIERldGVjdGlvbiIsImNsYXNzZXMiOlsicGVyc29uIiwiY2F0Il19"
/* Captured from a Grove Vision AI V2 (firmware 2025.01.02, SenseCraft
 * "Face Detection") over its USB serial port: unquoted Base64 of
 * {"uuid":"0x9001","name":"Face Detection",...,"classes":["Face"],...}. */
#define REAL_INFO_BASE64 \
    "eyJ1dWlkIjoiMHg5MDAxIiwibmFtZSI6IkZhY2UgRGV0ZWN0aW9uIiwidmVyc2lvbiI6IjEuMC4wIiwiY2F0ZWdv" \
    "cnkiOiJPYmplY3QgRGV0ZWN0aW9uIiwibW9kZWxfdHlwZSI6IlRGTGl0ZSIsImFsZ29yaXRobSI6IllPTE8iLCJk" \
    "ZXNjcmlwdGlvbiI6IlRoaXMgbW9kZWwgaXMgZm9yIGZhY2UgZGV0ZWN0aW9uLiIsImltYWdlIjoiaHR0cHM6Ly9m" \
    "aWxlcy5zZWVlZHN0dWRpby5jb20vc3NjbWEvc3RhdGljL2RldGVjdGlvbl9mYWNlLnBuZyIsImNsYXNzZXMiOlsi" \
    "RmFjZSJdLCJjb25maWciOnsiY29uZmlkZW5jZV90aHJlc2hvbGQiOjAuNSwiaW91X3RocmVzaG9sZCI6MC40NX0s" \
    "ImRldmljZXMiOlsid2UyIl0sInVybCI6Imh0dHBzOi8vZmlsZXMuc2VlZWRzdHVkaW8uY29tL3NzY21hL21vZGVs" \
    "X3pvby9kZXRlY3Rpb24vZmFjZV9kZXRlY3Rpb24vc3dpZnRfeW9sb18xeGIxNl8zMDBlX2NvY29fMzAwX2ludDhf" \
    "c2hhMV8yMjg3Yjk1MTEwMTAwN2Q0Y2QxZDA5YzNkYTY4ZTUzZTZmMjNhMDcxX3ZlbGEudGZsaXRlIiwiYXV0aG9y" \
    "IjoiU2VlZWQgU3R1ZGlvIiwibGljZW5zZSI6Ik1JVCJ9"
static int invoke_count, info_count;
static enum mode mode;
static char queue[8192];
static size_t pending, cursor, requested;
static int last_operation, create_fail, device_fail, task_fail, task_deleted;
static int command_count, sample_count, nack_writes;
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
    if (nack_writes > 0) { nack_writes--; return ESP_FAIL; }
    /* After INVOKE, every read NACKs: an I2C fault, not a missing model. */
    if (mode == INVOKE_NACK && invoke_count && p[1] != SSCMA_CMD_WRITE) return ESP_FAIL;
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
            enqueue("\r{\"type\":1,\"name\":\"INVOKE\",\"code\":0,\"data\":{\"boxes\":[[1,1,1,1,1,1]]}}\n");
            enqueue("\r{\"type\":0,\"name\":\"BREAK\",\"code\":0}\n");
        } else if (!strcmp(at, "AT+INFO?\r\n")) {
            info_count++;
            if (mode == INFO_ERROR) enqueue("\r{\"type\":0,\"name\":\"INFO?\",\"code\":3}\n");
            else if (mode == INFO_PLAIN)
                enqueue("\r{\"type\":0,\"name\":\"INFO\",\"code\":0,\"data\":{\"info\":"
                        "\"{\\\"name\\\":\\\"Plain\\\",\\\"classes\\\":[\\\"dog\\\"]}\"}}\n");
            else if (mode == REAL_EMPTY || mode == REAL_FACE)
                enqueue("\r{\"type\": 0, \"name\": \"INFO?\", \"code\": 0, \"data\": {\"crc16_maxim\": 63636, "
                        "\"info\": \"" REAL_INFO_BASE64 "\"}}\n");
            else if (mode != INFO_SILENT)
                enqueue("\r{\"type\":0,\"name\":\"INFO?\",\"code\":0,\"data\":{\"crc16_maxim\":1,"
                        "\"info\":\"\\\"" INFO_BASE64 "\\\"\"}}\n");
        } else if (!strcmp(at, "AT+INVOKE=1,0,1\r\n")) {
            invoke_count++;
            if (mode == NO_MODEL) {
                enqueue("\r{\"type\":0,\"name\":\"INVOKE\",\"code\":3}\n");
                return ESP_OK;
            }
            if (mode == REAL_EMPTY || mode == REAL_FACE) {
                /* Verbatim from the Grove: an extra MODEL reply first, and an
                 * event whose "count" is not the number of boxes. */
                enqueue("\r{\"type\": 0, \"name\": \"MODEL\", \"code\": 0, \"data\": {\"model\": {\"id\": 1, "
                        "\"type\": 0, \"address\": 4194304, \"size\": 0}}}\n");
                enqueue("\r{\"type\": 0, \"name\": \"INVOKE\", \"code\": 0, \"data\": {\"model\": {\"id\": 1, "
                        "\"type\": 0, \"address\": 4194304, \"size\": 0}, \"algorithm\": {\"type\": 3, "
                        "\"categroy\": 1, \"input_from\": 1, \"config\": {\"tscore\": 50, \"tiou\": 35}}, "
                        "\"sensor\": {\"id\": 1, \"type\": 1, \"state\": 1, \"opt_id\": 2, "
                        "\"opt_detail\": \"640x480 Auto\"}}}\n");
                if (mode == REAL_EMPTY)
                    enqueue("\r{\"type\": 1, \"name\": \"INVOKE\", \"code\": 0, \"data\": {\"count\": 1, "
                            "\"perf\": [2, 20, 0], \"boxes\": [], \"resolution\": [640, 480], \"rotate\": 0}}\n");
                else /* a face in view; x, y is the box centre */
                    enqueue("\r{\"type\": 1, \"name\": \"INVOKE\", \"code\": 0, \"data\": {\"count\": 1, "
                            "\"perf\": [2, 20, 0], \"boxes\": [[259, 97, 185, 180, 80, 0]], "
                            "\"resolution\": [640, 480]}}\n");
                return ESP_OK;
            }
            if (mode == LOST_REPLY_ONCE && invoke_count == 1) return ESP_OK; /* reply lost */
            enqueue("\r{\"type\":0,\"name\":\"INVOKE\",\"code\":0,\"data\":{\"model\":{\"id\":1}}}\n");
            if (mode == LOST_EVENT_ONCE && invoke_count == 1) return ESP_OK; /* event lost */
            if (mode == INVOKE_EVENT_ERROR) enqueue("\r{\"type\":1,\"name\":\"INVOKE\",\"code\":1}\n");
            else if (mode == NO_DATA) enqueue("\r{\"type\":1,\"name\":\"INVOKE\",\"code\":0}\n");
            else if (mode == BAD_BOXES)
                enqueue("\r{\"type\":1,\"name\":\"INVOKE\",\"code\":0,\"data\":{\"boxes\":[[1,2,\"x\"]]}}\n");
            else if (mode == CLASSIFY)
                enqueue("\r{\"type\":1,\"name\":\"INVOKE\",\"code\":0,\"data\":{\"classes\":[[91,1]],"
                        "\"resolution\":[96,96]}}\n");
            else if (mode == POINTS)
                enqueue("\r{\"type\":1,\"name\":\"INVOKE\",\"code\":0,\"data\":{\"points\":[[48,24,80,0]],"
                        "\"resolution\":[96,96]}}\n");
            else if (mode == MANY_BOXES) {
                enqueue("\r{\"type\":1,\"name\":\"INVOKE\",\"code\":0,\"data\":{\"boxes\":[");
                for (int i = 0; i < 25; i++) enqueue(i ? ",[10,10,4,4,50,0]" : "[10,10,4,4,50,0]");
                enqueue("],\"resolution\":[192,192]}}\n");
            } else
                /* A person centred 1/4 across, plus an unknown class 7 and an
                 * oversized box: labels fall back, positions clamp to [0, 1]. */
                enqueue(mode == NO_RESOLUTION
                        ? "\r{\"type\":1,\"name\":\"INVOKE\",\"code\":0,\"data\":{\"boxes\":[[48,96,40,80,87,0]]}}\n"
                        : "\r{\"type\":1,\"name\":\"INVOKE\",\"code\":0,\"data\":{\"count\":2,"
                          "\"perf\":[5,42,1],\"boxes\":[[48,96,40,80,87,0],[300,10,400,20,140,7]],"
                          "\"resolution\":[192,192]}}\n");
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
static int real_base64_decode(unsigned char *dst, size_t cap, size_t *got,
                              const unsigned char *src, size_t n) {
    static const char alphabet[] =
        "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    unsigned value = 0, bits = 0; size_t out = 0;
    for (size_t i = 0; i < n && src[i] != '='; i++) {
        const char *at = strchr(alphabet, src[i]);
        if (!at || !src[i]) return -1;
        value = value << 6 | (unsigned)(at - alphabet); bits += 6;
        if (bits >= 8) { bits -= 8; if (out == cap) return -2; dst[out++] = (value >> bits) & 255; }
    }
    *got = out; return 0;
}
int mbedtls_base64_decode(unsigned char *dst, size_t cap, size_t *got,
                          const unsigned char *src, size_t n) {
    if ((n == strlen(INFO_BASE64) && !memcmp(src, INFO_BASE64, n))
        || (n == strlen(REAL_INFO_BASE64) && !memcmp(src, REAL_INFO_BASE64, n)))
        return real_base64_decode(dst, cap, got, src, n);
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
static const char *detect_error;
static cJSON *detect(enum mode selected) {
    mode = selected; pending = cursor = 0; now_ms = 0; invoke_count = info_count = 0;
    detect_error = (void *)1;
    cJSON *result = grove_camera_detect(&detect_error);
    assert(!atomic_load(&s_busy) && !s_rx.buf);
    assert(result ? !detect_error : detect_error != NULL);
    return result;
}
static bool near(double a, double b) { return a - b < 1e-9 && b - a < 1e-9; }
static double field(const cJSON *o, const char *key) {
    const cJSON *v = cJSON_GetObjectItemCaseSensitive(o, key);
    assert(cJSON_IsNumber(v)); return v->valuedouble;
}
static const char *text(const cJSON *o, const char *key) {
    return cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(o, key));
}
static const cJSON *entry(const cJSON *o, const char *list, int i) {
    const cJSON *item = cJSON_GetArrayItem(cJSON_GetObjectItemCaseSensitive(o, list), i);
    assert(cJSON_IsObject(item)); return item;
}
static void test_detect(void) {
    int before = command_count, samples = sample_count;
    cJSON *r = detect(HEALTHY);
    assert(r && command_count - before == 4 && invoke_count == 1 && info_count == 1);
    assert(sample_count == samples); /* results only: no photo is sampled */
    assert(!strcmp(text(r, "model"), "Person Detection") && !strcmp(text(r, "units"), "fraction"));
    assert(field(r, "count") == 2 && field(r, "inference_ms") == 42);
    assert(cJSON_GetArraySize(cJSON_GetObjectItem(r, "objects")) == 2);
    const cJSON *o = entry(r, "objects", 0);
    assert(!strcmp(text(o, "label"), "person") && field(o, "score") == 87);
    assert(near(field(o, "x"), 0.25) && near(field(o, "y"), 0.5));
    assert(near(field(o, "w"), 0.21) && near(field(o, "h"), 0.42));
    o = entry(r, "objects", 1);
    assert(!strcmp(text(o, "label"), "class 7") && field(o, "score") == 100);
    assert(near(field(o, "x"), 1) && near(field(o, "y"), 0.05) && near(field(o, "w"), 1));
    assert(!cJSON_GetObjectItem(r, "points") && !cJSON_GetObjectItem(r, "classifications"));
    cJSON_Delete(r);

    r = detect(INFO_PLAIN);
    assert(r && !strcmp(text(r, "model"), "Plain"));
    assert(!strcmp(text(entry(r, "objects", 0), "label"), "dog"));
    cJSON_Delete(r);
    r = detect(INFO_ERROR); /* labels are optional */
    assert(r && !cJSON_GetObjectItem(r, "model"));
    assert(!strcmp(text(entry(r, "objects", 0), "label"), "class 0"));
    cJSON_Delete(r);
    r = detect(REAL_EMPTY); /* real Grove replies with no face in view */
    assert(r && !strcmp(text(r, "model"), "Face Detection") && !strcmp(text(r, "units"), "fraction"));
    assert(field(r, "count") == 0 && field(r, "inference_ms") == 20);
    assert(cJSON_GetArraySize(cJSON_GetObjectItem(r, "objects")) == 0);
    cJSON_Delete(r);
    r = detect(REAL_FACE); /* real Grove event with a face in view */
    assert(r && field(r, "count") == 1 && cJSON_GetArraySize(cJSON_GetObjectItem(r, "objects")) == 1);
    o = entry(r, "objects", 0);
    assert(!strcmp(text(o, "label"), "Face") && field(o, "score") == 80);
    assert(near(field(o, "x"), 0.4) && near(field(o, "y"), 0.2));
    assert(near(field(o, "w"), 0.29) && near(field(o, "h"), 0.38));
    cJSON_Delete(r);
    r = detect(INFO_SILENT);
    assert(r && now_ms >= 4000 && now_ms < DETECT_MS && !cJSON_GetObjectItem(r, "model"));
    cJSON_Delete(r);

    r = detect(CLASSIFY);
    assert(r && field(r, "count") == 0 && cJSON_GetArraySize(cJSON_GetObjectItem(r, "objects")) == 0);
    o = entry(r, "classifications", 0);
    assert(!strcmp(text(o, "label"), "cat") && field(o, "score") == 91 && !cJSON_GetObjectItem(o, "x"));
    cJSON_Delete(r);
    r = detect(POINTS);
    o = entry(r, "points", 0);
    assert(field(r, "count") == 1 && !strcmp(text(o, "label"), "person") && field(o, "score") == 80);
    assert(near(field(o, "x"), 0.5) && near(field(o, "y"), 0.25));
    cJSON_Delete(r);
    r = detect(MANY_BOXES); /* the total is kept, the list is capped */
    assert(r && field(r, "count") == 25);
    assert(cJSON_GetArraySize(cJSON_GetObjectItem(r, "objects")) == DETECT_MAX_ITEMS);
    cJSON_Delete(r);
    r = detect(NO_RESOLUTION); /* no frame size: raw pixels, labelled as such */
    o = entry(r, "objects", 0);
    assert(!strcmp(text(r, "units"), "pixels") && field(o, "score") == 87);
    assert(field(o, "x") == 48 && field(o, "y") == 96 && field(o, "w") == 40 && field(o, "h") == 80);
    cJSON_Delete(r);

    assert(!detect(NO_MODEL) && strstr(detect_error, "SenseCraft") && invoke_count == 1);
    assert(!detect(INVOKE_EVENT_ERROR) && strstr(detect_error, "SenseCraft"));
    assert(!detect(BAD_BOXES) && strstr(detect_error, "invalid detection"));
    assert(!detect(NO_DATA) && strstr(detect_error, "invalid detection"));
    assert(!detect(SENSOR_ERROR) && !strstr(detect_error, "SenseCraft") && invoke_count == 0);
    assert(!detect(NACK) && strstr(detect_error, "unavailable"));
    assert(!detect(NO_REPLY) && strstr(detect_error, "timed out") && now_ms < DETECT_MS);
    assert(!detect(OVERSIZED_AVAILABLE));
    r = detect(HEALTHY); assert(r); cJSON_Delete(r); /* recovery */

    /* One retry, within the same deadline, for the faults seen on the BOX-3. */
    r = detect(LOST_REPLY_ONCE);
    assert(r && invoke_count == 2 && info_count == 2 && now_ms >= STEP_MS && now_ms < DETECT_MS);
    assert(!strcmp(text(entry(r, "objects", 0), "label"), "person"));
    cJSON_Delete(r);
    r = detect(LOST_EVENT_ONCE); /* the event wait is bounded too, not the whole deadline */
    assert(r && invoke_count == 2 && now_ms >= STEP_MS && now_ms < 2 * STEP_MS);
    cJSON_Delete(r);
    nack_writes = 1;
    before = command_count;
    r = detect(HEALTHY);
    assert(r && !nack_writes && command_count - before == 4 && invoke_count == 1);
    cJSON_Delete(r);
    assert(!detect(INVOKE_NACK) && strstr(detect_error, "unavailable") && invoke_count == 1);
    assert(!detect(NO_MODEL) && invoke_count == 1); /* a rejection is not retried */
    assert(!detect(NO_REPLY) && strstr(detect_error, "timed out") && now_ms >= 2 * STEP_MS);
    assert(now_ms < DETECT_MS);
    atomic_store(&s_busy, true);
    const char *error;
    now_ms = 0;
    assert(!grove_camera_detect(&error) && !strcmp(error, "camera busy"));
    assert(now_ms >= COMMAND_WAIT_MS); /* waited for a presence check first */
    atomic_store(&s_busy, false);
}
static void test_presence(void) {
    int best = -1;
    mode = HEALTHY; pending = cursor = 0; now_ms = 0; invoke_count = info_count = 0;
    /* 87 and an over-range 140, clamped to 100: the best is 100. */
    assert(grove_camera_presence(&best) == ESP_OK && best == 100);
    assert(invoke_count == 1 && info_count == 0 && !atomic_load(&s_busy) && !s_rx.buf);
    mode = REAL_EMPTY;
    assert(grove_camera_presence(&best) == ESP_OK && best == 0);
    mode = REAL_FACE;
    assert(grove_camera_presence(&best) == ESP_OK && best == 80);
    mode = NO_REPLY; now_ms = 0;
    assert(grove_camera_presence(&best) != ESP_OK && best == 0 && now_ms < PRESENCE_MS + 100);
    int before = command_count; now_ms = 0; best = -1;
    atomic_store(&s_busy, true); /* a command holds the camera: no waiting */
    assert(grove_camera_presence(&best) == ESP_ERR_INVALID_STATE && best == 0);
    assert(command_count == before && now_ms == 0);
    atomic_store(&s_busy, false);
}
int main(void) {
    i2c_bus_handle_t bus = (void *)99;
    assert(grove_i2c_acquire(NULL, 0) == ESP_ERR_INVALID_ARG);
    assert(grove_i2c_acquire(&bus, -1) == ESP_ERR_INVALID_ARG);
    create_fail = 1;
    assert(grove_i2c_acquire(&bus, 0) == ESP_ERR_NO_MEM && !bus && !atomic_load(&s_busy));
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
    test_detect();
    test_presence();
    assert(grove_camera_console_command("camera_detect"));
    assert(grove_camera_console_command("camera_test")); /* shares the one test slot */
    mode = HEALTHY; pending = cursor = 0; created_task(NULL);
    assert(task_deleted == 2 && !atomic_load(&s_console_busy));
    /* A distance operation owns the same lock as camera and presence. */
    int commands_before = command_count;
    assert(grove_i2c_acquire(&bus, 0) == ESP_OK && bus == (void *)1);
    int best;
    assert(grove_camera_presence(&best) == ESP_ERR_INVALID_STATE);
    assert(grove_i2c_acquire(&bus, 40) == ESP_ERR_INVALID_STATE && !bus);
    assert(atomic_load(&s_busy) && command_count == commands_before);
    grove_i2c_release();
    assert(!atomic_load(&s_busy));
    assert(grove_i2c_acquire(&bus, 0) == ESP_OK && bus == (void *)1);
    grove_i2c_release();
    puts("PASS Grove: 3.3V pins, fragmented I2C, stale frames, NACK, deadlines, errors, JPEG validation, "
         "on-board detection, labels, busy and recovery");
    return 0;
}
