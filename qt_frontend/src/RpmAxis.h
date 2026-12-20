#pragma once

#include <tnrp/RpmAxis.h>

namespace tnr {

// The session's RPM axis top (16000/20000/24000) from the latest protocol_status
// row (tnrp/RpmAxis.h picks it in the engine). GUI thread only.
inline int& rpmAxisMaxRef() {
    static int value = tnrp::kRpmAxisDefault;
    return value;
}
// File B's axis top while a second file is open, else 0 (SecondaryFile sets it).
inline int& secondaryRpmAxisMaxRef() {
    static int value = 0;
    return value;
}
// File A's axis; with a second file open, the higher of A's and B's, so both
// halves of a split chart (and Analysis) share one scale, as Electron's
// sharedRpmAxisMax.
inline int rpmAxisMax() {
    const int secondary = secondaryRpmAxisMaxRef();
    return secondary > rpmAxisMaxRef() ? secondary : rpmAxisMaxRef();
}
inline void setRpmAxisMax(int max) { rpmAxisMaxRef() = max > 0 ? max : tnrp::kRpmAxisDefault; }
inline void setSecondaryRpmAxisMax(int max) { secondaryRpmAxisMaxRef() = max > 0 ? max : 0; }

} // namespace tnr
