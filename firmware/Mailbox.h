#ifndef MAILBOX_H
#define MAILBOX_H

#pragma once

#include <atomic>
#include <stddef.h>

#include "SignMessage.h"
#include "pico/mutex.h"

/// @brief Inter-core message queue. Core 1 (BluetoothServer) is the producer,
/// core 0 (the animation loop) is the consumer.
///
/// The shared SignMessage is protected by a mutex; a dedicated hardware
/// doorbell is used purely to tell core 0 a new message is waiting -- the
/// message payload itself never travels over the doorbell/FIFO.
///
/// This deliberately does NOT use the SIO inter-core FIFO for that signal
/// (an earlier version did). BTStack persists its link keys/device DB to
/// flash, which requires both cores to call flash_safe_execute_core_init()
/// -> multicore_lockout_victim_init() -- and that installs a FIFO-interrupt
/// handler on *each* core that unconditionally drains and discards anything
/// pushed to the FIFO that isn't its own internal lockout handshake value.
/// With that handler active, any value this class pushed to the FIFO was
/// getting silently eaten before take()'s polling loop ever saw it: publish()
/// still worked (the mutex-protected fields were fine), but take() could
/// never observe that a doorbell had rung, so messages piled up unread
/// forever. A dedicated doorbell (same mechanism BtReadySignal already uses
/// for the startup handshake) isn't touched by the lockout machinery at all.
///
/// Concurrency contract: a small FIFO queue (kQueueLen messages). It used to
/// be latest-wins, which silently lost messages: on every (re)connect the
/// laptop sends SET_TIME, WEATHER and CLOCK_MODE back to back, a BLE
/// connection interval apart (7.5-30 ms), while core 0 only looks once a
/// 25 ms frame, so SET_TIME could be overwritten before core 0 ever saw it
/// and the clock stayed wrong. If the queue is ever full, the oldest message
/// is dropped (and logged).
///
/// Also carries the sign's current BLE connection state -- separate from the
/// message-passing above, since it's continuously-updated status rather than
/// a discrete event. Plain atomics rather than the mutex: a single flag and
/// timestamp, read by ModeController as a soft/approximate check (see
/// ModeController::step()), not something that needs strict consistency.
class Mailbox {
   public:
    Mailbox();

    /// @brief Producer side (core 1). Queues msg, dropping the oldest message
    /// if the queue is full, then rings the doorbell.
    void publish(const SignMessage& msg);

    /// @brief Consumer side (core 0). Non-blocking: if there's a queued
    /// message, copies the oldest into out and returns true. Call it until it
    /// returns false to drain the queue.
    bool take(SignMessage& out);

    /// @brief Producer side (core 1). Records whether the sign currently has
    /// a laptop connected over BLE.
    void setConnected(bool isConnected);

    /// @brief Consumer side (core 0). Whether a laptop is currently connected.
    bool isConnected() const { return connected; }

    /// @brief Consumer side (core 0). How long the sign has been
    /// disconnected, in microseconds. Meaningless (but harmless to call)
    /// while isConnected() is true.
    uint64_t microsSinceDisconnected() const;

    /// @brief Biggest reply to a Bluetooth command; longer ones are cut.
    static constexpr size_t kReplyMax = 2048;

    /// @brief Where a command came from, so its reply goes back there.
    enum ReplyTo : uint8_t { Bluetooth = 0, Tcp = 1, kReplyTos = 2 };

    /// @brief Core 0: hands core 1 the reply to the last command from `to`
    /// (replacing one it hasn't sent yet).
    void postReply(ReplyTo to, const char* text, size_t len);

    /// @brief Core 1: takes the waiting reply for `to`, if there is one. buf
    /// must hold kReplyMax bytes. Returns its length, or -1 if there's none.
    int takeReply(ReplyTo to, char* buf);

    /// @brief Messages dropped because the queue was full, ever.
    uint32_t droppedCount() const { return dropped; }

   private:
    static constexpr int kQueueLen = 8;

    mutex_t mutex;
    SignMessage queue[kQueueLen];
    int head = 0;   // The oldest queued message.
    int count = 0;  // How many are queued.
    uint32_t dropped = 0;

    char reply[kReplyTos][kReplyMax];
    size_t replyLen[kReplyTos] = {};
    bool hasReply[kReplyTos] = {};

    std::atomic<bool> connected{false};
    std::atomic<uint64_t> disconnectedAtUs{0};

    // Claimed in the constructor -- gMailbox is a global, so this runs
    // during static init on core 0, well before core 1 is ever launched.
    int doorbellNum = -1;
};

#endif
