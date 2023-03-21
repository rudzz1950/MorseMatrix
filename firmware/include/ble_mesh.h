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

/// Dual-role NimBLE Mesh Node (Peripheral + Central) with Noise_XX E2EE.
class BleMeshNode {
public:
    void begin(const String& nodeName, const X25519KeyPair& staticKey);
    void loop();

    bool sendEncryptedMorse(const String& morseSymbols, uint8_t wpm, uint8_t flags, uint8_t msgIdOut[8]);

    LinkStatus status() const { return _status; }
    const String& peerName() const { return _peerName; }
    String localPeerIdHex() const { return peerIdToHex(_localPeerID); }
    String remotePeerIdHex() const { return _hasPeer ? peerIdToHex(_peerID) : String("NONE"); }
    uint32_t sessionSAS() const { return _noise.sasCode(); }
    uint32_t rxEncryptedCount() const { return _rxCount; }
    uint32_t txEncryptedCount() const { return _txCount; }
    uint32_t rejectedTamperCount() const { return _tamperCount; }

    void onMorseReceived(MorseRxCallback cb) { _onMorseRx = cb; }
    void onAckReceived(AckRxCallback cb) { _onAckRx = cb; }

    void _handleInboundRaw(const uint8_t* data, size_t len);
    void _onCentralConnected();
    void _onCentralDisconnected();
    void _onScanFound(NimBLEAdvertisedDevice* dev);

private:
    String        _nodeName;
    X25519KeyPair _staticKey;
    uint8_t       _localPeerID[8] = {0};

    bool          _hasPeer = false;
    uint8_t       _peerID[8] = {0};
    String        _peerName = "SCANNING";

    LinkStatus    _status = LinkStatus::Scanning;
    NoiseXXSession _noise;

    NimBLEServer*         _server = nullptr;
    NimBLECharacteristic* _serverChar = nullptr;
    NimBLEClient*         _client = nullptr;
    NimBLERemoteCharacteristic* _remoteChar = nullptr;

    bool                  _shouldConnect = false;
    NimBLEAddress         _targetAddr;
    bool                  _peerConnected = false;
    uint32_t              _lastAnnounceMs = 0;
    uint32_t              _lastScanMs = 0;

    uint32_t _txCount = 0;
    uint32_t _rxCount = 0;
    uint32_t _tamperCount = 0;

    MorseRxCallback _onMorseRx;
    AckRxCallback   _onAckRx;

    std::vector<std::vector<uint8_t>> _rxQueue;
    portMUX_TYPE _rxMux = portMUX_INITIALIZER_UNLOCKED;

    bool sendRawFrame(const std::vector<uint8_t>& frame);
    void sendAnnouncement();
    void processPacket(const MeshPacket& pkt);
    void maybeStartHandshake();
    void connectToFoundPeer();
};

} // namespace MorseMatrix
