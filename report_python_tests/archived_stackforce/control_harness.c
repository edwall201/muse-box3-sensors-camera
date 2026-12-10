/* SPDX-License-Identifier: Apache-2.0 */
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include "stackforce_control.h"

static bool near(float a, float b) { return fabsf(a - b) < 0.001f; }
int main(void)
{
    stackforce_geometry_t geometry = {35.0f, 1, 1};
    assert(stackforce_geometry_valid(geometry));
    assert(stackforce_switch_position(175) == 200);
    assert(stackforce_switch_position(1020) == 1000);
    assert(stackforce_switch_position(1770) == 1800);
    assert(stackforce_switch_position(0) == -1);
    bool armed = true;
    stackforce_control_input_t in = {.now_ms = 1000, .rc_ms = 1000, .rc_valid = true,
        .hardware_allowed = true, .auto_available = true, .steering = 1000, .throttle = 1000,
        .enable_switch = 200, .mode_switch = 1000};
    stackforce_control_output_t out = stackforce_control_gate(&armed, &in);
    assert(armed && out.automatic && out.motor_enabled && out.servo_enabled);
    robot_receiver_state_t receiver = {0};
    robot_packet_t packet = {.session = 1, .sequence = 1, .command = ROBOT_STOP,
        .flags = 7, .score = 90, .distance_mm = 1500, .target_mm = 1000};
    uint8_t wire[ROBOT_PACKET_SIZE];
    robot_packet_encode(&packet, wire);
    assert(robot_receiver_accept(&receiver, wire, sizeof(wire), 1000));
    packet.sequence++; packet.command = ROBOT_FOLLOW;
    robot_packet_encode(&packet, wire);
    assert(robot_receiver_accept(&receiver, wire, sizeof(wire), 1000));
    robot_motion_t request = robot_receiver_motion(&receiver, 1000, out.automatic, false);
    stackforce_control_motion(&out, request, geometry, 15, 120);
    assert(near(out.forward, 150.0f * 2 / 35) && near(out.turn, 0));
    request.yaw_mrad_s = 400;
    stackforce_control_motion(&out, request, geometry, 15, 120);
    assert(near(out.turn, 22.918312f));
    geometry.forward_sign = geometry.yaw_sign = -1;
    stackforce_control_motion(&out, request, geometry, 15, 120);
    assert(out.forward < 0 && out.turn < 0);
    geometry.forward_sign = geometry.yaw_sign = 1;
    stackforce_control_motion(&out, request, geometry, 2, 10);
    assert(near(out.forward, 2) && near(out.turn, 10));

    // ESP-NOW loss with fresh SBUS zeros the request, retaining balancing.
    in.now_ms = in.rc_ms = 1400;
    out = stackforce_control_gate(&armed, &in);
    request = robot_receiver_motion(&receiver, 1400, out.automatic, true);
    stackforce_control_motion(&out, request, geometry, 15, 120);
    assert(out.motor_enabled && out.servo_enabled && !out.forward && !out.turn);

    // Reaching the target distance stops travel without disabling balance.
    packet.sequence++; packet.distance_mm = 1000;
    robot_packet_encode(&packet, wire);
    assert(robot_receiver_accept(&receiver, wire, sizeof(wire), 1400));
    out = stackforce_control_gate(&armed, &in);
    request = robot_receiver_motion(&receiver, 1400, out.automatic, true);
    stackforce_control_motion(&out, request, geometry, 15, 120);
    assert(out.motor_enabled && !out.forward);

    // Driving sticks take priority and latch autonomous mode off.
    in.steering = 1300; in.manual_forward = 5; in.manual_turn = 7;
    out = stackforce_control_gate(&armed, &in);
    assert(!armed && !out.automatic && out.forward == 5 && out.turn == 7);
    stackforce_control_motion(&out, request, geometry, 15, 120);
    assert(out.forward == 5 && out.turn == 7);
    in.steering = 1000;
    out = stackforce_control_gate(&armed, &in);
    assert(!out.automatic); // Centering the stick does not re-arm.

    in.enable_switch = 1000; armed = true;
    out = stackforce_control_gate(&armed, &in);
    assert(!armed && !out.motor_enabled && out.servo_enabled && out.forward == 5 && out.turn == 7);
    in.enable_switch = 1800;
    out = stackforce_control_gate(&armed, &in);
    assert(!out.motor_enabled && !out.servo_enabled);
    in.enable_switch = 200; in.mode_switch = 200; armed = true;
    out = stackforce_control_gate(&armed, &in);
    assert(!armed && out.motor_enabled && !out.automatic);
    // Vendor fixed-height mode zeros forward before the adapter but keeps yaw.
    in.mode_switch = 1800; in.manual_forward = 0; armed = true;
    out = stackforce_control_gate(&armed, &in);
    assert(!armed && !out.forward && out.turn == 7);
    // Every manual switch combination retains the vendor's chassis requests.
    const int switches[] = {200, 1000, 1800};
    for (int enable = 0; enable < 3; enable++) {
        for (int mode = 0; mode < 3; mode++) {
            in.enable_switch = switches[enable]; in.mode_switch = switches[mode];
            in.manual_forward = mode == 2 ? 0 : -3.25f;
            in.manual_turn = -11.5f;
            in.auto_available = false; armed = false;
            out = stackforce_control_gate(&armed, &in);
            assert(!out.automatic && !armed);
            assert(out.forward == in.manual_forward && out.turn == in.manual_turn);
            assert(out.motor_enabled == (enable == 0));
            assert(out.servo_enabled == (enable != 2));
        }
    }
    in.enable_switch = 200; in.auto_available = true;
    in.mode_switch = 1000; armed = true; in.now_ms += 249;
    out = stackforce_control_gate(&armed, &in);
    assert(armed && out.motor_enabled); // Brief RC frame loss retains balance.
    in.now_ms++;
    out = stackforce_control_gate(&armed, &in);
    assert(!armed && !out.motor_enabled && !out.servo_enabled);
    in.rc_ms = in.now_ms; armed = true; in.rc_valid = false;
    out = stackforce_control_gate(&armed, &in);
    assert(!armed && !out.motor_enabled);
    in.rc_valid = true; in.hardware_allowed = false; armed = true;
    out = stackforce_control_gate(&armed, &in);
    assert(!armed && !out.motor_enabled && !out.servo_enabled);
    in.hardware_allowed = true; in.auto_available = false; armed = true;
    out = stackforce_control_gate(&armed, &in);
    assert(!armed && !out.automatic);

    out.automatic = true;
    request.forward_mm_s = 150; request.yaw_mrad_s = 0;
    geometry.wheel_radius_mm = 0;
    stackforce_control_motion(&out, request, geometry, 15, 120);
    assert(!out.forward && !out.turn);
    geometry.wheel_radius_mm = NAN;
    assert(!stackforce_geometry_valid(geometry));
    geometry.wheel_radius_mm = 35;
    request.forward_mm_s = -1;
    stackforce_control_motion(&out, request, geometry, 15, 120);
    assert(!out.forward && !out.turn);
    puts("PASS StackForce integration: velocity units, native limits, radio timeout, RC failsafe and manual priority");
}
