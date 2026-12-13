/*
 * Tests for the SnapshotRequest and SceneStatus frames.
 * Author: Kenneth Cummins
 * SPDX-License-Identifier: GPL-3.0-only
 */
#include "kcan/protocol.h"
#include "can/can_event_hub.h"
#include "can/snapshot_schedule.h"
#include "navball_module.h"

#include <cassert>
#include <cstdint>
#include <limits>

namespace {

/// Checks encoding and decoding of all supported snapshot groups.
void test_snapshot_request_round_trip() {
    const kcan::SnapshotGroup groups[] = {
        kcan::SnapshotGroup::Navball,
        kcan::SnapshotGroup::Flight,   kcan::SnapshotGroup::Maneuver,
        kcan::SnapshotGroup::Resources,
    };
    for (const kcan::SnapshotGroup group : groups) {
        kcan::Frame frame{};
        assert(kcan::encode_snapshot_request({group}, frame));
        assert(frame.length == 0);
        assert(frame.id == ((16UL << 24) | (11UL << 16) |
                            static_cast<std::uint16_t>(group)));

        kcan::Frame again{};
        assert(kcan::encode_snapshot_request({group}, again));
        assert(again.id == frame.id && again.length == frame.length);

        kcan::SnapshotRequest decoded{};
        assert(kcan::decode_snapshot_request(frame, decoded));
        assert(decoded.group == group);
    }
}

/// Checks invalid groups, payloads, and unrelated frames are rejected.
void test_snapshot_request_rejects_invalid() {
    kcan::Frame frame{};
    assert(!kcan::encode_snapshot_request(
        {static_cast<kcan::SnapshotGroup>(0)}, frame));
    assert(!kcan::encode_snapshot_request(
        {static_cast<kcan::SnapshotGroup>(1)}, frame));
    assert(!kcan::encode_snapshot_request(
        {static_cast<kcan::SnapshotGroup>(6)}, frame));
    assert(!kcan::encode_snapshot_request(
        {static_cast<kcan::SnapshotGroup>(0xFFFF)}, frame));

    assert(kcan::encode_snapshot_request({kcan::SnapshotGroup::Flight}, frame));
    kcan::SnapshotRequest decoded{};

    kcan::Frame with_payload = frame;
    with_payload.length = 1;
    assert(!kcan::decode_snapshot_request(with_payload, decoded));

    kcan::Frame bad_group = frame;
    bad_group.id = (16UL << 24) | (11UL << 16) | 0;
    assert(!kcan::decode_snapshot_request(bad_group, decoded));
    bad_group.id = (16UL << 24) | (11UL << 16) | 6;
    assert(!kcan::decode_snapshot_request(bad_group, decoded));

    kcan::Frame scene{};
    assert(kcan::encode_scene_status({kcan::Scene::Flight}, scene));
    assert(!kcan::decode_snapshot_request(scene, decoded));
}

/// Checks the identifier decoder's message-type boundaries.
void test_type_range() {
    kcan::Identifier identifier{};
    assert(kcan::decode_identifier((16UL << 24) | (11UL << 16) | 1, identifier));
    assert(identifier.type == kcan::MessageType::SnapshotRequest);
    assert(!kcan::decode_identifier((16UL << 24) | (12UL << 16) | 1, identifier));
    assert(!kcan::decode_identifier((16UL << 24) | (0UL << 16) | 1, identifier));
}

/// Checks scene-status round trips and rejects invalid or unrelated frames.
void test_scene_status() {
    for (unsigned scene = 0; scene <= 10; ++scene) {
        const kcan::SceneStatus status = {
            scene == 10 ? kcan::Scene::Unknown : static_cast<kcan::Scene>(scene)};
        kcan::Frame frame{};
        assert(kcan::encode_scene_status(status, frame));
        assert(frame.length == 1 &&
               frame.data[0] == static_cast<std::uint8_t>(status.scene));
        assert(frame.id == ((8UL << 24) | (1UL << 16) | 0x0200));

        kcan::SceneStatus decoded{};
        assert(kcan::decode_scene_status(frame, decoded));
        assert(decoded.scene == status.scene);
    }

    kcan::Frame frame{};
    assert(kcan::encode_scene_status({kcan::Scene::Flight}, frame));
    kcan::SceneStatus decoded{};

    kcan::Frame reserved = frame;
    reserved.data[0] = 0x0A;
    assert(!kcan::decode_scene_status(reserved, decoded));
    kcan::Frame empty = frame;
    empty.length = 0;
    assert(!kcan::decode_scene_status(empty, decoded));
    kcan::Frame longer = frame;
    longer.length = 2;
    assert(!kcan::decode_scene_status(longer, decoded));

    // Not confused with the navball status frame, which is also Telemetry.
    kcan::Frame navball{};
    assert(kcan::encode_navball_status({true, false, true}, navball));
    assert(!kcan::decode_scene_status(navball, decoded));
    kcan::NavballStatus navball_status{};
    assert(!kcan::decode_navball_status(frame, navball_status));
}

/// Checks the navball accepts scene status but not snapshot-request identifiers.
void test_navball_scene_status_filter() {
    kcan::Frame frame{};
    kcan::Identifier identifier{};

    assert(kcan::encode_snapshot_request({kcan::SnapshotGroup::Navball}, frame));
    assert(kcan::decode_identifier(frame.id, identifier));
    assert(!kcan::modules::NavballModule::uses_identifier(identifier));

    assert(kcan::encode_scene_status({kcan::Scene::Flight}, frame));
    assert(kcan::decode_identifier(frame.id, identifier));
    assert(kcan::modules::NavballModule::uses_identifier(identifier));
}

/// Checks repeated resource snapshot flags coalesce into one consumed request.
void test_resource_snapshot_requests_are_coalesced() {
    kcan::CanEventHub event_hub;
    assert(!event_hub.receive_resource_snapshot_request());
    event_hub.request_resource_snapshot();
    event_hub.request_resource_snapshot();
    assert(event_hub.receive_resource_snapshot_request());
    assert(!event_hub.receive_resource_snapshot_request());
}

/// Checks scene snapshots are unavailable until a scene is set and after reset.
void test_scene_snapshot_requires_a_known_scene() {
    kcan::CanEventHub event_hub;
    kcan::Scene scene = kcan::Scene::Flight;
    assert(!event_hub.scene(scene));
    assert(scene == kcan::Scene::Flight);

    event_hub.set_scene(kcan::Scene::SpaceCenter);
    assert(event_hub.scene(scene));
    assert(scene == kcan::Scene::SpaceCenter);
    event_hub.set_scene(kcan::Scene::Flight);
    assert(event_hub.scene(scene));
    assert(scene == kcan::Scene::Flight);

    event_hub.clear_scene_state();
    assert(!event_hub.scene(scene));
}

/// Checks request validation, coalescing, settling, and the reply gap.
void test_snapshot_schedule() {
    using kcan::SnapshotGroup;
    using kcan::SnapshotSchedule;
    SnapshotSchedule schedule;
    assert(!schedule.request(static_cast<SnapshotGroup>(0), 0));
    assert(!schedule.request(static_cast<SnapshotGroup>(6), 0));
    assert(!SnapshotSchedule::includes(0xFFFFFFFFU, static_cast<SnapshotGroup>(0)));
    assert(schedule.take_due(200) == 0);

    assert(schedule.request(SnapshotGroup::Flight, 200));
    assert(schedule.request(SnapshotGroup::Flight, 210));
    assert(schedule.request(SnapshotGroup::Navball, 220));
    assert(schedule.take_due(249) == 0);
    assert(schedule.take_due(250) == 0);
    assert(schedule.take_due(269) == 0);
    assert(!schedule.request(static_cast<SnapshotGroup>(6), 269));
    const std::uint32_t first = schedule.take_due(270);
    assert(first == 0x06U);
    assert(SnapshotSchedule::includes(first, SnapshotGroup::Flight));
    assert(SnapshotSchedule::includes(first, SnapshotGroup::Navball));
    assert(!SnapshotSchedule::includes(first, SnapshotGroup::Resources));
    assert(schedule.take_due(270) == 0);

    assert(schedule.request(SnapshotGroup::Maneuver, 280));
    assert(schedule.request(SnapshotGroup::Resources, 300));
    assert(schedule.take_due(519) == 0);
    const std::uint32_t second = schedule.take_due(520);
    assert(second == 0x18U);
    assert(SnapshotSchedule::includes(second, SnapshotGroup::Maneuver));
    assert(SnapshotSchedule::includes(second, SnapshotGroup::Resources));
    assert(!SnapshotSchedule::includes(second, SnapshotGroup::Flight));
}

/// Checks periodic resource rebroadcast and scheduling across clock wraparound.
void test_snapshot_rebroadcast_and_wraparound() {
    using kcan::SnapshotGroup;
    using kcan::SnapshotSchedule;
    SnapshotSchedule schedule;
    schedule.queue_rebroadcast(29979);
    assert(schedule.take_due(29979) == 0);
    assert(schedule.request(SnapshotGroup::Navball, 29980));
    schedule.queue_rebroadcast(29999);
    assert(schedule.take_due(29999) == 0);
    schedule.queue_rebroadcast(30000);
    assert(schedule.take_due(30029) == 0);
    const std::uint32_t first = schedule.take_due(30030);
    assert(first == 0x12U);
    assert(SnapshotSchedule::includes(first, SnapshotGroup::Resources));
    assert(SnapshotSchedule::includes(first, SnapshotGroup::Navball));
    schedule.queue_rebroadcast(59999);
    assert(schedule.take_due(59999) == 0);
    schedule.queue_rebroadcast(60000);
    const std::uint32_t second = schedule.take_due(60000);
    assert(second == 0x10U);
    assert(SnapshotSchedule::includes(second, SnapshotGroup::Resources));
    assert(!SnapshotSchedule::includes(second, SnapshotGroup::Navball));

    SnapshotSchedule wrap;
    const std::uint32_t max = std::numeric_limits<std::uint32_t>::max();
    assert(wrap.request(SnapshotGroup::Flight, max - 1000));
    assert(SnapshotSchedule::includes(wrap.take_due(max - 950), SnapshotGroup::Flight));
    assert(wrap.request(SnapshotGroup::Maneuver, max - 20));
    assert(wrap.take_due(28) == 0);
    assert(SnapshotSchedule::includes(wrap.take_due(29), SnapshotGroup::Maneuver));
}

}  // namespace

/// Runs snapshot, scene-status, and scheduler checks.
int main() {
    test_snapshot_request_round_trip();
    test_snapshot_request_rejects_invalid();
    test_type_range();
    test_scene_status();
    test_navball_scene_status_filter();
    test_resource_snapshot_requests_are_coalesced();
    test_scene_snapshot_requires_a_known_scene();
    test_snapshot_schedule();
    test_snapshot_rebroadcast_and_wraparound();
    return 0;
}
