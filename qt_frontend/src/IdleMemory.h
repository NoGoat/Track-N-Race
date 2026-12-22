#pragma once

namespace tnr::idlememory {

// Gives memory the process holds but is not using back to the system while the
// window is minimized or hidden. No data is discarded: on Linux and macOS the
// allocator returns free pages (glibc malloc_trim, malloc_zone_pressure_relief).
// Windows does nothing; its only lever, trimming the working set, made the
// window lag on return while the pages faulted back in.
// Call on the GUI thread; it takes a few milliseconds.
void release();

}
