/*
 * KCAN Controller queued CAN transmit encoding.
 * SPDX-License-Identifier: GPL-3.0-only
 */
#pragma once

#include "kcan/protocol.h"

#include <cstdint>

namespace kcan {

enum class QueuedTxType : std::uint8_t {
    SceneChange,
    ResourceCatalog,
    ResourceName,
    ResourceValue,
};

struct QueuedTx {
    QueuedTxType type;
    union Payload {
        Scene scene;
        ResourceCatalogBegin resource_catalog;
        ResourceNameFragment resource_name;
        ResourceValue resource_value;
    } payload;

    /// Creates a queued scene announcement.
    static QueuedTx scene_change(Scene scene);
    /// Creates a queued resource catalog header.
    static QueuedTx resource_catalog(
        const ResourceCatalogBegin& catalog);
    /// Creates a queued resource name fragment.
    static QueuedTx resource_name(
        const ResourceNameFragment& fragment);
    /// Creates a queued resource reading.
    static QueuedTx resource_value(
        const ResourceValue& value);
};

/// Encodes the queued payload by type; returns false for invalid or unknown data.
bool encode_queued_tx(const QueuedTx& queued, Frame& frame);

}  // namespace kcan
