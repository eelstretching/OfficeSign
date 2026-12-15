#include "SignWifi.h"

#include <stdio.h>
#include <string.h>

#include "SignClock.h"
#include "SignLog.h"
#include "SignMessage.h"
#include "btstack.h"
#include "lwip/apps/mdns.h"
#include "lwip/dns.h"
#include "lwip/pbuf.h"
#include "lwip/tcp.h"
#include "lwip/udp.h"
#include "pico/cyw43_arch.h"
#include "sign_wifi_secrets.h"

namespace sign {

static constexpr int kNetworks = sizeof(kWifiNetworks) / sizeof(kWifiNetworks[0]);
static constexpr char kHostName[] = "officesign";

// How often the state machine looks at the link.
static constexpr uint32_t kTickMs = 250;
// A join that hasn't got anywhere in this long moves on to the next network.
// One that's waiting on DHCP gets longer (MegaTree: slow routers need it).
static constexpr uint64_t kJoinTimeoutUs = 30ull * 1000000;
static constexpr uint64_t kDhcpTimeoutUs = 60ull * 1000000;
// After trying every network, wait this long (doubling up to the most).
static constexpr uint64_t kRetryFirstUs = 30ull * 1000000;
static constexpr uint64_t kRetryMostUs = 5ull * 60 * 1000000;

// NTP.
static constexpr char kNtpServer[] = "pool.ntp.org";
static constexpr uint16_t kNtpPort = 123;
static constexpr uint32_t kNtpDelta = 2208988800u;  // 1900 to 1970
static constexpr uint64_t kNtpEveryUs = 4ull * 3600 * 1000000;
static constexpr uint64_t kNtpRetryUs = 5ull * 60 * 1000000;
static constexpr uint64_t kNtpTimeoutUs = 5ull * 1000000;

// Commands over TCP.
static constexpr uint32_t kReplyPollMs = 20;
static constexpr uint64_t kIdleCloseUs = 10ull * 60 * 1000000;
static constexpr char kPrompt[] = "officesign> ";

static Mailbox* mailbox = nullptr;
static btstack_timer_source_t tickTimer;
static btstack_timer_source_t replyTimer;

enum class State { Waiting, Joining, Up };
static State state = State::Waiting;
static int network = 0;        // Which network we're on or trying.
static uint32_t auth = CYW43_AUTH_WPA2_AES_PSK;
static uint64_t joinStartUs = 0;
static uint64_t waitUntilUs = 0;
static uint64_t retryUs = kRetryFirstUs;
static int lastLink = CYW43_LINK_DOWN;
static bool mdnsAdded = false;

// For S (read from core 0: words, and a string we only ever point at).
static volatile uint32_t ipAddr = 0;
static volatile uint32_t joins = 0;
static volatile uint64_t upSinceUs = 0;
static volatile uint64_t lastNtpUs = 0;
static volatile uint32_t ntpSyncs = 0;
static const char* volatile what = "starting";

static const char* linkName(int link) {
    switch (link) {
        case CYW43_LINK_DOWN:
            return "down";
        case CYW43_LINK_JOIN:
            return "joining";
        case CYW43_LINK_NOIP:
            return "joined, waiting for DHCP";
        case CYW43_LINK_UP:
            return "up";
        case CYW43_LINK_FAIL:
            return "join failed";
        case CYW43_LINK_NONET:
            return "network not there";
        case CYW43_LINK_BADAUTH:
            return "password turned down";
    }
    return "?";
}

static netif* staNetif() { return &cyw43_state.netif[CYW43_ITF_STA]; }

// ---------------------------------------------------------------------------
// NTP

static udp_pcb* ntpPcb = nullptr;
static bool ntpBusy = false;
static uint64_t ntpSentUs = 0;
static uint64_t ntpDueUs = 0;

static void ntpRecv(void*, udp_pcb*, pbuf* p, const ip_addr_t*, u16_t port) {
    uint8_t b[48];
    bool ok = ntpBusy && port == kNtpPort && p->tot_len >= 48 &&
              pbuf_copy_partial(p, b, 48, 0) == 48 && (b[0] & 0x07) == 4 && b[1] != 0;
    pbuf_free(p);
    if (!ok) {
        return;
    }
    ntpBusy = false;
    uint64_t now = time_us_64();
    // The transmit time, rounded to the second, plus half the round trip.
    uint32_t secs = ((uint32_t)b[40] << 24) | ((uint32_t)b[41] << 16) | ((uint32_t)b[42] << 8) | b[43];
    uint32_t frac = ((uint32_t)b[44] << 24) | ((uint32_t)b[45] << 16) | ((uint32_t)b[46] << 8) | b[47];
    uint64_t halfRttUs = (now - ntpSentUs) / 2;
    int64_t utc = (int64_t)(secs - kNtpDelta) +
                  (int64_t)((((uint64_t)frac * 1000000) >> 32) + halfRttUs + 500000) / 1000000;
    SignMessage msg;
    msg.type = MessageType::SetTime;
    msg.localEpochSeconds = SignClock::utcToLocal(utc);
    msg.timeFrom = TimeFrom::Ntp;
    mailbox->publish(msg);
    lastNtpUs = now;
    ntpSyncs = ntpSyncs + 1;
    ntpDueUs = now + kNtpEveryUs;
    signLog("WiFi: NTP time (round trip %llu ms)", (unsigned long long)(halfRttUs / 500));
}

static void ntpSend(const ip_addr_t* addr) {
    pbuf* p = pbuf_alloc(PBUF_TRANSPORT, 48, PBUF_RAM);
    if (p == nullptr) {
        ntpBusy = false;
        return;
    }
    memset(p->payload, 0, 48);
    ((uint8_t*)p->payload)[0] = 0x1b;  // Version 3, client.
    ntpSentUs = time_us_64();
    udp_sendto(ntpPcb, p, addr, kNtpPort);
    pbuf_free(p);
}

static void ntpDnsFound(const char*, const ip_addr_t* addr, void*) {
    if (!ntpBusy) {
        return;
    }
    if (addr == nullptr) {
        signLog("WiFi: couldn't look up %s", kNtpServer);
        ntpBusy = false;
        ntpDueUs = time_us_64() + kNtpRetryUs;
        return;
    }
    ntpSend(addr);
}

static void ntpStart() {
    if (ntpPcb == nullptr) {
        ntpPcb = udp_new_ip_type(IPADDR_TYPE_ANY);
        if (ntpPcb == nullptr) {
            return;
        }
        udp_recv(ntpPcb, ntpRecv, nullptr);
    }
    ntpBusy = true;
    ntpSentUs = time_us_64();  // Times the lookup too, for the timeout.
    ip_addr_t addr;
    err_t err = dns_gethostbyname(kNtpServer, &addr, ntpDnsFound, nullptr);
    if (err == ERR_OK) {
        ntpSend(&addr);
    } else if (err != ERR_INPROGRESS) {
        ntpBusy = false;
        ntpDueUs = time_us_64() + kNtpRetryUs;
    }
}

static void ntpTick(uint64_t now) {
    if (ntpBusy && now - ntpSentUs > kNtpTimeoutUs) {
        signLog("WiFi: no answer from NTP; trying again in 5 minutes");
        ntpBusy = false;
        ntpDueUs = now + kNtpRetryUs;
    }
    if (!ntpBusy && now >= ntpDueUs) {
        ntpStart();
    }
}

// ---------------------------------------------------------------------------
// Commands over TCP: one connection at a time, one command at a time.

static tcp_pcb* listenPcb = nullptr;
static tcp_pcb* client = nullptr;
static char line[kCommandMaxLen + 1];
static int lineLen = 0;
static bool commandPending = false;
static uint64_t lastActivityUs = 0;
static char replyBuf[Mailbox::kReplyMax];

static void clientSend(const char* text, size_t len) {
    if (client == nullptr) {
        return;
    }
    if (len > tcp_sndbuf(client)) {
        len = tcp_sndbuf(client);
    }
    tcp_write(client, text, (u16_t)len, TCP_WRITE_FLAG_COPY);
    tcp_output(client);
}

static void clientClose() {
    if (client == nullptr) {
        return;
    }
    tcp_arg(client, nullptr);
    tcp_recv(client, nullptr);
    tcp_err(client, nullptr);
    tcp_poll(client, nullptr, 0);
    if (tcp_close(client) != ERR_OK) {
        tcp_abort(client);
    }
    client = nullptr;
    commandPending = false;
    lineLen = 0;
}

static void clientErr(void*, err_t) {
    client = nullptr;  // lwIP has already freed it.
    commandPending = false;
    lineLen = 0;
}

static void runLine() {
    line[lineLen] = 0;
    lineLen = 0;
    if (line[0] == 0) {
        clientSend(kPrompt, sizeof kPrompt - 1);
        return;
    }
    if (commandPending) {
        static const char kBusy[] = "busy: one command at a time\n";
        clientSend(kBusy, sizeof kBusy - 1);
        return;
    }
    SignMessage msg;
    msg.type = MessageType::Command;
    msg.commandFrom = Mailbox::Tcp;
    snprintf(msg.commandText, sizeof msg.commandText, "%s", line);
    commandPending = true;
    mailbox->publish(msg);
}

static err_t clientRecv(void*, tcp_pcb* pcb, pbuf* p, err_t err) {
    if (p == nullptr || err != ERR_OK) {
        if (p != nullptr) {
            pbuf_free(p);
        }
        clientClose();  // They hung up.
        return ERR_OK;
    }
    lastActivityUs = time_us_64();
    for (pbuf* q = p; q != nullptr; q = q->next) {
        const char* data = (const char*)q->payload;
        for (u16_t i = 0; i < q->len; i++) {
            char c = data[i];
            if (c == '\n' || c == '\r') {
                if (lineLen > 0 || c == '\n') {
                    runLine();
                }
            } else if (lineLen < kCommandMaxLen && c >= ' ' && c < 0x7f) {
                line[lineLen++] = c;
            }
        }
    }
    tcp_recved(pcb, p->tot_len);
    pbuf_free(p);
    return ERR_OK;
}

static err_t clientPoll(void*, tcp_pcb*) {
    if (client != nullptr && time_us_64() - lastActivityUs > kIdleCloseUs) {
        signLog("WiFi: closing an idle command connection");
        clientClose();
    }
    return ERR_OK;
}

static err_t accepted(void*, tcp_pcb* pcb, err_t err) {
    if (err != ERR_OK || pcb == nullptr) {
        return ERR_VAL;
    }
    if (client != nullptr) {
        static const char kBusy[] = "busy: someone else is connected\n";
        tcp_write(pcb, kBusy, sizeof kBusy - 1, TCP_WRITE_FLAG_COPY);
        tcp_close(pcb);
        return ERR_OK;
    }
    client = pcb;
    lineLen = 0;
    commandPending = false;
    lastActivityUs = time_us_64();
    tcp_recv(pcb, clientRecv);
    tcp_err(pcb, clientErr);
    tcp_poll(pcb, clientPoll, 4);  // Every 2 s.
    signLog("WiFi: command connection");
    clientSend(kPrompt, sizeof kPrompt - 1);
    return ERR_OK;
}

static void commandsStart() {
    if (listenPcb != nullptr) {
        return;
    }
    tcp_pcb* pcb = tcp_new_ip_type(IPADDR_TYPE_ANY);
    if (pcb == nullptr || tcp_bind(pcb, IP_ANY_TYPE, SignWifi::kCommandPort) != ERR_OK) {
        signLog("WiFi: can't listen on TCP %u", (unsigned)SignWifi::kCommandPort);
        if (pcb != nullptr) {
            tcp_close(pcb);
        }
        return;
    }
    listenPcb = tcp_listen_with_backlog(pcb, 1);
    tcp_accept(listenPcb, accepted);
}

static void replyPoll(btstack_timer_source_t* t) {
    if (commandPending) {
        int len = mailbox->takeReply(Mailbox::Tcp, replyBuf);
        if (len >= 0) {
            commandPending = false;
            clientSend(replyBuf, (size_t)len);
            clientSend(kPrompt, sizeof kPrompt - 1);
        }
    }
    btstack_run_loop_set_timer(t, kReplyPollMs);
    btstack_run_loop_add_timer(t);
}

// ---------------------------------------------------------------------------
// Joining

static void beginJoin() {
    const char* ssid = kWifiNetworks[network].ssid;
    // The password's length (never the password) shows whether it made it
    // through the build intact.
    signLog("WiFi: trying %s (password %u characters)", ssid,
            (unsigned)strlen(kWifiNetworks[network].password));
    int err = cyw43_arch_wifi_connect_async(ssid, kWifiNetworks[network].password, auth);
    joinStartUs = time_us_64();
    lastLink = CYW43_LINK_JOIN;
    state = State::Joining;
    what = "joining";
    if (err != 0) {
        signLog("WiFi: couldn't start joining (%d)", err);
    }
}

/// @brief Gives up on this network and tries the next, or waits a while once
/// they've all been tried.
static void nextNetwork(uint64_t now) {
    cyw43_wifi_leave(&cyw43_state, CYW43_ITF_STA);
    auth = CYW43_AUTH_WPA2_AES_PSK;
    network++;
    if (network < kNetworks) {
        // Give the leave a moment before the next join.
        waitUntilUs = now + 500000;
    } else {
        network = 0;
        waitUntilUs = now + retryUs;
        signLog("WiFi: no network; trying again in %llu s",
                (unsigned long long)(retryUs / 1000000));
        retryUs = retryUs * 2 > kRetryMostUs ? kRetryMostUs : retryUs * 2;
    }
    state = State::Waiting;
    what = "no network";
}

static void cameUp(uint64_t now) {
    ipAddr = ip4_addr_get_u32(netif_ip4_addr(staNetif()));
    upSinceUs = now;
    joins = joins + 1;
    retryUs = kRetryFirstUs;
    state = State::Up;
    what = "up";
    signLog("WiFi: on %s as %s after %.1f s", kWifiNetworks[network].ssid,
            ip4addr_ntoa(netif_ip4_addr(staNetif())), (now - joinStartUs) / 1e6);
    if (!mdnsAdded) {
        mdns_resp_add_netif(staNetif(), kHostName);
        mdnsAdded = true;
    } else {
        mdns_resp_restart(staNetif());
    }
    commandsStart();
    ntpDueUs = now;  // Sync now.
}

static void tick(btstack_timer_source_t* t) {
    uint64_t now = time_us_64();
    int link = cyw43_tcpip_link_status(&cyw43_state, CYW43_ITF_STA);
    switch (state) {
        case State::Waiting:
            if (now >= waitUntilUs) {
                beginJoin();
            }
            break;

        case State::Joining:
            if (link != lastLink) {
                if (link != CYW43_LINK_UP) {
                    signLog("WiFi: %s: %s", kWifiNetworks[network].ssid, linkName(link));
                }
                lastLink = link;
            }
            if (link == CYW43_LINK_UP) {
                cameUp(now);
            } else if (link == CYW43_LINK_BADAUTH && auth == CYW43_AUTH_WPA2_AES_PSK) {
                // A network in WPA2/WPA3 mode can turn down a WPA2-only join.
                auth = CYW43_AUTH_WPA3_WPA2_AES_PSK;
                cyw43_wifi_leave(&cyw43_state, CYW43_ITF_STA);
                waitUntilUs = now + 500000;
                state = State::Waiting;
            } else if (link == CYW43_LINK_BADAUTH || link == CYW43_LINK_FAIL ||
                       link == CYW43_LINK_NONET) {
                nextNetwork(now);
            } else if (now - joinStartUs >
                       (link == CYW43_LINK_NOIP ? kDhcpTimeoutUs : kJoinTimeoutUs)) {
                signLog("WiFi: %s: gave up (%s)", kWifiNetworks[network].ssid, linkName(link));
                nextNetwork(now);
            }
            break;

        case State::Up:
            if (link != CYW43_LINK_UP) {
                signLog("WiFi: lost %s (%s)", kWifiNetworks[network].ssid, linkName(link));
                clientClose();
                ntpBusy = false;
                ipAddr = 0;
                cyw43_wifi_leave(&cyw43_state, CYW43_ITF_STA);
                network = 0;  // Start again from the first (home) network.
                auth = CYW43_AUTH_WPA2_AES_PSK;
                waitUntilUs = now + 2000000;
                state = State::Waiting;
                what = "lost it, rejoining";
                break;
            }
            ntpTick(now);
            break;
    }
    btstack_run_loop_set_timer(t, kTickMs);
    btstack_run_loop_add_timer(t);
}

void SignWifi::start(Mailbox* mb) {
    mailbox = mb;
    cyw43_arch_enable_sta_mode();
    cyw43_arch_lwip_begin();
    // The name goes out with DHCP too, so a router's client list shows it.
    netif_set_hostname(staNetif(), kHostName);
    mdns_resp_init();
    cyw43_arch_lwip_end();
    waitUntilUs = time_us_64();
    btstack_run_loop_set_timer_handler(&tickTimer, tick);
    btstack_run_loop_set_timer(&tickTimer, kTickMs);
    btstack_run_loop_add_timer(&tickTimer);
    btstack_run_loop_set_timer_handler(&replyTimer, replyPoll);
    btstack_run_loop_set_timer(&replyTimer, kReplyPollMs);
    btstack_run_loop_add_timer(&replyTimer);
    signLog("WiFi: %d network%s to try", kNetworks, kNetworks == 1 ? "" : "s");
}

void SignWifi::status(char* buf, size_t size) {
    uint32_t ip = ipAddr;
    if (ip != 0) {
        uint64_t now = time_us_64();
        uint64_t ntp = lastNtpUs;
        char ntpText[40];
        if (ntpSyncs == 0) {
            snprintf(ntpText, sizeof ntpText, "no NTP yet");
        } else {
            snprintf(ntpText, sizeof ntpText, "NTP %llu min ago",
                     (unsigned long long)((now - ntp) / 60000000));
        }
        snprintf(buf, size, "on %s, %lu.%lu.%lu.%lu (officesign.local), up %llu min, %s",
                 kWifiNetworks[network].ssid, (unsigned long)(ip & 0xff),
                 (unsigned long)((ip >> 8) & 0xff), (unsigned long)((ip >> 16) & 0xff),
                 (unsigned long)(ip >> 24), (unsigned long long)((now - upSinceUs) / 60000000),
                 ntpText);
    } else {
        snprintf(buf, size, "off (%s; %d network%s to try, joined %lu times)", what, kNetworks,
                 kNetworks == 1 ? "" : "s", (unsigned long)joins);
    }
}

}  // namespace sign
