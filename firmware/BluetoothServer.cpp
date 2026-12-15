#include "BluetoothServer.h"

#include <string.h>

#include "BtReadySignal.h"
#include "OfficeSign.h"  // generated from OfficeSign.gatt by pico_btstack_make_gatt_header
#include "SignMessage.h"
#include "pico/cyw43_arch.h"
#include "pico/flash.h"
#include "pico/stdlib.h"
#include "SignHealth.h"
#include "SignLog.h"
#if SIGN_WIFI
#include "SignWifi.h"
#endif

BluetoothServer* BluetoothServer::instance = nullptr;

// The command characteristic (OfficeSign.gatt): console lines in, their output
// out as notifications.
static constexpr uint16_t kCommandValueHandle = ATT_CHARACTERISTIC_6C1E5B0A_6F1D_4C2B_9E43_2D7C5A1F3B90_01_VALUE_HANDLE;
static constexpr uint16_t kCommandConfigHandle = ATT_CHARACTERISTIC_6C1E5B0A_6F1D_4C2B_9E43_2D7C5A1F3B90_01_CLIENT_CONFIGURATION_HANDLE;

// Advertising payload: flags + our 128-bit service UUID, so the laptop app
// can find the sign by scanning for that service rather than matching on
// name/MAC address.
//
// 20B1C720-1391-4410-9F7F-7ECE217F621C, transmitted least-significant octet
// first as required for AD structures (i.e. reversed from how the UUID is
// normally written).
//
// The complete local name is deliberately NOT in this packet: legacy BLE
// advertising data is capped at 31 octets total (see gap_advertisements_set_data's
// own doc comment), and flags(3) + name(12) + 128-bit service UUID(18) = 33
// bytes -- 2 over. Since the service UUID is what the laptop app actually
// filters on, that's the one that has to fit here; the name goes in the
// scan response packet instead (a second, separate 31-byte packet BLE
// already provides for exactly this, which bleak's active scan fetches
// automatically).
static const uint8_t kAdvData[] = {
    // Flags: LE General Discoverable, BR/EDR not supported.
    0x02, BLUETOOTH_DATA_TYPE_FLAGS, 0x06,
    // Complete list of 128-bit service class UUIDs.
    0x11, BLUETOOTH_DATA_TYPE_COMPLETE_LIST_OF_128_BIT_SERVICE_CLASS_UUIDS,
    0x1C, 0x62, 0x7F, 0x21, 0xCE, 0x7E, 0x7F, 0x9F, 0x10, 0x44, 0x91, 0x13, 0x20, 0xC7, 0xB1, 0x20,
};

static const uint8_t kScanRespData[] = {
    // Complete local name.
    0x0b, BLUETOOTH_DATA_TYPE_COMPLETE_LOCAL_NAME, 'O', 'f', 'f', 'i', 'c', 'e', 'S', 'i', 'g', 'n',
};

// Catch a regression at compile time rather than relearn the 31-byte legacy
// advertising limit the hard way again.
static_assert(sizeof(kAdvData) <= 31, "legacy BLE advertising data is capped at 31 octets");
static_assert(sizeof(kScanRespData) <= 31, "legacy BLE scan response data is capped at 31 octets");

BluetoothServer::BluetoothServer(Mailbox* mailbox) : mailbox(mailbox) {}

// How long the radio is held powered off before it's brought up.
static constexpr uint32_t kRadioOffMs = 250;
// How long Bluetooth gets to come up before core 1 stops beating (and core 0
// reboots the board).
static constexpr uint32_t kHciStartMs = 30000;
static constexpr uint32_t kBeatMs = 1000;
// How often core 1 looks for a command reply from core 0.
static constexpr uint32_t kReplyPollMs = 20;

