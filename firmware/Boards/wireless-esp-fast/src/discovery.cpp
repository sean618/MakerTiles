#include "discovery.hpp"
#include "tileBus.hpp"
#include "controllerScan.hpp"
#include <Arduino.h>
#include <WiFi.h>
#include <lwip/sockets.h>

namespace network {
namespace {
constexpr uint16_t port = 38413;
constexpr int channel = 6;
// Common fleet compatibility key, public to every owner. This is not
// authentication of an individual tile or a private installation.
constexpr char fleetKey[] = "MakerTiles-F1-automatic-link";
const IPAddress gateway(192,168,47,1);
// One spare byte detects truncated oversized datagrams on lwIP.
struct ReceiveBuffer {
    udp::Datagram packet;
    uint8_t extra;
} incoming{};
udp::Datagram outgoing{};
int fd = -1;
uint32_t retryAt, lastPoll;
uint64_t identity;
bool scanning;

void discover(uint32_t now) {
    if (!scanning) {
        if (int32_t(now-retryAt) < 0) return;
        WiFi.disconnect();
        scanning = WiFi.scanNetworks(true, false, false, 200, channel) == WIFI_SCAN_RUNNING;
        retryAt = now + 1000000;
        return;
    }
    int count = WiFi.scanComplete();
    if (count == WIFI_SCAN_RUNNING) return;
    scanning = false;
    ControllerScan scan;
    for (int i = 0; i < count && i < 256; ++i)
        if (WiFi.encryptionType(i) == WIFI_AUTH_WPA2_PSK)
            scan.observe(i, WiFi.SSID(i).c_str());
    int selected = scan.selected();
    if (selected >= 0) {
        WiFi.begin(WiFi.SSID(selected).c_str(), fleetKey, channel, WiFi.BSSID(selected));
        retryAt = now + 5000000;
    }
    WiFi.scanDelete();
}

template<class Link>
void exchange(Link& link, unsigned peers, uint32_t now) {
    sockaddr_in peer{};
    peer.sin_family = AF_INET;
    for (unsigned i = 0; i < 4; ++i) {
        socklen_t len = sizeof(peer);
        int n = recvfrom(fd, &incoming, sizeof(incoming), MSG_DONTWAIT, reinterpret_cast<sockaddr*>(&peer), &len);
        if (n < 0) break;
        if (n <= int(sizeof(incoming.packet)) && peer.sin_port == htons(port))
            link.receive(incoming.packet, n, peer.sin_addr.s_addr, now,
                         incoming.packet.target ? 0 : esp_random() | 1u);
    }
    peer.sin_port = htons(port);
    for (unsigned i = 0; i < peers; ++i) {
        peer.sin_addr.s_addr = link.send(i, outgoing, now);
        if (peer.sin_addr.s_addr)
            sendto(fd, &outgoing, outgoing.length(), MSG_DONTWAIT, reinterpret_cast<sockaddr*>(&peer), sizeof(peer));
    }
}
}

void configure(Role role, uint64_t uid) {
    identity = uid;
    if (fd >= 0) close(fd);
    fd = -1;
    WiFi.mode(WIFI_OFF);
    WiFi.scanDelete();
    scanning = false;
    retryAt = micros()+1000000;
    if (role == Role::Listening) return;
    if (role == Role::Controller) {
        char name[32];
        snprintf(name, sizeof(name), "%s%012llX", prefix, (unsigned long long)uid);
        if (!WiFi.mode(WIFI_AP) || !WiFi.softAPConfig(gateway, gateway, IPAddress(255,255,255,0)) ||
            !WiFi.softAP(name, fleetKey, channel, false, WirelessBuffers::agents)) return;
    } else {
        if (!WiFi.mode(WIFI_STA)) return;
        WiFi.setAutoReconnect(false);
        WiFi.setSleep(false);
    }
    sockaddr_in local{};
    local.sin_family = AF_INET;
    local.sin_port = htons(port);
    fd = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (fd >= 0 && bind(fd, reinterpret_cast<sockaddr*>(&local), sizeof(local))) {
        close(fd);
        fd = -1;
    }
}

void service(Board& board, uint32_t now) {
    if (now-lastPoll < 200) return;
    lastPoll = now;
    if (fd < 0) {
        if (int32_t(now-retryAt) >= 0) configure(board.role(), identity);
        return;
    }
    if (board.role() == Role::Controller) {
        auto& link = board.controller().radio;
        link.expire(now);
        link.onesSeed = tileBus::onesSeed();
        exchange(link, WirelessBuffers::agents, now);
    } else {
        auto& link = board.agent().radio;
        link.expire(now);
        if (!WiFi.isConnected()) {
            discover(now);
            return;
        }
        if (!link.started()) link.start(now, uint32_t(gateway), esp_random() | 1u);
        exchange(link, 1, now);
        tileBus::setAgentSeed(link.onesSeed);
    }
}
}
