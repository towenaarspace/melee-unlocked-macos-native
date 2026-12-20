// ENet's intercept runs after receive and before its first header read (protocol.c).
// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include "yougame_udp.h"
#include <enet/enet.h>

namespace yougame::udp {
struct EnetIngress {
  explicit EnetIngress(DropCounter* counter = nullptr) : senders(counter) {}
  Ingress senders;
  std::vector<PunchReply> punch;   // a peer still punching gets its ack from here: nobody waits for it before connecting
  uint8_t own_player = 1;          // this game's player number, as its probes carry it
  uint64_t (*clock)();
  void (*log)(const char*);
  static int ENET_CALLBACK intercept(ENetHost* host, ENetEvent* event) {
    auto& self = *static_cast<EnetIngress*>(host->interceptContext);
    // ENet uses IPv4 sockets. wakeup_thread sends this byte from host->socket
    // itself to 127.0.0.1, so the source must also have our actual bound port.
    const uint8_t loopback[4] = {127, 0, 0, 1};
    if (host->address.port && host->receivedAddress.port == host->address.port &&
        std::memcmp(&host->receivedAddress.host, loopback, sizeof loopback) == 0 &&
        host->receivedDataLength == 1 && host->receivedData[0] == 0) {
      if (event) event->type = (ENetEventType)42; // end service wait, as in Slippi's wake intercept
      return 1; // never a peer, never counted, never parsed
    }
    const Endpoint from{host->receivedAddress.host, host->receivedAddress.port};
    if (!self.senders.accept(from, self.clock(), self.log)) return 1;
    Probe p;
    if (!probe(host->receivedData, host->receivedDataLength, p)) return 0;
    for (const auto& r : self.punch)
      if (p.type == 0 && r.to == from && r.player == p.player && r.theirs == p.token) {
        auto bytes = probe_bytes(1, r.mine, self.own_player);
        ENetBuffer buffer;
        buffer.data = bytes.data(); buffer.dataLength = bytes.size();
        enet_socket_send(host->socket, &host->receivedAddress, &buffer, 1);
        break;
      }
    return 1;   // a probe is never ENet's
  }
  void attach(ENetHost* host) {
    host->interceptContext = this;
    host->intercept = intercept;
  }
};
} // namespace yougame::udp
