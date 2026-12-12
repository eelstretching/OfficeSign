#include "Mailbox.h"

#include <string.h>

#include "pico/multicore.h"
#include "pico/time.h"
#include "SignLog.h"

Mailbox::Mailbox() {
    mutex_init(&mutex);
    // core_mask 0b11: both cores may claim/reference this doorbell number.
    doorbellNum = multicore_doorbell_claim_unused(0b11, /*required=*/true);
}

void Mailbox::publish(const SignMessage& msg) {
    bool full = false;
    mutex_enter_blocking(&mutex);
    if (count == kQueueLen) {
        head = (head + 1) % kQueueLen;
        count--;
        dropped++;
        full = true;
    }
    queue[(head + count) % kQueueLen] = msg;
    count++;
    mutex_exit(&mutex);
    if (full) {
        sign::signLog("Mailbox: queue full, dropped the oldest message");
    }

    multicore_doorbell_set_other_core(doorbellNum);
}

bool Mailbox::take(SignMessage& out) {
    // The doorbell only says something arrived; the count says how much. Clear
    // it before looking, so a message published after we look rings it again.
    if (multicore_doorbell_is_set_current_core(doorbellNum)) {
        multicore_doorbell_clear_current_core(doorbellNum);
    }

    bool got = false;
    mutex_enter_blocking(&mutex);
    if (count > 0) {
        out = queue[head];
        head = (head + 1) % kQueueLen;
        count--;
        got = true;
    }
    mutex_exit(&mutex);
    return got;
}

void Mailbox::setConnected(bool isConnected) {
    connected = isConnected;
    if (!isConnected) {
        disconnectedAtUs = time_us_64();
    }
}

uint64_t Mailbox::microsSinceDisconnected() const { return time_us_64() - disconnectedAtUs; }

void Mailbox::postReply(ReplyTo to, const char* text, size_t len) {
    if (len > kReplyMax) {
        len = kReplyMax;
    }
    mutex_enter_blocking(&mutex);
    memcpy(reply[to], text, len);
    replyLen[to] = len;
    hasReply[to] = true;
    mutex_exit(&mutex);
}

int Mailbox::takeReply(ReplyTo to, char* buf) {
    int len = -1;
    mutex_enter_blocking(&mutex);
    if (hasReply[to]) {
        memcpy(buf, reply[to], replyLen[to]);
        len = (int)replyLen[to];
        hasReply[to] = false;
    }
    mutex_exit(&mutex);
    return len;
}
