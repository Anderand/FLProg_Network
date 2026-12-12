#include <cassert>
#include "hardware/flprogSpiArbiter.h"

int main()
{
    int ownerA = 0;
    int ownerB = 0;

    FLProgSpiArbiter::resetStatistics(0);
    assert(FLProgSpiArbiter::tryLock(0, &ownerA));
    assert(FLProgSpiArbiter::isOwnedBy(255, &ownerA)); // 255 = default bus 0
    assert(!FLProgSpiArbiter::tryLock(4, &ownerB));
    assert(FLProgSpiArbiter::isBusy(4));
    assert(!FLProgSpiArbiter::isOwnedBy(4, &ownerA));
    assert(FLProgSpiArbiter::lockDepth(4) == 0);
    assert(FLProgSpiArbiter::conflictCount(4) == 0);
    assert(FLProgSpiArbiter::lockDepth(0) == 1);
    assert(FLProgSpiArbiter::unlock(255, &ownerA));
    assert(FLProgSpiArbiter::lockDepth(0) == 0);
    return 0;
}
