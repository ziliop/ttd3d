/* This file is part of OpenTTD and is licensed under GNU GPL version 2. */
#ifndef TTD3D_VEHICLE_SERVICE_REQUEST_H
#define TTD3D_VEHICLE_SERVICE_REQUEST_H

#include <cstdint>

namespace TTD3DBridge {

/** The service dropdown submits the existing value in the destination units. */
constexpr bool IsVehicleServiceModeSwitch(uint16_t requested, bool custom, bool percent,
		uint16_t current, bool current_custom, bool current_percent) noexcept
{
	return custom && requested == current && (!current_custom || percent != current_percent);
}

struct PendingNetworkVehicleService {
	int32_t sequence = 0;
	uint32_t epoch = 0;
	uint32_t generation = 0;
	uint32_t vehicle_id = UINT32_MAX;
	uint8_t company = UINT8_MAX;
	uint16_t interval = 0;
	bool custom = false;
	bool percent = false;

	constexpr bool MatchesCommand(uint32_t bridge_summary, uint32_t reply_summary, uint32_t reply_vehicle,
			uint8_t reply_company, uint16_t reply_interval, bool reply_custom, bool reply_percent) const noexcept
	{
		return this->sequence != 0 && reply_summary == bridge_summary && reply_vehicle == this->vehicle_id &&
			reply_company == this->company && reply_interval == this->interval && reply_custom == this->custom &&
			reply_percent == this->percent;
	}

	constexpr bool MatchesContext(int32_t request_sequence, uint32_t server_epoch, uint32_t map_generation) const noexcept
	{
		return this->sequence == request_sequence && this->epoch == server_epoch && this->generation == map_generation;
	}
};

} // namespace TTD3DBridge

#endif
