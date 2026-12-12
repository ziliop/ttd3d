#pragma once

namespace ttd3d::presentation
{
inline constexpr int NativeHeightmapMinMapSizeBits = 6;
inline constexpr int NativeHeightmapMaxMapSizeBits = 12;
inline constexpr int NativeHeightmapMinPeak = 1;
inline constexpr int NativeHeightmapMaxPeak = 255;
inline constexpr int NativeHeightmapCounterClockwise = 0;
inline constexpr int NativeHeightmapClockwise = 1;

constexpr int ClampNativeHeightmapMapSizeBits(int value) noexcept
{
	return value < NativeHeightmapMinMapSizeBits ? NativeHeightmapMinMapSizeBits :
		value > NativeHeightmapMaxMapSizeBits ? NativeHeightmapMaxMapSizeBits : value;
}

constexpr int ClampNativeHeightmapPeak(int value) noexcept
{
	return value < NativeHeightmapMinPeak ? NativeHeightmapMinPeak :
		value > NativeHeightmapMaxPeak ? NativeHeightmapMaxPeak : value;
}

constexpr bool IsValidNativeHeightmapOptions(int map_x_bits, int map_y_bits, int peak, int rotation, int peak_limit = NativeHeightmapMaxPeak) noexcept
{
	return map_x_bits >= NativeHeightmapMinMapSizeBits && map_x_bits <= NativeHeightmapMaxMapSizeBits &&
		map_y_bits >= NativeHeightmapMinMapSizeBits && map_y_bits <= NativeHeightmapMaxMapSizeBits &&
		peak >= NativeHeightmapMinPeak && peak <= peak_limit && peak_limit <= NativeHeightmapMaxPeak &&
		(rotation == NativeHeightmapCounterClockwise || rotation == NativeHeightmapClockwise);
}
} // namespace ttd3d::presentation
