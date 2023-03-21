// SPDX-License-Identifier: MIT
// Copyright (c) 2023 Anirudh Bharadwaj — MorseMatrix

#pragma once

#include <Arduino.h>
#include <NimBLEDevice.h>
#include <functional>
#include <vector>

#include "mesh_packet.h"
#include "noise_xx.h"

namespace MorseMatrix {

enum class LinkStatus : uint8_t {
    Scanning = 0,
    ConnectedRaw,
    Handshaking,
    EncryptedLocked,
    AuthError
};

using MorseRxCallback = std::function<void(const String& peerName, const MorseMessageData& msg)>;
using AckRxCallback   = std::function<void(const uint8_t msgID[8])>;

/// Per-peer state in the multi-hop mesh routing & Noise XX session table.
struct MeshPeerSession {
    uint8_t        peerID[8] = {0};
    String         nickname;
    uint8_t        staticPub[32] = {0};
    uint8_t        lastObservedTTL = 7;
    uint32_t       lastSeenMs = 0;
    NoiseXXSession noise;
};

/// Active outbound Central BLE link slot.
struct OutboundLink {
    NimBLEAddress               addr;
    NimBLEClient*               client = nullptr;
    NimBLERemoteCharacteristic* remoteChar = nullptr;
    bool                        connected = false;
};

/// Inbound raw frame tagged with source link index (-1 = Peripheral GATT write, >=0 = Central link idx).
struct InboundFrame {
    int                  sourceLink = -1;
    std::vector<uint8_t> data;
};

/// Scheduled controlled-flood relay frame with split-horizon source exclusion & jitter.
struct ScheduledRelay {
    int                  excludeLink = -2;
    uint32_t             sendAtMs = 0;
    std::vector<uint8_t> frame;
};

/// LRU packet deduplication entry (5-minute TTL) to prevent mesh broadcast storms.
struct SeenPacketEntry {
    uint64_t digest = 0;
    uint32_t seenAtMs = 0;
};

/// Dual-role Multi-Hop NimBLE Mesh Node (Peripheral + Multi-Central) with Noise_XX E2EE.
/// Supports direct 1-hop links AND blind multi-hop relaying (TTL decrement + LRU dedup + split horizon).
class BleMeshNode {
public:
    static constexpr size_t   MAX_OUTBOUND_LINKS = 4;
    static constexpr size_t   MAX_MESH_PEERS     = 32;
    static constexpr size_t   SEEN_CACHE_SIZE    = 256;
    static constexpr uint32_t SEEN_EXPIRY_MS     = 300000; // 5 minutes
    static constexpr uint8_t  DEFAULT_ORIGIN_TTL = 7;      // Up to 7 hops (8+ nodes linear, 32+ nodes branched)

    void begin(const String& nodeName, const X25519KeyPair& staticKey, bool relayOnly = false);
    void loop();

    /// Encrypts and sends Morse to the active Noise-locked peer (direct or multi-hop via mesh relays).
    bool sendEncryptedMorse(const String& morseSymbols, uint8_t wpm, uint8_t flags, uint8_t msgIdOut[8]);

    /// Select an active Noise-locked peer by nickname (for meshes with 3+ end-nodes).
    bool selectPeerByName(const String& nickname);
    void listPeersToSerial() const;

    LinkStatus status() const { return _status; }
    const String& peerName() const { return _activePeerName; }
    String localPeerIdHex() const { return peerIdToHex(_localPeerID); }
    String remotePeerIdHex() const;
    uint32_t sessionSAS() const;
    uint8_t activePeerHops() const;
    size_t connectedLinkCount() const;
    size_t knownPeerCount() const { return _peers.size(); }
    uint32_t rxEncryptedCount() const { return _rxCount; }
    uint32_t txEncryptedCount() const { return _txCount; }
    uint32_t relayedPacketCount() const { return _relayedCount; }
    uint32_t dedupDroppedCount() const { return _dedupDroppedCount; }
    uint32_t rejectedTamperCount() const { return _tamperCount; }

    void onMorseReceived(MorseRxCallback cb) { _onMorseRx = cb; }
    void onAckReceived(AckRxCallback cb) { _onAckRx = cb; }

    // Internal hooks invoked by NimBLE callbacks
    void _handleInboundRaw(int sourceLink, const uint8_t* data, size_t len);
    void _onCentralConnected();
    void _onCentralDisconnected();
    void _onScanFound(NimBLEAdvertisedDevice* dev);

private:
    String        _nodeName;
    X25519KeyPair _staticKey;
    uint8_t       _localPeerID[8] = {0};
    bool          _relayOnly = false;

    LinkStatus    _status = LinkStatus::Scanning;
    int           _activePeerIdx = -1;
    String        _activePeerName = "SCANNING";

    std::vector<MeshPeerSession> _peers;
    OutboundLink                 _links[MAX_OUTBOUND_LINKS];

    NimBLEServer*         _server = nullptr;
    NimBLECharacteristic* _serverChar = nullptr;

    std::vector<NimBLEAddress> _pendingConnects;
    uint32_t _lastAnnounceMs = 0;
    uint32_t _lastScanMs = 0;

    uint32_t _txCount = 0;
    uint32_t _rxCount = 0;
    uint32_t _relayedCount = 0;
    uint32_t _dedupDroppedCount = 0;
    uint32_t _tamperCount = 0;

    MorseRxCallback _onMorseRx;
    AckRxCallback   _onAckRx;

    std::vector<InboundFrame>    _rxQueue;
    std::vector<ScheduledRelay>  _relayQueue;
    SeenPacketEntry              _seenCache[SEEN_CACHE_SIZE];
    size_t                       _seenHead = 0;
    portMUX_TYPE                 _rxMux = portMUX_INITIALIZER_UNLOCKED;

    bool sendFrameToLinks(const std::vector<uint8_t>& frame, int excludeLink = -2);
    void sendAnnouncement();
    void processPacket(const MeshPacket& pkt, int sourceLink);
    void scheduleRelay(const MeshPacket& pkt, int sourceLink);
    void flushScheduledRelays(uint32_t now);
    void processPendingConnects();

    int  findPeerIndex(const uint8_t id[8]) const;
    int  upsertPeer(const uint8_t id[8], const String& name, const uint8_t* pubKey, uint8_t ttl);
    void maybeStartHandshake(int peerIdx);
    void refreshOverallStatus();

    uint64_t computePacketDigest(const MeshPacket& pkt) const;
    bool isPacketSeenOrMark(const MeshPacket& pkt, uint32_t now);
};

} // namespace MorseMatrix
