/* SPDX-License-Identifier: Apache-2.0 */
#include <cassert>
#include <initializer_list>
#include "distance_sensor.cpp"

enum Fault { NONE, NACK, WRONG_MODEL, SPAD_TIMEOUT, CAL_TIMEOUT,
             START_TIMEOUT, RANGE_TIMEOUT, RESULT_NACK, CLEAR_NACK, BAD_STATUS, OUT_OF_RANGE };
static Fault fault;
static uint8_t regs[8][256], page;
static bool locked, busy, allocation_fail, task_fail, ranging;
static int acquires, releases, resets, devices, measurements, deleted;
static int64_t now_ms;
static uint16_t target_mm = 1000;
static void (*task)(void *);

void vTaskDelay(unsigned ms) { now_ms += ms; }
int64_t esp_timer_get_time(void) { return now_ms * 1000; }
void vTaskDeleteWithCaps(void *arg) { assert(!arg); deleted++; }
int xTaskCreateWithCaps(void (*fn)(void *), const char *name, unsigned stack,
                       void *arg, int priority, void *handle, unsigned caps)
{
    assert(!strcmp(name, "distance_read") && stack == 4096 && !arg && priority == 4 && !handle);
    assert(caps == (MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
    task = fn;
    return !task_fail;
}

esp_err_t grove_i2c_acquire(i2c_bus_handle_t *bus, int wait_ms)
{
    assert(!locked && wait_ms == 5000);
    if (busy) return ESP_ERR_INVALID_STATE;
    locked = true;
    acquires++;
    *bus = (void *)1;
    return ESP_OK;
}
void grove_i2c_release(void) { assert(locked); locked = false; releases++; }
i2c_bus_device_handle_t i2c_bus_device_create(i2c_bus_handle_t bus, unsigned addr, unsigned hz)
{
    assert(locked && bus == (void *)1 && addr == 0x29 && hz == 200000);
    devices++;
    return allocation_fail ? nullptr : (void *)3;
}

int i2c_bus_write_bytes(i2c_bus_device_handle_t dev, uint8_t mem, size_t n, const uint8_t *data)
{
    assert(locked && dev == (void *)3 && mem == NULL_I2C_MEM_ADDR && n >= 2);
    const uint8_t reg = *data++;
    n--;
    assert(reg + n <= 256);
    if (fault == NACK) return ESP_FAIL;
    if (reg == 0xFF) { assert(n == 1 && data[0] < 8); page = data[0]; return ESP_OK; }
    if (!page && reg == 0xBF && data[0] == 0) {
        memset(regs, 0, sizeof(regs)); ranging = false; resets++;
        memset(regs[0] + 0xB0, 0xFF, 6); // Factory good-SPAD map.
        regs[1][0x91] = 0xA7; // Factory stop variable.
    }
    if (!page && reg == 0x00 && (data[0] & 1)) {
        ranging = regs[0][0x01] == 0xE8;
        if (ranging) {
            measurements++;
            assert(regs[1][0x91] == 0xA7); // Restored before each measurement.
            assert(regs[0][0x0A] == 4); // Data-ready interrupt configured.
            assert(regs[0][0xB0] == 0 && regs[0][0xB1] == 0xF0 && regs[0][0xB2] == 1);
        }
    }
    if (!page && reg == 0x0B && ranging && fault == CLEAR_NACK) return ESP_FAIL;
    memcpy(regs[page] + reg, data, n);
    return ESP_OK;
}

int i2c_bus_read_bytes(i2c_bus_device_handle_t dev, uint8_t reg, size_t n, uint8_t *data)
{
    assert(locked && dev == (void *)3 && reg + n <= 256);
    if (fault == NACK) return ESP_FAIL;
    memcpy(data, regs[page] + reg, n);
    if (!page && reg == 0xC0) data[0] = fault == WRONG_MODEL ? 0 : 0xEE;
    if (page == 7 && reg == 0x83) data[0] = fault == SPAD_TIMEOUT ? 0 : 1;
    if (page == 7 && reg == 0x92) data[0] = 0x85; // Five aperture SPADs.
    if (!page && reg == 0x00 && ranging) data[0] = fault == START_TIMEOUT ? 1 : 0;
    if (!page && reg == 0x13) {
        data[0] = ((ranging && fault == RANGE_TIMEOUT) || (!ranging && fault == CAL_TIMEOUT)) ? 0 : 7;
    }
    if (!page && reg == 0x14) {
        assert(ranging && n == 12);
        if (fault == RESULT_NACK) return ESP_FAIL;
        uint16_t mm = fault == OUT_OF_RANGE ? 8190 : target_mm;
        data[0] = (fault == BAD_STATUS ? 4 : 11) << 3;
        data[10] = mm >> 8; data[11] = mm & 255;
    }
    return ESP_OK;
}

static void expect(Fault mode, esp_err_t expected, bool reinitialize = false)
{
    fault = mode;
    if (reinitialize) s_initialized = false;
    uint16_t mm = 12345;
    int before = releases;
    int64_t start = now_ms;
    assert(distance_sensor_read(&mm) == expected);
    assert(!locked && releases == before + 1 && acquires == releases);
    assert(mm == (expected == ESP_OK ? target_mm : 0));
    assert(now_ms - start < 1500);
}

int main()
{
    assert(distance_sensor_read(nullptr) == ESP_ERR_INVALID_ARG);
    busy = true;
    uint16_t mm = 99;
    assert(distance_sensor_read(&mm) == ESP_ERR_INVALID_STATE && mm == 0);
    assert(!locked && !acquires && !devices);
    busy = false;
    allocation_fail = true;
    expect(NONE, ESP_ERR_NO_MEM);
    allocation_fail = false;
    expect(WRONG_MODEL, ESP_ERR_NOT_FOUND);
    expect(NACK, ESP_FAIL);
    expect(SPAD_TIMEOUT, ESP_ERR_TIMEOUT);
    expect(CAL_TIMEOUT, ESP_ERR_TIMEOUT);
    expect(NONE, ESP_OK);
    int before = resets;
    for (uint16_t distance : {500, 1000, 1500}) {
        target_mm = distance;
        expect(NONE, ESP_OK);
    }
    assert(resets == before); // Initialization is cached, measurements are fresh.
    expect(START_TIMEOUT, ESP_ERR_TIMEOUT);
    expect(NONE, ESP_OK);
    expect(RANGE_TIMEOUT, ESP_ERR_TIMEOUT);
    expect(NONE, ESP_OK);
    expect(RESULT_NACK, ESP_FAIL);
    expect(NONE, ESP_OK);
    expect(CLEAR_NACK, ESP_FAIL);
    expect(NONE, ESP_OK);
    expect(BAD_STATUS, ESP_ERR_INVALID_RESPONSE);
    expect(OUT_OF_RANGE, ESP_ERR_INVALID_RESPONSE);
    target_mm = 0;
    expect(NONE, ESP_ERR_INVALID_RESPONSE);
    target_mm = 1000;
    expect(NONE, ESP_OK);
    assert(devices == 2); // Failed allocation retried; successful handle reused.
    assert(measurements > 10);

    assert(!distance_sensor_console_command("unrelated"));
    task_fail = true;
    assert(distance_sensor_console_command("distance_read"));
    assert(!s_console_busy.load());
    task_fail = false;
    assert(distance_sensor_console_command("distance_read"));
    auto first = task;
    assert(distance_sensor_console_command("distance_read") && task == first);
    fault = NONE;
    task(nullptr);
    assert(!s_console_busy.load() && deleted == 1);
    fault = NACK;
    assert(distance_sensor_console_command("distance_read"));
    task(nullptr);
    assert(!s_console_busy.load() && deleted == 2 && !locked);
    puts("PASS distance: fresh mm, calibration, NACK, timeout, invalid range, recovery and console");
}
