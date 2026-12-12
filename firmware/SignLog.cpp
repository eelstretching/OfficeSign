#include "SignLog.h"

#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#include "hardware/sync.h"
#include "pico/platform.h"
#include "pico/stdio_usb.h"
#include "pico/time.h"

namespace sign {

static constexpr uint32_t kLines = 128;
static constexpr uint32_t kText = 180;
static constexpr uint32_t kMagic = 0x516e1006u;

struct Entry {
    uint32_t seq;  // Which line this is, counting across boots.
    uint32_t ms;   // Milliseconds since that boot.
    uint8_t core;
    char text[kText + 3];
};

struct Ring {
    uint32_t magic;
    uint32_t next;  // The seq the next line gets.
    Entry lines[kLines];
};

//
// Not cleared at boot, so a reboot leaves the last boot's lines here.
static Ring __uninitialized_ram(ring);

static spin_lock_t* lock = nullptr;
static uint32_t bootFirst = 0;   // The first seq of this boot.
static uint32_t printed = 0;     // The next seq to print.
static bool inited = false;

static bool valid(const Entry& e, uint32_t seq) {
    return e.seq == seq && memchr(e.text, 0, sizeof(e.text)) != nullptr;
}

void SignLog::init() {
    lock = spin_lock_init(spin_lock_claim_unused(true));
    //
    // Keep the last boot's lines if the ring looks sane, else start afresh.
    // (A cold power-up leaves random RAM, which fails the magic number.)
    if (ring.magic != kMagic) {
        memset(&ring, 0, sizeof(ring));
        ring.magic = kMagic;
        ring.next = 1;
    }
    bootFirst = ring.next;
    uint32_t oldest = bootFirst > kLines ? bootFirst - kLines : 1;
    printed = oldest;
    //
    // Skip anything the last boot didn't finish writing.
    while (printed < bootFirst && !valid(ring.lines[printed % kLines], printed)) {
        printed++;
    }
    inited = true;
}

void signLog(const char* fmt, ...) {
    char text[kText + 3];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(text, sizeof(text), fmt, ap);
    va_end(ap);
    size_t len = strlen(text);
    while (len > 0 && (text[len - 1] == '\n' || text[len - 1] == '\r')) {
        text[--len] = 0;
    }
    if (!inited) {
        printf("%s\n", text);
        return;
    }
    uint32_t ms = to_ms_since_boot(get_absolute_time());
    uint32_t save = spin_lock_blocking(lock);
    uint32_t seq = ring.next++;
    Entry& e = ring.lines[seq % kLines];
    e.seq = 0;  // Not valid until it's all there.
    e.ms = ms;
    e.core = (uint8_t)get_core_num();
    memcpy(e.text, text, len + 1);
    e.seq = seq;
    spin_unlock(lock, save);
}

/// @brief Copies line `seq` out of the ring, if it's still there.
static bool fetch(uint32_t seq, Entry& out) {
    uint32_t save = spin_lock_blocking(lock);
    out = ring.lines[seq % kLines];
    uint32_t next = ring.next;
    spin_unlock(lock, save);
    return seq < next && valid(out, seq);
}

static void print(const Entry& e) {
    printf("[%5lu.%03lu c%u] %s\n", (unsigned long)(e.ms / 1000),
           (unsigned long)(e.ms % 1000), e.core, e.text);
}

void SignLog::drain(int most) {
    if (!inited || !stdio_usb_connected()) {
        return;  // Hold them until someone's listening.
    }
    uint32_t next;
    {
        uint32_t save = spin_lock_blocking(lock);
        next = ring.next;
        spin_unlock(lock, save);
    }
    //
    // Lines the ring has already overwritten are gone; say how many.
    if (next > kLines && printed < next - kLines) {
        printf("(%lu log lines lost)\n", (unsigned long)(next - kLines - printed));
        printed = next - kLines;
    }
    Entry e;
    while (most-- > 0 && printed < next) {
        uint32_t seq = printed++;
        if (!fetch(seq, e)) {
            continue;
        }
        static bool saidBefore = false, saidThis = false;
        if (seq < bootFirst && !saidBefore) {
            printf("--- log from before the last reboot ---\n");
            saidBefore = true;
        }
        if (seq >= bootFirst && saidBefore && !saidThis) {
            printf("--- this boot ---\n");
            saidThis = true;
        }
        print(e);
    }
}

void SignLog::dump(LineSink sink, void* ctx) {
    char buf[kText + 32];
    auto out = [&](const char* text) {
        if (sink) {
            sink(text, ctx);
        } else {
            printf("%s\n", text);
        }
    };
    if (!inited) {
        return;
    }
    uint32_t next;
    {
        uint32_t save = spin_lock_blocking(lock);
        next = ring.next;
        spin_unlock(lock, save);
    }
    uint32_t seq = next > kLines ? next - kLines : 1;
    snprintf(buf, sizeof buf, "--- the last %lu log lines ---", (unsigned long)(next - seq));
    out(buf);
    Entry e;
    bool before = false;
    for (; seq < next; seq++) {
        if (!fetch(seq, e)) {
            continue;
        }
        if (seq < bootFirst && !before) {
            out("(before the last reboot:)");
            before = true;
        }
        if (seq == bootFirst && before) {
            out("(this boot:)");
        }
        snprintf(buf, sizeof buf, "[%5lu.%03lu c%u] %s", (unsigned long)(e.ms / 1000),
                 (unsigned long)(e.ms % 1000), e.core, e.text);
        out(buf);
    }
    out("--- end of log ---");
}

}  // namespace sign
