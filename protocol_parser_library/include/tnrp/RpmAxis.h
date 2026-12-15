#pragma once

namespace tnrp {

// Top of every RPM chart axis. 16k fits the F1 cars; a session whose player
// car goes past it gets 20k, and past 20k gets 24k. Shipped on the
// protocol_status row (rpm_axis_max): live it only ever steps up within a
// session, and a recording uses its own peak.
inline constexpr int kRpmAxisDefault = 16000;

inline int rpmAxisMax(float peakRpm) {
    if (peakRpm > 20000.0f) return 24000;
    if (peakRpm > 16000.0f) return 20000;
    return kRpmAxisDefault;
}

} // namespace tnrp
