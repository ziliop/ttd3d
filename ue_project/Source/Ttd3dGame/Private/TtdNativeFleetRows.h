#pragma once

#include "ttd3d_bridge_protocol.h"

namespace TtdNativeFleetRows
{
    // Aircraft components have their own vehicle IDs, but only primary vehicles
    // receive detail records from the bridge. Train parts remain selectable.
    inline bool Include(const Ttd3dBridge::VehicleRecord& Vehicle, const Ttd3dBridge::VehicleDetailRecord* Detail)
    {
        return Vehicle.vehicle_type != 3 || (Detail != nullptr && Detail->id == Vehicle.id);
    }
}
