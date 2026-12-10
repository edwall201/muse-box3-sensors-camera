/* SPDX-License-Identifier: Apache-2.0 */
#include <assert.h>
#include <math.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "cJSON.h"
#include "dht_cached.inc"

#define SEC(n) ((n) * 1000000LL)
static void check_missing(const dht_sample_t *sample, int64_t now)
{
    cJSON *result = dht_readings_result(sample, now);
    assert(cJSON_IsFalse(cJSON_GetObjectItem(result, "ok")));
    cJSON *error = cJSON_GetObjectItem(result, "error");
    assert(!strcmp(cJSON_GetObjectItem(error, "code")->valuestring, "no_readings"));
    assert(!cJSON_GetObjectItem(result, "payload"));
    cJSON_Delete(result);
}

int main(void)
{
    dht_sample_t sample = {0};
    check_missing(&sample, SEC(5));
    sample = (dht_sample_t){true, 23.46f, 56.04f, SEC(7)};
    cJSON *result = dht_readings_result(&sample, SEC(10));
    assert(cJSON_IsTrue(cJSON_GetObjectItem(result, "ok")));
    cJSON *payload = cJSON_GetObjectItem(result, "payload");
    cJSON *t = cJSON_GetObjectItem(payload, "temperature");
    cJSON *h = cJSON_GetObjectItem(payload, "humidity");
    assert(fabs(cJSON_GetObjectItem(t, "value")->valuedouble - 23.5) < 0.001);
    assert(fabs(cJSON_GetObjectItem(h, "value")->valuedouble - 56.0) < 0.001);
    assert(!strcmp(cJSON_GetObjectItem(t, "unit")->valuestring, "celsius"));
    assert(!strcmp(cJSON_GetObjectItem(h, "unit")->valuestring, "percent_rh"));
    assert(cJSON_GetObjectItem(t, "age_s")->valueint == 3);
    cJSON_Delete(result);

    /* Unplugged sensor: cached samples expire, including after previous success. */
    result = dht_readings_result(&sample, SEC(37));
    assert(cJSON_IsTrue(cJSON_GetObjectItem(result, "ok")));
    cJSON_Delete(result);
    check_missing(&sample, SEC(37) + 1);
    check_missing(&sample, SEC(6));

    /* Real zero readings are valid; corrupt/non-finite readings are not. */
    sample = (dht_sample_t){true, 0, 0, SEC(40)};
    result = dht_readings_result(&sample, SEC(41));
    assert(cJSON_IsTrue(cJSON_GetObjectItem(result, "ok")));
    cJSON_Delete(result);
    assert(!dht_sample_valid(NAN, 50));
    assert(!dht_sample_valid(25, INFINITY));
    assert(!dht_sample_valid(25, -1));
    assert(!dht_sample_valid(25, 101));
    sample.humidity = NAN;
    check_missing(&sample, SEC(41));
    puts("PASS DHT sensor: missing, readings/units/age, expiry, future timestamps, zero and invalid data");
    return 0;
}