/// @brief Brings the radio up the way the MegaTree props do (MegaTree
/// show/src/ShowTime.cpp radioStart()). A warm reboot (picotool, the
/// watchdog) can leave the RM2 wedged, and the driver's own reset only holds
/// WL_REG_ON low for 20 ms, so power it right off first for long enough that
/// it starts from cold. cyw43_arch_init() doesn't fully talk to the chip, so
/// check it answers, and bring it up again from scratch if it didn't.
static bool radioStart() {
    gpio_init(CYW43_DEFAULT_PIN_WL_REG_ON);
    gpio_set_dir(CYW43_DEFAULT_PIN_WL_REG_ON, GPIO_OUT);
    gpio_put(CYW43_DEFAULT_PIN_WL_REG_ON, false);
    sleep_ms(kRadioOffMs);
    sign::Health::beat("radio: cyw43_arch_init");
    if (cyw43_arch_init() != 0) {
        sign::signLog("Bluetooth: cyw43_arch_init failed");
        return false;
    }
    int err = 0;
    for (int tries = 1; tries <= 5; tries++) {
        sign::Health::beat("radio: checking it answers");
        err = cyw43_gpio_set(&cyw43_state, CYW43_WL_GPIO_LED_PIN, false);
        if (err == 0) {
            if (tries > 1) {
                sign::signLog("Bluetooth: the radio came up on try %d", tries);
            }
            return true;
        }
        sign::signLog("Bluetooth: the radio didn't come up (%d), trying again", err);
        // A failed bring-up leaves the gSPI PIO claimed; let it go first.
        cyw43_thread_enter();
        cyw43_ll_deinit(&cyw43_state.cyw43_ll);
        cyw43_thread_exit();
        sleep_ms(500);
    }
    sign::signLog("Bluetooth: the radio never answered (%d)", err);
    return false;
}

void BluetoothServer::run() {
    instance = this;
    // Core 1 never prints: it pauses core 0 for BTStack's flash writes, and a
    // print here while core 0 holds the serial lock can wedge both. It logs
    // through the sign log instead, which core 0 prints between frames.
    sign::Health::beat("starting");

    // We're the "other" core relative to main()'s core 0, so we register as
    // a lockout victim too, for BTStack's flash-backed device DB.
    flash_safe_execute_core_init();

    sign::signLog("Bluetooth: starting the radio");
    bool radio = radioStart();

    // Core 0 is waiting to claim PIO/DMA resources for the LED renderer;
    // cyw43_arch_init() has claimed the PIO1 state machine it needs (or
    // failed), so let core 0 go on either way: the lights don't need us.
    BtReadySignal::signalReady();

    if (!radio) {
        // No Bluetooth without the radio. Stop beating: core 0 reboots the
        // board (a reboot has always brought a radio back), and after a few
        // tries in a row it gives up and leaves the lights running.
        sign::Health::at("no radio");
        while (true) {
            sleep_ms(1000);
        }
    }

    setupBluetoothStack();
    startUs = time_us_64();
    btstack_run_loop_set_timer_handler(&beatTimer, &beatTrampoline);
    btstack_run_loop_set_timer(&beatTimer, kBeatMs);
    btstack_run_loop_add_timer(&beatTimer);
    btstack_run_loop_set_timer_handler(&replyTimer, &replyTrampoline);
    btstack_run_loop_set_timer(&replyTimer, kReplyPollMs);
    btstack_run_loop_add_timer(&replyTimer);

    hci_power_control(HCI_POWER_ON);
    sign::signLog("Bluetooth: radio up, starting BTStack");
#if SIGN_WIFI
    // WiFi shares the radio and this run loop; it never blocks it.
    sign::SignWifi::start(mailbox);
#endif

    btstack_run_loop_execute();  // never returns
}

void BluetoothServer::onBeat() {
    // Beat only while Bluetooth is working (or still has time to start), so
    // a BTStack that never starts, or stops, gets the board rebooted.
    if (hciWorking) {
        sign::Health::beat(connHandle != HCI_CON_HANDLE_INVALID ? "connected" : "advertising");
    } else if (time_us_64() - startUs < kHciStartMs * 1000ull) {
        sign::Health::beat("waiting for BTStack to start");
    } else {
        sign::Health::at("BTStack not working");
    }
    btstack_run_loop_set_timer(&beatTimer, kBeatMs);
    btstack_run_loop_add_timer(&beatTimer);
}

void BluetoothServer::beatTrampoline(btstack_timer_source_t*) { instance->onBeat(); }

