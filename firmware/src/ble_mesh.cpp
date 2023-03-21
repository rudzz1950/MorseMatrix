// SPDX-License-Identifier: MIT
// Copyright (c) 2023 Anirudh Bharadwaj — MorseMatrix

#include "ble_mesh.h"
#include "board_config.h"
#include "morse_codec.h"
#include <esp_random.h>
#include <string.h>

namespace MorseMatrix {

static BleMeshNode* g_node = nullptr;

class MeshServerCallbacks : public NimBLEServerCallbacks {
    void onConnect(NimBLEServer* s) override {
        if (g_node) g_node->_onCentralConnected();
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
            g_node->_handleInboundRaw(reinterpret_cast<const uint8_t*>(val.data()), val.size());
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

static void notifyCallback(NimBLERemoteCharacteristic*, uint8_t* data, size_t len, bool) {
    if (g_node && data && len > 0) {
        g_node->_handleInboundRaw(data, len);
    }
}

void BleMeshNode::begin(const String& nodeName, const X25519KeyPair& staticKey) {
    g_node = this;
    _nodeName = nodeName;
    _staticKey = staticKey;
    computePeerID(_staticKey.pub, _localPeerID);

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
    scan->start(5, false);
    _lastScanMs = millis();

    Serial.printf("[BLE] %s online | PeerID=%s | ServiceUUID=%s\n",
                  _nodeName.c_str(), localPeerIdHex().c_str(), MORSEMATRIX_SERVICE_UUID);
}

void BleMeshNode::_handleInboundRaw(const uint8_t* data, size_t len) {
    std::vector<uint8_t> copy(data, data + len);
    portENTER_CRITICAL(&_rxMux);
    if (_rxQueue.size() < 12) _rxQueue.push_back(std::move(copy));
    portEXIT_CRITICAL(&_rxMux);
}

void BleMeshNode::_onCentralConnected() {
    _peerConnected = true;
    if (_status == LinkStatus::Scanning) _status = LinkStatus::ConnectedRaw;
    _lastAnnounceMs = 0;
    Serial.println("[BLE] Peer connected to GATT Peripheral");
}

void BleMeshNode::_onCentralDisconnected() {
    _peerConnected = false;
    _hasPeer = false;
    _peerName = "SCANNING";
    _noise.reset();
    _status = LinkStatus::Scanning;
    Serial.println("[BLE] Peer disconnected; Noise session zeroized");
}

void BleMeshNode::_onScanFound(NimBLEAdvertisedDevice* dev) {
    if (_peerConnected || _shouldConnect) return;
    _targetAddr = dev->getAddress();
    _shouldConnect = true;
    NimBLEDevice::getScan()->stop();
    Serial.printf("[BLE] Found MorseMatrix peer: %s (%s)\n",
                  dev->getName().c_str(), _targetAddr.toString().c_str());
}

void BleMeshNode::connectToFoundPeer() {
    _shouldConnect = false;
    if (_peerConnected) return;

    if (!_client) {
        _client = NimBLEDevice::createClient();
    }
    if (!_client->connect(_targetAddr)) {
        Serial.println("[BLE] Connect attempt failed; resuming scan");
        return;
    }

    NimBLERemoteService* svc = _client->getService(MORSEMATRIX_SERVICE_UUID);
    if (!svc) { _client->disconnect(); return; }
    _remoteChar = svc->getCharacteristic(MORSEMATRIX_CHARACTERISTIC_UUID);
    if (!_remoteChar) { _client->disconnect(); return; }

    if (_remoteChar->canNotify()) {
        _remoteChar->subscribe(true, notifyCallback);
    }
    _peerConnected = true;
    _status = LinkStatus::ConnectedRaw;
    _lastAnnounceMs = 0;
    Serial.println("[BLE] Connected as Central to MorseMatrix peer");
}

bool BleMeshNode::sendRawFrame(const std::vector<uint8_t>& frame) {
    bool sent = false;
    if (_remoteChar && _client && _client->isConnected()) {
        sent = _remoteChar->writeValue(frame.data(), frame.size(), false);
    }
    if (_serverChar && _server && _server->getConnectedCount() > 0) {
        _serverChar->setValue(frame.data(), frame.size());
        _serverChar->notify();
        sent = true;
    }
    return sent;
}

void BleMeshNode::sendAnnouncement() {
    AnnouncementData ann;
    ann.nickname = _nodeName;
    memcpy(ann.noisePubKey, _staticKey.pub, 32);
    memcpy(ann.signingPubKey, _staticKey.pub, 32);

    MeshPacket pkt;
    pkt.version = 1;
    pkt.type = static_cast<uint8_t>(MessageType::Announce);
    pkt.ttl = 7;
    pkt.timestampMs = millis();
    pkt.hasRecipient = false;
    memcpy(pkt.senderID, _localPeerID, 8);
    pkt.payload = encodeAnnouncement(ann);

    sendRawFrame(encodeMeshPacket(pkt));
}

void BleMeshNode::maybeStartHandshake() {
    if (!_hasPeer || _noise.state() != SessionState::Idle) return;

    int cmp = memcmp(_localPeerID, _peerID, 8);
    if (cmp < 0) {
        Serial.println("[NOISE] Initiating Noise_XX_25519_ChaChaPoly_SHA256 handshake (Flight 1 -> e)");
        _noise.begin(NoiseRole::Initiator, _staticKey);
        _status = LinkStatus::Handshaking;

        std::vector<uint8_t> msg1;
        if (_noise.writeHandshakeMessage(msg1)) {
            MeshPacket pkt;
            pkt.type = static_cast<uint8_t>(MessageType::NoiseHandshake);
            pkt.timestampMs = millis();
            pkt.hasRecipient = true;
            memcpy(pkt.senderID, _localPeerID, 8);
            memcpy(pkt.recipientID, _peerID, 8);
            pkt.payload = std::move(msg1);
            sendRawFrame(encodeMeshPacket(pkt));
        }
    } else {
        Serial.println("[NOISE] Ready as Responder; awaiting peer Flight 1");
        _noise.begin(NoiseRole::Responder, _staticKey);
        _status = LinkStatus::Handshaking;
    }
}

void BleMeshNode::processPacket(const MeshPacket& pkt) {
    if (memcmp(pkt.senderID, _localPeerID, 8) == 0) return;

    if (pkt.type == static_cast<uint8_t>(MessageType::Announce)) {
        AnnouncementData ann;
        if (decodeAnnouncement(pkt.payload, ann)) {
            bool newPeer = (!_hasPeer || memcmp(_peerID, pkt.senderID, 8) != 0);
            memcpy(_peerID, pkt.senderID, 8);
            _peerName = ann.nickname;
            _hasPeer = true;
            if (newPeer) {
                Serial.printf("[MESH] Discovered peer '%s' (%s)\n",
                              _peerName.c_str(), remotePeerIdHex().c_str());
                _noise.reset();
                maybeStartHandshake();
            }
        }
        return;
    }

    if (pkt.type == static_cast<uint8_t>(MessageType::NoiseHandshake)) {
        if (pkt.hasRecipient && memcmp(pkt.recipientID, _localPeerID, 8) != 0) return;

        if (!_hasPeer) {
            memcpy(_peerID, pkt.senderID, 8);
            _hasPeer = true;
        }
        if (_noise.state() == SessionState::Idle) {
            _noise.begin(NoiseRole::Responder, _staticKey);
            _status = LinkStatus::Handshaking;
        }

        if (!_noise.readHandshakeMessage(pkt.payload.data(), pkt.payload.size())) {
            Serial.println("[NOISE] Handshake verification FAILED!");
            _tamperCount++;
            _status = LinkStatus::AuthError;
            _noise.reset();
            return;
        }

        if (_noise.isMyTurnToWrite()) {
            std::vector<uint8_t> reply;
            if (_noise.writeHandshakeMessage(reply)) {
                MeshPacket resp;
                resp.type = static_cast<uint8_t>(MessageType::NoiseHandshake);
                resp.timestampMs = millis();
                resp.hasRecipient = true;
                memcpy(resp.senderID, _localPeerID, 8);
                memcpy(resp.recipientID, _peerID, 8);
                resp.payload = std::move(reply);
                sendRawFrame(encodeMeshPacket(resp));
            }
        }

        if (_noise.isEstablished()) {
            _status = LinkStatus::EncryptedLocked;
            Serial.printf("[NOISE] E2EE LOCKED with %s | SAS=%06lu\n",
                          _peerName.c_str(), static_cast<unsigned long>(_noise.sasCode()));
        }
        return;
    }

    if (pkt.type == static_cast<uint8_t>(MessageType::NoiseEncrypted)) {
        if (pkt.hasRecipient && memcmp(pkt.recipientID, _localPeerID, 8) != 0) return;
        if (!_noise.isEstablished()) return;

        std::vector<uint8_t> plain;
        if (!_noise.decryptTransport(pkt.payload.data(), pkt.payload.size(), plain)) {
            Serial.println("[NOISE] AEAD/Replay check REJECTED tampered or replayed packet!");
            _tamperCount++;
            return;
        }
        _rxCount++;

        if (plain.empty()) return;
        if (plain[0] == static_cast<uint8_t>(NoisePayloadType::MorseMessage)) {
            MorseMessageData msg;
            if (decodeMorseNoisePayload(plain, msg)) {
                auto ackPlain = encodeMorseAckPayload(msg.msgID);
                std::vector<uint8_t> ackCt;
                if (_noise.encryptTransport(ackPlain, ackCt)) {
                    MeshPacket ackPkt;
                    ackPkt.type = static_cast<uint8_t>(MessageType::NoiseEncrypted);
                    ackPkt.timestampMs = millis();
                    ackPkt.hasRecipient = true;
                    memcpy(ackPkt.senderID, _localPeerID, 8);
                    memcpy(ackPkt.recipientID, _peerID, 8);
                    ackPkt.payload = std::move(ackCt);
                    sendRawFrame(encodeMeshPacket(ackPkt));
                }
                if (_onMorseRx) _onMorseRx(_peerName, msg);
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
    if (!_noise.isEstablished() || !_hasPeer) return false;

    MorseMessageData msg;
    esp_fill_random(msg.msgID, 8);
    if (msgIdOut) memcpy(msgIdOut, msg.msgID, 8);
    msg.morseSymbols = morseSymbols;
    msg.decodedText  = morseToText(morseSymbols);
    msg.wpm          = wpm;
    msg.flags        = flags;

    auto plain = encodeMorseNoisePayload(msg);
    std::vector<uint8_t> ct;
    if (!_noise.encryptTransport(plain, ct)) return false;

    MeshPacket pkt;
    pkt.version = 1;
    pkt.type = static_cast<uint8_t>(MessageType::NoiseEncrypted);
    pkt.ttl = 7;
    pkt.timestampMs = millis();
    pkt.hasRecipient = true;
    memcpy(pkt.senderID, _localPeerID, 8);
    memcpy(pkt.recipientID, _peerID, 8);
    pkt.payload = std::move(ct);

    auto wire = encodeMeshPacket(pkt);
    bool ok = sendRawFrame(wire);
    if (ok) {
        _txCount++;
        Serial.printf("[TX-E2EE] '%s' (%s) -> %uB padded ciphertext\n",
                      msg.decodedText.c_str(), msg.morseSymbols.c_str(),
                      static_cast<unsigned>(wire.size()));
    }
    return ok;
}

void BleMeshNode::loop() {
    if (_shouldConnect) connectToFoundPeer();

    if (_client && !_client->isConnected() && _peerConnected && _server->getConnectedCount() == 0) {
        _onCentralDisconnected();
    }

    while (true) {
        std::vector<uint8_t> frame;
        portENTER_CRITICAL(&_rxMux);
        if (!_rxQueue.empty()) {
            frame = std::move(_rxQueue.front());
            _rxQueue.erase(_rxQueue.begin());
        }
        portEXIT_CRITICAL(&_rxMux);
        if (frame.empty()) break;

        MeshPacket pkt;
        if (decodeMeshPacket(frame.data(), frame.size(), pkt)) {
            processPacket(pkt);
        }
    }

    uint32_t now = millis();
    if (_peerConnected && (now - _lastAnnounceMs) >= 4000) {
        sendAnnouncement();
        _lastAnnounceMs = now;
    }

    if (!_peerConnected && (now - _lastScanMs) >= 6500) {
        NimBLEDevice::getScan()->start(4, false);
        _lastScanMs = now;
    }
}

} // namespace MorseMatrix
