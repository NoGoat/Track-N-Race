#include "IdleMemory.h"

#include <QtGlobal>

#if defined(Q_OS_MACOS)
#include <malloc/malloc.h>
#elif defined(Q_OS_LINUX) && defined(__GLIBC__)
#include <malloc.h>
#endif

namespace tnr::idlememory {

void release() {
#if defined(Q_OS_MACOS)
    malloc_zone_pressure_relief(nullptr, 0);
#elif defined(Q_OS_LINUX) && defined(__GLIBC__)
    malloc_trim(0);
#endif
    // Windows: nothing. Trimming the working set (SetProcessWorkingSetSize -1,
    // -1) paged out the model, the charts and the GPU driver's memory, so the
    // window lagged on return while every page faulted back in — from disk
    // when the game had used the RAM. HeapCompact freed nothing either.
}

}