void BluetoothServer::onReplyPoll() {
    if (replyLen < 0) {
        replyLen = mailbox->takeReply(Mailbox::Bluetooth, replyBuf);
        if (replyLen >= 0) {
            if (connHandle == HCI_CON_HANDLE_INVALID || !commandNotify) {
                // Nobody to send it to (or they didn't ask for replies).
                replyLen = -1;
            } else {
                replyPos = 0;
                att_server_request_can_send_now_event(connHandle);
            }
        }
    }
    btstack_run_loop_set_timer(&replyTimer, kReplyPollMs);
    btstack_run_loop_add_timer(&replyTimer);
}

void BluetoothServer::replyTrampoline(btstack_timer_source_t*) { instance->onReplyPoll(); }

void BluetoothServer::sendReplyPiece() {
    if (replyLen < 0 || connHandle == HCI_CON_HANDLE_INVALID) {
        replyLen = -1;
        return;
    }
    if (replyPos >= replyLen) {
        // The end: one notification holding just EOT.
        static const uint8_t kEot = 0x04;
        att_server_notify(connHandle, kCommandValueHandle, &kEot, 1);
        replyLen = -1;
        return;
    }
    int room = (int)att_server_get_mtu(connHandle) - 3;
    int n = replyLen - replyPos < room ? replyLen - replyPos : room;
    att_server_notify(connHandle, kCommandValueHandle, (const uint8_t*)replyBuf + replyPos,
                      (uint16_t)n);
    replyPos += n;
    att_server_request_can_send_now_event(connHandle);
}


void BluetoothServer::setupBluetoothStack() {
    l2cap_init();

    sm_init();
    sm_set_io_capabilities(IO_CAPABILITY_NO_INPUT_NO_OUTPUT);
    sm_set_authentication_requirements(0);  // Just Works, no bonding (see plan notes)

    att_server_init(profile_data, &attReadTrampoline, &attWriteTrampoline);

    uint16_t advIntMin = 0x0030;
    uint16_t advIntMax = 0x0030;
    uint8_t advType = 0;
    bd_addr_t nullAddr;
    memset(nullAddr, 0, 6);
    gap_advertisements_set_params(advIntMin, advIntMax, advType, 0, nullAddr, 0x07, 0x00);
    gap_advertisements_set_data(sizeof(kAdvData), (uint8_t*)kAdvData);
    gap_scan_response_set_data(sizeof(kScanRespData), (uint8_t*)kScanRespData);
    gap_advertisements_enable(1);

    hciEventReg.callback = &packetHandlerTrampoline;
    hci_add_event_handler(&hciEventReg);

    smEventReg.callback = &packetHandlerTrampoline;
    sm_add_event_handler(&smEventReg);

    att_server_register_packet_handler(&packetHandlerTrampoline);
}

void BluetoothServer::onConnected(hci_con_handle_t handle) {
    if (connHandle == handle) {
        return;  // Already heard about this one.
    }
    connHandle = handle;
    mailbox->setConnected(true);
    sign::signLog("Bluetooth: laptop connected");
}

void BluetoothServer::onPacket(uint8_t packetType, uint16_t channel, uint8_t* packet, uint16_t size) {
    (void)channel;
    (void)size;

    if (packetType != HCI_EVENT_PACKET) {
        return;
    }

    switch (hci_event_packet_get_type(packet)) {
        case BTSTACK_EVENT_STATE: {
            bool working = btstack_event_state_get_state(packet) == HCI_STATE_WORKING;
            if (working != hciWorking) {
                sign::signLog("Bluetooth: %s", working ? "working, advertising" : "stopped");
            }
            hciWorking = working;
            break;
        }

        case ATT_EVENT_CAN_SEND_NOW:
            sendReplyPiece();
            break;

        case SM_EVENT_JUST_WORKS_REQUEST:
            sm_just_works_confirm(sm_event_just_works_request_get_handle(packet));
            break;

        case HCI_EVENT_LE_META:
            if (hci_event_le_meta_get_subevent_code(packet) == HCI_SUBEVENT_LE_CONNECTION_COMPLETE) {
                if (hci_subevent_le_connection_complete_get_status(packet) != ERROR_CODE_SUCCESS) {
                    // A failed connection attempt isn't a connection.
                    break;
                }
                onConnected(hci_subevent_le_connection_complete_get_connection_handle(packet));
            }
            break;

        case ATT_EVENT_CONNECTED:
            // Also sent when a connection comes in, whichever LE connection
            // complete event this controller uses (plain or enhanced).
            onConnected(att_event_connected_get_handle(packet));
            break;

        case HCI_EVENT_DISCONNECTION_COMPLETE:
            connHandle = HCI_CON_HANDLE_INVALID;
            commandNotify = false;
            replyLen = -1;
            mailbox->setConnected(false);
            sign::signLog("Bluetooth: laptop disconnected (reason 0x%02x)",
                          hci_event_disconnection_complete_get_reason(packet));
            // att_server stops advertising once connected; re-arm it so the
            // laptop app can reconnect later without a firmware reset.
            gap_advertisements_enable(1);
            break;

        default:
            break;
    }
}

