#pragma once

#include <tnrp/RpmAxis.h>

namespace tnr {

// The session's RPM axis top (16000/20000/24000) from the latest protocol_status
// row (tnrp/RpmAxis.h picks it in the engine). GUI thread only.
inline int& rpmAxisMaxRef() {
    static int value = tnrp::kRpmAxisDefault;
    return value;
}
inline int rpmAxisMax() { return rpmAxisMaxRef(); }
inline void setRpmAxisMax(int max) { rpmAxisMaxRef() = max > 0 ? max : tnrp::kRpmAxisDefault; }

} // namespace tnr
