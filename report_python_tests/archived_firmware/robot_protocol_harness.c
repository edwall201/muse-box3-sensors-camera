/* SPDX-License-Identifier: Apache-2.0 */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "robot_protocol.c"
#include "robot_tracking.c"

static robot_packet_t packet(void)
{
    robot_packet_t p = {.session = 0x12345678, .sequence = 1, .camera_age_ms = 100,
        .range_age_ms = 50, .distance_mm = 1500, .target_mm = 1000,
        .bearing_mrad = 0, .command = ROBOT_FOLLOW, .flags = 7, .score = 85};
    return p;
}
static void tracking(const char *json, bool found, int expected_bearing, int expected_score)
{
    cJSON *data = cJSON_Parse(json);
    assert(data);
    int16_t bearing = 999;
    uint8_t score = 255;
    assert(robot_tracking_target(data, &bearing, &score) == found);
    assert(bearing == expected_bearing && score == expected_score);
    cJSON_Delete(data);
}
int main(void)
{
    assert(crc16((const uint8_t *)"123456789", 9) == 0x29B1); // CCITT-FALSE check vector.
    robot_packet_t p = packet(), decoded;
    uint8_t bytes[ROBOT_PACKET_SIZE];
    p.bearing_mrad = -236;
    robot_packet_encode(&p, bytes);
    assert(!memcmp(bytes, "B3R1", 4) && bytes[8] == 0x78 && bytes[11] == 0x12);
    assert(bytes[20] == 0x14 && bytes[21] == 0xFF);
    assert(robot_packet_decode(bytes, sizeof(bytes), &decoded));
    assert(decoded.bearing_mrad == -236 && decoded.distance_mm == 1500);
    assert(!robot_packet_decode(bytes, sizeof(bytes) - 1, &decoded));
    assert(!robot_packet_decode(NULL, 32, &decoded));
    for (size_t i = 0; i < sizeof(bytes); i++) {
        bytes[i] ^= 1;
        assert(!robot_packet_decode(bytes, sizeof(bytes), &decoded));
        bytes[i] ^= 1;
    }
    p.flags = 8; robot_packet_encode(&p, bytes);
    assert(!robot_packet_decode(bytes, sizeof(bytes), &decoded));
    p = packet(); p.target_mm = 0; robot_packet_encode(&p, bytes);
    assert(!robot_packet_decode(bytes, sizeof(bytes), &decoded));
    p = packet(); p.command = 2; robot_packet_encode(&p, bytes);
    assert(!robot_packet_decode(bytes, sizeof(bytes), &decoded));
    p = packet(); p.bearing_mrad = 473; robot_packet_encode(&p, bytes);
    assert(!robot_packet_decode(bytes, sizeof(bytes), &decoded));

    p = packet();
    robot_motion_t m = robot_follow_motion(&p, 0, false);
    assert(m.forward_mm_s == 150 && !m.yaw_mrad_s);
    p.distance_mm = 1000;
    assert(!robot_follow_motion(&p, 0, true).forward_mm_s);
    p.distance_mm = 1050;
    assert(!robot_follow_motion(&p, 0, false).forward_mm_s);
    assert(robot_follow_motion(&p, 0, true).forward_mm_s == 25);
    p.distance_mm = 499; p.bearing_mrad = 300;
    m = robot_follow_motion(&p, 0, true);
    assert(!m.forward_mm_s && !m.yaw_mrad_s);
    p = packet(); p.bearing_mrad = 300;
    m = robot_follow_motion(&p, 0, false);
    assert(!m.forward_mm_s && m.yaw_mrad_s == 400);
    p.bearing_mrad = -300;
    assert(robot_follow_motion(&p, 0, false).yaw_mrad_s == -400);
    p = packet(); p.flags &= ~ROBOT_PERSON;
    assert(!robot_follow_motion(&p, 0, false).forward_mm_s);
    p = packet(); p.command = ROBOT_STOP;
    assert(!robot_follow_motion(&p, 0, false).forward_mm_s);
    p = packet(); p.score = 59;
    assert(!robot_follow_motion(&p, 0, false).forward_mm_s);
    p = packet(); p.range_age_ms = 799;
    assert(robot_packet_fresh(&p, 0) && !robot_packet_fresh(&p, 1));
    p = packet(); p.camera_age_ms = 1499;
    assert(robot_packet_fresh(&p, 0) && !robot_packet_fresh(&p, 1));
    p = packet(); p.range_age_ms = UINT16_MAX;
    assert(!robot_packet_fresh(&p, UINT32_MAX));

    robot_receiver_state_t state = {0};
    p = packet(); robot_packet_encode(&p, bytes);
    assert(!robot_receiver_accept(&state, bytes, 32, 100)); // Session starts with STOP.
    p.command = ROBOT_STOP; robot_packet_encode(&p, bytes);
    assert(robot_receiver_accept(&state, bytes, 32, 100));
    p.command = ROBOT_FOLLOW; p.sequence++; robot_packet_encode(&p, bytes);
    assert(robot_receiver_accept(&state, bytes, 32, 200));
    assert(robot_receiver_motion(&state, 201, true, false).forward_mm_s == 150);
    assert(!robot_receiver_motion(&state, 201, false, false).forward_mm_s);
    assert(!robot_receiver_accept(&state, bytes, 32, 550)); // Replay doesn't refresh watchdog.
    assert(!robot_receiver_motion(&state, 600, true, true).forward_mm_s);
    p.sequence--; robot_packet_encode(&p, bytes);
    assert(!robot_receiver_accept(&state, bytes, 32, 601));
    bytes[0] ^= 1;
    assert(!robot_receiver_accept(&state, bytes, 32, 602) && !state.have_packet);
    p.sequence = 3; robot_packet_encode(&p, bytes);
    assert(robot_receiver_accept(&state, bytes, 32, 700));
    p.session++; robot_packet_encode(&p, bytes);
    assert(!robot_receiver_accept(&state, bytes, 32, 701));
    p.command = ROBOT_STOP; p.sequence = UINT32_MAX; robot_packet_encode(&p, bytes);
    assert(robot_receiver_accept(&state, bytes, 32, 702));
    p.sequence = 0; p.command = ROBOT_FOLLOW; robot_packet_encode(&p, bytes);
    assert(robot_receiver_accept(&state, bytes, 32, 703));
    assert(!robot_receiver_motion(&state, 702, true, true).forward_mm_s);

    tracking("{\"units\":\"fraction\",\"objects\":[{\"label\":\"Face\",\"score\":85,\"x\":0.25,\"w\":0.2}]}",true,236,85);
    tracking("{\"units\":\"pixels\",\"objects\":[{\"label\":\"person\",\"score\":90,\"x\":480,\"w\":100}]}",true,-236,90);
    tracking("{\"units\":\"fraction\",\"objects\":[{\"label\":\"cat\",\"score\":99,\"x\":0.2,\"w\":0.2}]}",false,0,0);
    tracking("{\"units\":\"fraction\",\"objects\":[{\"label\":\"cat\",\"score\":99,\"x\":0.2,\"w\":0.2},{\"label\":\"Face\",\"score\":60,\"x\":0.5,\"w\":0.1}]}",true,0,60);
    tracking("{\"units\":\"fraction\",\"objects\":[{\"label\":\"face\",\"score\":59,\"x\":0.2,\"w\":0.2}]}",false,0,0);
    tracking("{\"units\":\"fraction\",\"objects\":[{\"label\":\"face\",\"score\":90,\"x\":null,\"w\":0.2}]}",false,0,0);
    tracking("{\"objects\":[]}",false,0,0);
    puts("PASS robot protocol: wire/CRC, tracking labels, stop distance, stale data, replay and watchdog");
}
