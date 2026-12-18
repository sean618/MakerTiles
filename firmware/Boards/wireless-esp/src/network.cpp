#include "network.hpp"
#include <Arduino.h>
#include <WiFi.h>
#include <lwip/sockets.h>
#include "pair.h"

namespace {
using namespace tilewifi;
constexpr uint16_t port = 38412;
const IPAddress ap(192,168,47,1), station(192,168,47,2), mask(255,255,255,0);
int socketFd = -1;
uint8_t role;
sockaddr_in peer{};
uint32_t retryAt;

void configure(uint8_t side) {
    if (socketFd >= 0) close(socketFd);
    socketFd = -1;
    role = 0;
    WiFi.mode(WIFI_OFF);
    if (!side) return;
    const bool host = side == controller;
    if (!WiFi.mode(host ? WIFI_AP : WIFI_STA)) return;
    if (host) {
        if (!WiFi.softAPConfig(ap, ap, mask) ||
            !WiFi.softAP(PAIR_SSID, PAIR_KEY, 6, false, 1)) return;
    } else {
        if (!WiFi.config(station, ap, mask)) return;
        WiFi.setAutoReconnect(true);
        WiFi.begin(PAIR_SSID, PAIR_KEY, 6);
        WiFi.setSleep(false);
    }
    sockaddr_in local{};
    local.sin_family = AF_INET;
    local.sin_port = htons(port);
    socketFd = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (socketFd < 0 || bind(socketFd, reinterpret_cast<sockaddr*>(&local), sizeof(local))) return;
    peer = local;
    peer.sin_addr.s_addr = uint32_t(host ? station : ap);
    role = side;
    retryAt = millis() + 5000;
}


uint32_t configureAfter;
}

void network::stop() {
    configure(0);
    configureAfter = 0;
}

void network::exchange(const Datagram& incoming, Datagram& outgoing) {
    outgoing = {};
    if (!incoming.valid()) return;
    if (role != incoming.side) {
        if (!configureAfter || int32_t(millis() - configureAfter) >= 0) {
            configure(incoming.side);
            configureAfter = millis() + 1000;
        }
        return;
    }
    if (role == agent && !WiFi.isConnected()) {
        if (int32_t(millis() - retryAt) >= 0) {
            WiFi.reconnect();
            retryAt = millis() + 5000;
        }
        return;
    }
    if (role == controller && !WiFi.softAPgetStationNum()) return;
    if (incoming.present)
        sendto(socketFd, &incoming, sizeof(incoming), MSG_DONTWAIT,
               reinterpret_cast<sockaddr*>(&peer), sizeof(peer));
    // One datagram per full-duplex turn. A spare byte rejects oversized UDP.
    uint8_t bytes[sizeof(Datagram) + 1];
    sockaddr_in source{};
    socklen_t size = sizeof(source);
    int count = recvfrom(socketFd, bytes, sizeof(bytes), MSG_DONTWAIT,
                         reinterpret_cast<sockaddr*>(&source), &size);
    if (count != sizeof(Datagram) || source.sin_addr.s_addr != peer.sin_addr.s_addr ||
        source.sin_port != peer.sin_port) return;
    memcpy(&outgoing, bytes, sizeof(outgoing));
    if (!outgoing.valid() || outgoing.side == role || !outgoing.present) outgoing = {};
}
