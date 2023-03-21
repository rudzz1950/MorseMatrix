// SPDX-License-Identifier: MIT
// Copyright (c) 2023 Anirudh Bharadwaj — MorseMatrix

#include "ble_mesh.h"
#include "board_config.h"
#include "morse_codec.h"
#include <SHA256.h>
#include <esp_random.h>
#include <string.h>

namespace MorseMatrix {

static BleMeshNode* g_node = nullptr;

class MeshServerCallbacks : public NimBLEServerCallbacks {
    void onConnect(NimBLEServer* s) override {
        if (g_node) g_node->_onCentralConnected();
        // Keep advertising so additional mesh neighbors can attach simultaneously
        NimBLEDevice::startAdvertising();
    }
    void onDisconnect(NimBLEServer* s) override {
        if (g_node) g_node->_onCentralDisconnected();
        NimBLEDevice::startAdvertising();
    }
};

class MeshCharCallbacks : public NimBLECharacteristicCallbacks {
    void onWrite(NimBLECharacteristic* c) override {
        std::string val = c->getValue();
        if (g_node && !val.empty()) {
            g_node->_handleInboundRaw(-1, reinterpret_cast<const uint8_t*>(val.data()), val.size());
        }
    }
};

class MeshScanCallbacks : public NimBLEAdvertisedDeviceCallbacks {
    void onResult(NimBLEAdvertisedDevice* dev) override {
        if (dev->isAdvertisingService(NimBLEUUID(MORSEMATRIX_SERVICE_UUID))) {
            if (g_node) g_node->_onScanFound(dev);
        }
    }
};

static void makeNotifyCallback(int linkIdx, NimBLERemoteCharacteristic* chr) {
    chr->subscribe(true, [linkIdx](NimBLERemoteCharacteristic*, uint8_t* data, size_t len, bool) {
        if (g_node && data && len > 0) {
            g_node->_handleInboundRaw(linkIdx, data, len);
        }
    });
}

void BleMeshNode::begin(const String& nodeName, const X25519KeyPair& staticKey, bool relayOnly) {
    g_node = this;
    _nodeName = nodeName;
    _staticKey = staticKey;
    _relayOnly = relayOnly;
    computePeerID(_staticKey.pub, _localPeerID);
    memset(_seenCache, 0, sizeof(_seenCache));

    String advName = "MorseMatrix-" + _nodeName;
    NimBLEDevice::init(advName.c_str());
    NimBLEDevice::setMTU(512);
    NimBLEDevice::setPower(ESP_PWR_LVL_P9);

    _server = NimBLEDevice::createServer();
    _server->setCallbacks(new MeshServerCallbacks());

    NimBLEService* svc = _server->createService(MORSEMATRIX_SERVICE_UUID);
    _serverChar = svc->createCharacteristic(
        MORSEMATRIX_CHARACTERISTIC_UUID,
        NIMBLE_PROPERTY::READ | NIMBLE_PROPERTY::WRITE |
        NIMBLE_PROPERTY::WRITE_NR | NIMBLE_PROPERTY::NOTIFY
    );
    _serverChar->setCallbacks(new MeshCharCallbacks());
    svc->start();

    NimBLEAdvertising* adv = NimBLEDevice::getAdvertising();
    adv->addServiceUUID(MORSEMATRIX_SERVICE_UUID);
    adv->setScanResponse(true);
    adv->start();

    NimBLEScan* scan = NimBLEDevice::getScan();
    scan->setAdvertisedDeviceCallbacks(new MeshScanCallbacks(), false);
    scan->setActiveScan(true);
    scan->setInterval(97);
    scan->setWindow(49);
    scan->start(4, false);
    _lastScanMs = millis();

    Serial.printf("[MESH] %s online (%s) | PeerID=%s | ServiceUUID=%s\n",
                  _nodeName.c_str(), _relayOnly ? "BLIND-RELAY" : "END-NODE",
                  localPeerIdHex().c_str(), MORSEMATRIX_SERVICE_UUID);
}

void BleMeshNode::_handleInboundRaw(int sourceLink, const uint8_t* data, size_t len) {
    InboundFrame f;
    f.sourceLink = sourceLink;
    f.data.assign(data, data + len);
    portENTER_CRITICAL(&_rxMux);
    if (_rxQueue.size() < 24) _rxQueue.push_back(std::move(f));
    portEXIT_CRITICAL(&_rxMux);
}

void BleMeshNode::_onCentralConnected() {
    _lastAnnounceMs = 0; // Immediately announce presence on new neighbor link
    refreshOverallStatus();
    Serial.printf("[MESH] Inbound peer attached (total links=%u)\n",
                  static_cast<unsigned>(connectedLinkCount()));
}

void BleMeshNode::_onCentralDisconnected() {
    refreshOverallStatus();
    Serial.printf("[MESH] Inbound peer detached (total links=%u)\n",
                  static_cast<unsigned>(connectedLinkCount()));
}

void BleMeshNode::_onScanFound(NimBLEAdvertisedDevice* dev) {
    NimBLEAddress addr = dev->getAddress();
    // Skip if already connected or queued
    for (size_t i = 0; i < MAX_OUTBOUND_LINKS; ++i) {
        if (_links[i].connected && _links[i].addr == addr) return;
    }
    for (const auto& q : _pendingConnects) {
        if (q == addr) return;
    }
    if (_pendingConnects.size() < MAX_OUTBOUND_LINKS) {
        _pendingConnects.push_back(addr);
        Serial.printf("[MESH] Discovered BLE neighbor: %s (%s)\n",
                      dev->getName().c_str(), addr.toString().c_str());
    }
}

void BleMeshNode::processPendingConnects() {
    if (_pendingConnects.empty()) return;

    int freeSlot = -1;
    for (size_t i = 0; i < MAX_OUTBOUND_LINKS; ++i) {
        if (!_links[i].connected) { freeSlot = static_cast<int>(i); break; }
    }
    if (freeSlot < 0) {
        _pendingConnects.clear();
        return;
    }

    NimBLEAddress target = _pendingConnects.front();
    _pendingConnects.erase(_pendingConnects.begin());

    OutboundLink& link = _links[freeSlot];
    if (!link.client) {
        link.client = NimBLEDevice::createClient();
    }
    if (!link.client->connect(target)) {
        Serial.printf("[MESH] Outbound link %d connect failed (%s)\n",
                      freeSlot, target.toString().c_str());
        return;
    }

    NimBLERemoteService* svc = link.client->getService(MORSEMATRIX_SERVICE_UUID);
    if (!svc) { link.client->disconnect(); return; }
    link.remoteChar = svc->getCharacteristic(MORSEMATRIX_CHARACTERISTIC_UUID);
    if (!link.remoteChar) { link.client->disconnect(); return; }

    if (link.remoteChar->canNotify()) {
        makeNotifyCallback(freeSlot, link.remoteChar);
    }
    link.addr = target;
    link.connected = true;
    _lastAnnounceMs = 0;
    refreshOverallStatus();
    Serial.printf("[MESH] Outbound link %d connected to %s (total links=%u)\n",
                  freeSlot, target.toString().c_str(), static_cast<unsigned>(connectedLinkCount()));
}

size_t BleMeshNode::connectedLinkCount() const {
    size_t count = (_server) ? _server->getConnectedCount() : 0;
    for (size_t i = 0; i < MAX_OUTBOUND_LINKS; ++i) {
        if (_links[i].connected && _links[i].client && _links[i].client->isConnected()) {
            count++;
        }
    }
    return count;
}

bool BleMeshNode::sendFrameToLinks(const std::vector<uint8_t>& frame, int excludeLink) {
    bool sentAny = false;
    // Outbound Central links (split horizon: skip excludeLink)
    for (size_t i = 0; i < MAX_OUTBOUND_LINKS; ++i) {
        if (static_cast<int>(i) == excludeLink) continue;
        if (_links[i].connected && _links[i].remoteChar &&
            _links[i].client && _links[i].client->isConnected()) {
            if (_links[i].remoteChar->writeValue(frame.data(), frame.size(), false)) {
                sentAny = true;
            }
        }
    }
    // Inbound Peripheral subscribers (split horizon: skip when frame came from Peripheral write)
    if (excludeLink != -1 && _serverChar && _server && _server->getConnectedCount() > 0) {
        _serverChar->setValue(frame.data(), frame.size());
        _serverChar->notify();
        sentAny = true;
    }
    return sentAny;
}

uint64_t BleMeshNode::computePacketDigest(const MeshPacket& pkt) const {
    // Exclude TTL so relayed copies with decremented TTL still deduplicate cleanly!
    SHA256 sha;
    uint8_t digest[32];
    sha.reset();
    sha.update(pkt.senderID, 8);
    if (pkt.hasRecipient) sha.update(pkt.recipientID, 8);
    sha.update(&pkt.type, 1);
    sha.update(reinterpret_cast<const uint8_t*>(&pkt.timestampMs), sizeof(pkt.timestampMs));
    if (!pkt.payload.empty()) sha.update(pkt.payload.data(), pkt.payload.size());
    sha.finalize(digest, 32);

    uint64_t key = 0;
    for (int i = 0; i < 8; ++i) key = (key << 8) | digest[i];
    return key;
}

bool BleMeshNode::isPacketSeenOrMark(const MeshPacket& pkt, uint32_t now) {
    uint64_t d = computePacketDigest(pkt);
    for (size_t i = 0; i < SEEN_CACHE_SIZE; ++i) {
        if (_seenCache[i].digest == d && _seenCache[i].seenAtMs > 0 &&
            (now - _seenCache[i].seenAtMs) < SEEN_EXPIRY_MS) {
            return true;
        }
    }
    _seenCache[_seenHead].digest = d;
    _seenCache[_seenHead].seenAtMs = now ? now : 1;
    _seenHead = (_seenHead + 1) % SEEN_CACHE_SIZE;
    return false;
}

void BleMeshNode::scheduleRelay(const MeshPacket& pkt, int sourceLink) {
    if (pkt.ttl <= 1 || connectedLinkCount() == 0) return;

    MeshPacket fwd = pkt;
    fwd.ttl = pkt.ttl - 1;

    ScheduledRelay r;
    r.excludeLink = sourceLink;
    // Tight randomized jitter (15..65 ms) prevents simultaneous BLE relay collisions
    r.sendAtMs = millis() + 15 + (esp_random() % 50);
    r.frame = encodeMeshPacket(fwd);
    if (_relayQueue.size() < 24) {
        _relayQueue.push_back(std::move(r));
    }
}

void BleMeshNode::flushScheduledRelays(uint32_t now) {
    for (auto it = _relayQueue.begin(); it != _relayQueue.end(); ) {
        if (static_cast<int32_t>(now - it->sendAtMs) >= 0) {
            if (sendFrameToLinks(it->frame, it->excludeLink)) {
                _relayedCount++;
                Serial.printf("[RELAY] Forwarded opaque %uB packet (split-horizon excl=%d, total=%lu)\n",
                              static_cast<unsigned>(it->frame.size()), it->excludeLink,
                              static_cast<unsigned long>(_relayedCount));
            }
            it = _relayQueue.erase(it);
        } else {
            ++it;
        }
    }
}

int BleMeshNode::findPeerIndex(const uint8_t id[8]) const {
    for (size_t i = 0; i < _peers.size(); ++i) {
        if (memcmp(_peers[i].peerID, id, 8) == 0) return static_cast<int>(i);
    }
    return -1;
}

int BleMeshNode::upsertPeer(const uint8_t id[8], const String& name, const uint8_t* pubKey, uint8_t ttl) {
    int idx = findPeerIndex(id);
    if (idx >= 0) {
        _peers[idx].lastSeenMs = millis();
        _peers[idx].lastObservedTTL = ttl;
        if (name.length() > 0) _peers[idx].nickname = name;
        if (pubKey) memcpy(_peers[idx].staticPub, pubKey, 32);
        return idx;
    }
    if (_peers.size() >= MAX_MESH_PEERS) {
        // Evict oldest non-established peer
        _peers.erase(_peers.begin());
        if (_activePeerIdx > 0) _activePeerIdx--;
    }
    MeshPeerSession p;
    memcpy(p.peerID, id, 8);
    p.nickname = name.length() > 0 ? name : peerIdToHex(id).substring(0, 6);
    if (pubKey) memcpy(p.staticPub, pubKey, 32);
    p.lastObservedTTL = ttl;
    p.lastSeenMs = millis();
    _peers.push_back(std::move(p));
    return static_cast<int>(_peers.size() - 1);
}

void BleMeshNode::refreshOverallStatus() {
    if (_activePeerIdx >= 0 && _activePeerIdx < static_cast<int>(_peers.size())) {
        const auto& p = _peers[_activePeerIdx];
        _activePeerName = p.nickname;
        if (p.noise.isEstablished()) {
            _status = LinkStatus::EncryptedLocked;
            return;
        }
        if (p.noise.state() == SessionState::Handshaking) {
            _status = LinkStatus::Handshaking;
            return;
        }
    }
    _status = (connectedLinkCount() > 0) ? LinkStatus::ConnectedRaw : LinkStatus::Scanning;
}

void BleMeshNode::sendAnnouncement() {
    AnnouncementData ann;
    ann.nickname = _nodeName;
    memcpy(ann.noisePubKey, _staticKey.pub, 32);
    memcpy(ann.signingPubKey, _staticKey.pub, 32);

    MeshPacket pkt;
    pkt.version = 1;
    pkt.type = static_cast<uint8_t>(MessageType::Announce);
    pkt.ttl = DEFAULT_ORIGIN_TTL;
    pkt.timestampMs = millis();
    pkt.hasRecipient = false;
    memcpy(pkt.senderID, _localPeerID, 8);
    pkt.payload = encodeAnnouncement(ann);

    isPacketSeenOrMark(pkt, millis());
    sendFrameToLinks(encodeMeshPacket(pkt), -2);
}

void BleMeshNode::maybeStartHandshake(int peerIdx) {
    if (_relayOnly || peerIdx < 0 || peerIdx >= static_cast<int>(_peers.size())) return;
    MeshPeerSession& peer = _peers[peerIdx];
    // Skip handshake with dedicated blind relay nodes
    if (peer.nickname.startsWith("RELAY")) return;
    if (peer.noise.state() != SessionState::Idle) return;

    int cmp = memcmp(_localPeerID, peer.peerID, 8);
    if (cmp < 0) {
        Serial.printf("[NOISE] Initiating multi-hop Noise_XX handshake with %s (%s)\n",
                      peer.nickname.c_str(), peerIdToHex(peer.peerID).c_str());
        peer.noise.begin(NoiseRole::Initiator, _staticKey);
        _activePeerIdx = peerIdx;
        refreshOverallStatus();

        std::vector<uint8_t> msg1;
        if (peer.noise.writeHandshakeMessage(msg1)) {
            MeshPacket pkt;
            pkt.type = static_cast<uint8_t>(MessageType::NoiseHandshake);
            pkt.ttl = DEFAULT_ORIGIN_TTL;
            pkt.timestampMs = millis();
            pkt.hasRecipient = true;
            memcpy(pkt.senderID, _localPeerID, 8);
            memcpy(pkt.recipientID, peer.peerID, 8);
            pkt.payload = std::move(msg1);
            isPacketSeenOrMark(pkt, millis());
            sendFrameToLinks(encodeMeshPacket(pkt), -2);
        }
    } else {
        Serial.printf("[NOISE] Ready as Responder for %s; awaiting Flight 1\n",
                      peer.nickname.c_str());
        peer.noise.begin(NoiseRole::Responder, _staticKey);
        _activePeerIdx = peerIdx;
        refreshOverallStatus();
    }
}

void BleMeshNode::processPacket(const MeshPacket& pkt, int sourceLink) {
    if (memcmp(pkt.senderID, _localPeerID, 8) == 0) return; // Ignore own echoed packet

    uint32_t now = millis();
    if (isPacketSeenOrMark(pkt, now)) {
        _dedupDroppedCount++;
        return; // Drop duplicate flood frame
    }

    // 1. Broadcast Announce: learn peer (direct OR multi-hop) AND flood-relay with TTL-1
    if (pkt.type == static_cast<uint8_t>(MessageType::Announce)) {
        AnnouncementData ann;
        if (decodeAnnouncement(pkt.payload, ann)) {
            bool isNew = (findPeerIndex(pkt.senderID) < 0);
            int idx = upsertPeer(pkt.senderID, ann.nickname, ann.noisePubKey, pkt.ttl);
            uint8_t hops = (DEFAULT_ORIGIN_TTL >= pkt.ttl) ? (DEFAULT_ORIGIN_TTL - pkt.ttl + 1) : 1;
            if (isNew) {
                Serial.printf("[MESH] Discovered peer '%s' (%s) at %u hop(s)\n",
                              ann.nickname.c_str(), peerIdToHex(pkt.senderID).c_str(), hops);
                maybeStartHandshake(idx);
            }
        }
        scheduleRelay(pkt, sourceLink);
        return;
    }

    // 2. Directed Packet NOT addressed to us -> Blind Multi-Hop Relay (never decrypts!)
    if (pkt.hasRecipient && memcmp(pkt.recipientID, _localPeerID, 8) != 0) {
        scheduleRelay(pkt, sourceLink);
        return;
    }

    // 3. Directed Noise Handshake addressed to us (works over 1..7 hops!)
    if (pkt.type == static_cast<uint8_t>(MessageType::NoiseHandshake)) {
        if (_relayOnly) return;
        int idx = upsertPeer(pkt.senderID, "", nullptr, pkt.ttl);
        MeshPeerSession& peer = _peers[idx];

        if (peer.noise.state() == SessionState::Idle) {
            peer.noise.begin(NoiseRole::Responder, _staticKey);
            _activePeerIdx = idx;
            refreshOverallStatus();
        }

        if (!peer.noise.readHandshakeMessage(pkt.payload.data(), pkt.payload.size())) {
            Serial.println("[NOISE] Handshake verification FAILED!");
            _tamperCount++;
            _status = LinkStatus::AuthError;
            peer.noise.reset();
            return;
        }

        if (peer.noise.isMyTurnToWrite()) {
            std::vector<uint8_t> reply;
            if (peer.noise.writeHandshakeMessage(reply)) {
                MeshPacket resp;
                resp.type = static_cast<uint8_t>(MessageType::NoiseHandshake);
                resp.ttl = DEFAULT_ORIGIN_TTL;
                resp.timestampMs = millis();
                resp.hasRecipient = true;
                memcpy(resp.senderID, _localPeerID, 8);
                memcpy(resp.recipientID, peer.peerID, 8);
                resp.payload = std::move(reply);
                isPacketSeenOrMark(resp, millis());
                sendFrameToLinks(encodeMeshPacket(resp), -2);
            }
        }

        if (peer.noise.isEstablished()) {
            _activePeerIdx = idx;
            refreshOverallStatus();
            Serial.printf("[NOISE] E2EE LOCKED with %s (%u hop) | SAS=%06lu\n",
                          peer.nickname.c_str(), activePeerHops(),
                          static_cast<unsigned long>(peer.noise.sasCode()));
        }
        return;
    }

    // 4. Directed Noise Encrypted payload addressed to us (MorseMessage 0x30 / MorseAck 0x31)
    if (pkt.type == static_cast<uint8_t>(MessageType::NoiseEncrypted)) {
        if (_relayOnly) return;
        int idx = findPeerIndex(pkt.senderID);
        if (idx < 0 || !_peers[idx].noise.isEstablished()) return;
        MeshPeerSession& peer = _peers[idx];

        std::vector<uint8_t> plain;
        if (!peer.noise.decryptTransport(pkt.payload.data(), pkt.payload.size(), plain)) {
            Serial.println("[NOISE] AEAD/Replay check REJECTED tampered or replayed packet!");
            _tamperCount++;
            return;
        }
        _rxCount++;
        peer.lastObservedTTL = pkt.ttl;

        if (plain.empty()) return;
        if (plain[0] == static_cast<uint8_t>(NoisePayloadType::MorseMessage)) {
            MorseMessageData msg;
            if (decodeMorseNoisePayload(plain, msg)) {
                auto ackPlain = encodeMorseAckPayload(msg.msgID);
                std::vector<uint8_t> ackCt;
                if (peer.noise.encryptTransport(ackPlain, ackCt)) {
                    MeshPacket ackPkt;
                    ackPkt.type = static_cast<uint8_t>(MessageType::NoiseEncrypted);
                    ackPkt.ttl = DEFAULT_ORIGIN_TTL;
                    ackPkt.timestampMs = millis();
                    ackPkt.hasRecipient = true;
                    memcpy(ackPkt.senderID, _localPeerID, 8);
                    memcpy(ackPkt.recipientID, peer.peerID, 8);
                    ackPkt.payload = std::move(ackCt);
                    isPacketSeenOrMark(ackPkt, millis());
                    sendFrameToLinks(encodeMeshPacket(ackPkt), -2);
                }
                if (_onMorseRx) _onMorseRx(peer.nickname, msg);
            }
        } else if (plain[0] == static_cast<uint8_t>(NoisePayloadType::MorseAck)) {
            uint8_t ackId[8];
            if (decodeMorseAckPayload(plain, ackId) && _onAckRx) {
                _onAckRx(ackId);
            }
        }
    }
}

bool BleMeshNode::sendEncryptedMorse(const String& morseSymbols, uint8_t wpm,
                                     uint8_t flags, uint8_t msgIdOut[8]) {
    if (_activePeerIdx < 0 || _activePeerIdx >= static_cast<int>(_peers.size())) return false;
    MeshPeerSession& peer = _peers[_activePeerIdx];
    if (!peer.noise.isEstablished()) return false;

    MorseMessageData msg;
    esp_fill_random(msg.msgID, 8);
    if (msgIdOut) memcpy(msgIdOut, msg.msgID, 8);
    msg.morseSymbols = morseSymbols;
    msg.decodedText  = morseToText(morseSymbols);
    msg.wpm          = wpm;
    msg.flags        = flags;

    auto plain = encodeMorseNoisePayload(msg);
    std::vector<uint8_t> ct;
    if (!peer.noise.encryptTransport(plain, ct)) return false;

    MeshPacket pkt;
    pkt.version = 1;
    pkt.type = static_cast<uint8_t>(MessageType::NoiseEncrypted);
    pkt.ttl = DEFAULT_ORIGIN_TTL;
    pkt.timestampMs = millis();
    pkt.hasRecipient = true;
    memcpy(pkt.senderID, _localPeerID, 8);
    memcpy(pkt.recipientID, peer.peerID, 8);
    pkt.payload = std::move(ct);

    isPacketSeenOrMark(pkt, millis());
    auto wire = encodeMeshPacket(pkt);
    bool ok = sendFrameToLinks(wire, -2);
    if (ok) {
        _txCount++;
        Serial.printf("[TX-E2EE] To %s (%u hop) | '%s' -> %uB padded ciphertext\n",
                      peer.nickname.c_str(), activePeerHops(),
                      msg.decodedText.c_str(), static_cast<unsigned>(wire.size()));
    }
    return ok;
}

String BleMeshNode::remotePeerIdHex() const {
    if (_activePeerIdx < 0 || _activePeerIdx >= static_cast<int>(_peers.size())) return String("NONE");
    return peerIdToHex(_peers[_activePeerIdx].peerID);
}

uint32_t BleMeshNode::sessionSAS() const {
    if (_activePeerIdx < 0 || _activePeerIdx >= static_cast<int>(_peers.size())) return 0;
    return _peers[_activePeerIdx].noise.sasCode();
}

uint8_t BleMeshNode::activePeerHops() const {
    if (_activePeerIdx < 0 || _activePeerIdx >= static_cast<int>(_peers.size())) return 0;
    uint8_t ttl = _peers[_activePeerIdx].lastObservedTTL;
    return (DEFAULT_ORIGIN_TTL >= ttl) ? (DEFAULT_ORIGIN_TTL - ttl + 1) : 1;
}

bool BleMeshNode::selectPeerByName(const String& nickname) {
    for (size_t i = 0; i < _peers.size(); ++i) {
        if (_peers[i].nickname.equalsIgnoreCase(nickname)) {
            _activePeerIdx = static_cast<int>(i);
            refreshOverallStatus();
            Serial.printf("[MESH] Active peer switched to %s (%s)\n",
                          _peers[i].nickname.c_str(), peerIdToHex(_peers[i].peerID).c_str());
            return true;
        }
    }
    return false;
}

void BleMeshNode::listPeersToSerial() const {
    Serial.printf("[MESH] Known peers (%u):\n", static_cast<unsigned>(_peers.size()));
    for (size_t i = 0; i < _peers.size(); ++i) {
        const auto& p = _peers[i];
        uint8_t hops = (DEFAULT_ORIGIN_TTL >= p.lastObservedTTL) ? (DEFAULT_ORIGIN_TTL - p.lastObservedTTL + 1) : 1;
        Serial.printf("  %s %s (%s) | hops=%u | e2ee=%s\n",
                      (static_cast<int>(i) == _activePeerIdx) ? "*" : "-",
                      p.nickname.c_str(), peerIdToHex(p.peerID).c_str(),
                      hops, p.noise.isEstablished() ? "LOCKED" : "PENDING");
    }
}

void BleMeshNode::loop() {
    // Reap dropped outbound links
    for (size_t i = 0; i < MAX_OUTBOUND_LINKS; ++i) {
        if (_links[i].connected && (!_links[i].client || !_links[i].client->isConnected())) {
            _links[i].connected = false;
            _links[i].remoteChar = nullptr;
            refreshOverallStatus();
            Serial.printf("[MESH] Outbound link %u disconnected\n", static_cast<unsigned>(i));
        }
    }

    processPendingConnects();

    // Drain inbound BLE RX queue safely
    while (true) {
        InboundFrame f;
        bool hasFrame = false;
        portENTER_CRITICAL(&_rxMux);
        if (!_rxQueue.empty()) {
            f = std::move(_rxQueue.front());
            _rxQueue.erase(_rxQueue.begin());
            hasFrame = true;
        }
        portEXIT_CRITICAL(&_rxMux);
        if (!hasFrame) break;

        MeshPacket pkt;
        if (decodeMeshPacket(f.data.data(), f.data.size(), pkt)) {
            processPacket(pkt, f.sourceLink);
        }
    }

    uint32_t now = millis();
    flushScheduledRelays(now);

    if (connectedLinkCount() > 0 && (now - _lastAnnounceMs) >= 4500) {
        sendAnnouncement();
        _lastAnnounceMs = now;
    }

    // Keep scanning periodically while we have free outbound mesh link slots
    if (connectedLinkCount() < MAX_OUTBOUND_LINKS && (now - _lastScanMs) >= 7000) {
        NimBLEDevice::getScan()->start(3, false);
        _lastScanMs = now;
    }
}

} // namespace MorseMatrix
