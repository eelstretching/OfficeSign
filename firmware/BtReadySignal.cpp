#include "BtReadySignal.h"

#include <stdio.h>
#include "pico/multicore.h"
#include "pico/platform.h"
#include "pico/time.h"

int BtReadySignal::doorbellNum = -1;

void BtReadySignal::claim() {
    // core_mask 0b11: both cores may claim/reference this doorbell number.
    doorbellNum = multicore_doorbell_claim_unused(0b11, /*required=*/true);
    printf("BtReadySignal claimed doorbell %d on %d\n", doorbellNum, get_core_num());
}

void BtReadySignal::signalReady() { multicore_doorbell_set_other_core(doorbellNum); }

bool BtReadySignal::waitForReady(uint32_t timeoutMs) {
    absolute_time_t deadline = make_timeout_time_ms(timeoutMs);
    while (!multicore_doorbell_is_set_current_core(doorbellNum)) {
        if (time_reached(deadline)) {
            return false;
        }
        tight_loop_contents();
    }
    multicore_doorbell_clear_current_core(doorbellNum);
    return true;
}
