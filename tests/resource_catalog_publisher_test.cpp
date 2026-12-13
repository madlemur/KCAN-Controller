/*
 * Host tests for the CAN resource catalog publisher.
 * SPDX-License-Identifier: GPL-3.0-only
 */
#include "app/resource_catalog_publisher.h"

#include "can_controller.h"

#include <cassert>
#include <cstdint>
#include <string>
#include <vector>

namespace {

class FakeClock final : public krpc::Clock {
public:
    /// Returns the simulated millisecond counter.
    std::uint32_t now_ms() const override { return now; }
    /// Advances the simulated clock by the requested duration.
    void sleep_ms(std::uint32_t duration_ms) override {
        now += duration_ms;
    }
    std::uint32_t now = 0;
};

std::vector<kcan::ResourceCatalogBegin> catalog_begins;
std::vector<kcan::ResourceNameFragment> name_fragments;
std::vector<kcan::ResourceValue> resource_values;
std::uint32_t begin_failures = 0;
std::uint32_t name_failures = 0;
std::uint32_t value_failures = 0;
std::uint32_t begin_attempts = 0;
std::uint32_t name_attempts = 0;
std::uint32_t value_attempts = 0;

/// Clears captured frames, attempt counts, and configured failure counts.
void reset_capture() {
    catalog_begins.clear();
    name_fragments.clear();
    resource_values.clear();
    begin_failures = 0;
    name_failures = 0;
    value_failures = 0;
    begin_attempts = 0;
    name_attempts = 0;
    value_attempts = 0;
}

}  // namespace

/// Records a catalog header after the configured number of failed attempts.
bool can_publish_resource_catalog(
    const kcan::ResourceCatalogBegin& catalog) {
    ++begin_attempts;
    if (begin_attempts <= begin_failures) return false;
    catalog_begins.push_back(catalog);
    return true;
}

/// Records a name fragment after the configured number of failed attempts.
bool can_publish_resource_name(
    const kcan::ResourceNameFragment& fragment) {
    ++name_attempts;
    if (name_attempts <= name_failures) return false;
    name_fragments.push_back(fragment);
    return true;
}

/// Records a resource value after the configured number of failed attempts.
bool can_publish_resource_value(const kcan::ResourceValue& value) {
    ++value_attempts;
    if (value_attempts <= value_failures) return false;
    resource_values.push_back(value);
    return true;
}

/// Checks catalog framing, input validation, snapshot filtering, and queue retries.
int main() {
    reset_capture();
    FakeClock clock;
    kcan::app::ResourceCatalogPublisher publisher(clock);
    begin_failures = 2;
    name_failures = 1;

    assert(publisher.publish({"Fuel", "Ox"}, 7));
    assert(begin_attempts == 3);
    assert(name_attempts == 4);
    assert(clock.now == 3);
    assert(catalog_begins.size() == 1);
    assert(catalog_begins[0].generation == 7);
    assert(catalog_begins[0].resource_count == 2);
    assert(name_fragments.size() == 3);
    assert(name_fragments[0].resource_id == 1);
    assert(name_fragments[0].total_length == 4);
    assert(name_fragments[0].offset == 0);
    assert(name_fragments[0].length == 3);
    assert(name_fragments[1].offset == 3);
    assert(name_fragments[1].length == 1);
    assert(name_fragments[2].resource_id == 2);

    reset_capture();
    assert(!publisher.publish({""}, 8));
    assert(begin_attempts == 0);
    assert(!publisher.publish({std::string(256, 'x')}, 8));
    assert(begin_attempts == 0);

    reset_capture();
    kcan::ResourceCatalog catalog;
    assert(publisher.publish_snapshot(catalog));
    assert(catalog_begins.size() == 1);
    assert(catalog_begins[0].resource_count == 0);
    assert(name_fragments.empty());
    assert(resource_values.empty());

    reset_capture();
    catalog.generation = 9;
    catalog.set_names({"Fuel", "Ox"});
    catalog.readings[0] = {12.5f, 20.0f, true, true};
    catalog.readings[1] = {0.0f, 30.0f, false, true};
    assert(publisher.publish_snapshot(catalog));
    assert(catalog_begins.size() == 1);
    assert(catalog_begins[0].generation == 9);
    assert(catalog_begins[0].resource_count == 2);
    assert(name_fragments.size() == 3);
    assert(resource_values.size() == 1);
    assert(resource_values[0].resource_id == 1);
    assert(resource_values[0].amount == 12.5f);
    assert(resource_values[0].capacity == 20.0f);

    reset_capture();
    clock.now = 0;
    value_failures = 1000;
    assert(!publisher.publish_snapshot(catalog));
    assert(catalog_begins.size() == 1);
    assert(name_fragments.size() == 3);
    assert(value_attempts == 101);
    assert(resource_values.empty());
    assert(clock.now == 100);

    reset_capture();
    clock.now = 0;
    begin_failures = 1000;
    assert(!publisher.publish({"Fuel"}, 10));
    assert(clock.now == 100);
    assert(name_attempts == 0);
    assert(value_attempts == 0);
}