int BluetoothServer::onAttWrite(hci_con_handle_t connHandle, uint16_t attHandle,
                                 uint16_t transactionMode, uint16_t offset, uint8_t* buffer,
                                 uint16_t bufferSize) {
    // Every write fits in one plain write; a prepared ("long") write or an
    // offset means a client we don't understand.
    if (transactionMode != ATT_TRANSACTION_MODE_NONE || offset != 0) {
        return ATT_ERROR_REQUEST_NOT_SUPPORTED;
    }
    // Parameter shadows the member of the same name -- qualify explicitly.
    this->connHandle = connHandle;

    if (attHandle == kCommandConfigHandle) {
        commandNotify = bufferSize >= 2 && (little_endian_read_16(buffer, 0) &
                                            GATT_CLIENT_CHARACTERISTICS_CONFIGURATION_NOTIFICATION);
        return 0;
    }
    if (attHandle == kCommandValueHandle) {
        if (bufferSize == 0 || bufferSize > kCommandMaxLen) {
            return ATT_ERROR_INVALID_ATTRIBUTE_VALUE_LENGTH;
        }
        SignMessage cmd;
        cmd.type = MessageType::Command;
        cmd.commandFrom = Mailbox::Bluetooth;
        memcpy(cmd.commandText, buffer, bufferSize);
        cmd.commandText[bufferSize] = 0;
        mailbox->publish(cmd);
        return 0;
    }
    if (attHandle != ATT_CHARACTERISTIC_D353EE31_9EAB_4FA5_BFF2_258667F6D295_01_VALUE_HANDLE) {
        return 0;
    }
    SignMessage msg;
    if (!SignMessage::decode(buffer, bufferSize, msg)) {
        // Say so: with write-with-response the laptop then gets an error
        // instead of an ack for a message the sign threw away.
        sign::signLog("Bluetooth: bad message (%u bytes, type 0x%02x)", bufferSize,
                      bufferSize > 0 ? buffer[0] : 0);
        return ATT_ERROR_VALUE_NOT_ALLOWED;
    }
    mailbox->publish(msg);
    return 0;
}

uint16_t BluetoothServer::onAttRead(hci_con_handle_t connHandle, uint16_t attHandle, uint16_t offset,
                                     uint8_t* buffer, uint16_t bufferSize) {
    (void)connHandle;
    if (attHandle == kCommandConfigHandle) {
        return att_read_callback_handle_little_endian_16(
            commandNotify ? GATT_CLIENT_CHARACTERISTICS_CONFIGURATION_NOTIFICATION : 0, offset,
            buffer, bufferSize);
    }
    // The control and command characteristics are write-only; static GAP/GATT
    // reads are served by att_server itself and never reach here.
    return 0;
}

void BluetoothServer::packetHandlerTrampoline(uint8_t packetType, uint16_t channel, uint8_t* packet,
                                               uint16_t size) {
    instance->onPacket(packetType, channel, packet, size);
}

int BluetoothServer::attWriteTrampoline(hci_con_handle_t connHandle, uint16_t attHandle,
                                         uint16_t transactionMode, uint16_t offset, uint8_t* buffer,
                                         uint16_t bufferSize) {
    return instance->onAttWrite(connHandle, attHandle, transactionMode, offset, buffer, bufferSize);
}

uint16_t BluetoothServer::attReadTrampoline(hci_con_handle_t connHandle, uint16_t attHandle,
                                             uint16_t offset, uint8_t* buffer, uint16_t bufferSize) {
    return instance->onAttRead(connHandle, attHandle, offset, buffer, bufferSize);
}
