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
    std::uint32_t now_ms() const override { return now; }
    void sleep_ms(std::uint32_t duration_ms) override {
        now += duration_ms;
    }
    std::uint32_t now = 0;
};

std::vector<kcan::ResourceCatalogBegin> catalog_begins;
std::vector<kcan::ResourceNameFragment> name_fragments;
std::uint32_t begin_failures = 0;
std::uint32_t name_failures = 0;
std::uint32_t begin_attempts = 0;
std::uint32_t name_attempts = 0;

void reset_capture() {
    catalog_begins.clear();
    name_fragments.clear();
    begin_failures = 0;
    name_failures = 0;
    begin_attempts = 0;
    name_attempts = 0;
}

}  // namespace

bool can_publish_resource_catalog(
    const kcan::ResourceCatalogBegin& catalog) {
    ++begin_attempts;
    if (begin_attempts <= begin_failures) return false;
    catalog_begins.push_back(catalog);
    return true;
}

bool can_publish_resource_name(
    const kcan::ResourceNameFragment& fragment) {
    ++name_attempts;
    if (name_attempts <= name_failures) return false;
    name_fragments.push_back(fragment);
    return true;
}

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
}
