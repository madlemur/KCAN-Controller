/*
 * KCAN Controller queued CAN transmit encoding implementation.
 * SPDX-License-Identifier: GPL-3.0-only
 */
#include "can/can_tx.h"

namespace kcan {

QueuedTx QueuedTx::scene_change(Scene scene) {
    QueuedTx queued = {};
    queued.type = QueuedTxType::SceneChange;
    queued.payload.scene = scene;
    return queued;
}

QueuedTx QueuedTx::resource_catalog(
    const ResourceCatalogBegin& catalog) {
    QueuedTx queued = {};
    queued.type = QueuedTxType::ResourceCatalog;
    queued.payload.resource_catalog = catalog;
    return queued;
}

QueuedTx QueuedTx::resource_name(
    const ResourceNameFragment& fragment) {
    QueuedTx queued = {};
    queued.type = QueuedTxType::ResourceName;
    queued.payload.resource_name = fragment;
    return queued;
}

QueuedTx QueuedTx::resource_value(
    const ResourceValue& value) {
    QueuedTx queued = {};
    queued.type = QueuedTxType::ResourceValue;
    queued.payload.resource_value = value;
    return queued;
}

bool encode_queued_tx(const QueuedTx& queued, Frame& frame) {
    switch (queued.type) {
        case QueuedTxType::SceneChange:
            return encode_scene_status(
                {queued.payload.scene}, frame);
        case QueuedTxType::ResourceCatalog:
            return encode_resource_catalog_begin(
                queued.payload.resource_catalog, frame);
        case QueuedTxType::ResourceName:
            return encode_resource_name_fragment(
                queued.payload.resource_name, frame);
        case QueuedTxType::ResourceValue:
            return encode_resource_value(
                queued.payload.resource_value, frame);
    }
    return false;
}

}  // namespace kcan
