#pragma once

namespace tnrp::detail {

// Lowers the calling thread to background priority, for work nothing on
// screen is waiting for (the recording sweeps that fill in a map's ERS peaks
// and corners after a load), so it gives way to the load and the first frame
// it runs beside. Best effort: where the platform refuses, the thread stays
// as it was.
void lowerThreadPriority();

}  // namespace tnrp::detail
