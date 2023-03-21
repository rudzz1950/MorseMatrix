// SPDX-License-Identifier: MIT
// Copyright (c) 2023 Anirudh Bharadwaj — MorseMatrix

#pragma once

#include <Arduino.h>
#include <stdint.h>
#include <vector>

// ============================================================================
// Noise_XX_25519_ChaChaPoly_SHA256 Session Engine for MorseMatrix ESP32
// ============================================================================

namespace MorseMatrix {

struct X25519KeyPair {
    uint8_t priv[32] = {0};
    uint8_t pub[32]  = {0};
};

void generateX25519KeyPair(X25519KeyPair& kp);
void computePeerID(const uint8_t staticPub[32], uint8_t peerIdOut[8]);

class NoiseCipherState {
public:
    NoiseCipherState() = default;
    ~NoiseCipherState() { clear(); }

    void initializeKey(const uint8_t key[32], bool useExtractedNonce = false);
    bool hasKey() const { return _hasKey; }
    void clear();

    bool encryptWithAd(const uint8_t* ad, size_t adLen,
                       const uint8_t* plaintext, size_t ptLen,
                       std::vector<uint8_t>& out);

    bool decryptWithAd(const uint8_t* ad, size_t adLen,
                       const uint8_t* ciphertext, size_t ctLen,
                       std::vector<uint8_t>& out);

private:
    uint8_t  _key[32] = {0};
    bool     _hasKey = false;
    bool     _useExtractedNonce = false;
    uint64_t _nonce = 0;

    static constexpr uint64_t REPLAY_WINDOW = 1024;
    static constexpr size_t   RING_WORDS    = 32;
    uint64_t _highestNonce = 0;
    uint64_t _replayRing[RING_WORDS] = {0};

    bool isValidNonce(uint64_t n) const;
    void markNonceSeen(uint64_t n);
    static void buildNoiseIV(uint64_t n, uint8_t ivOut[12]);
};

enum class NoiseRole : uint8_t {
    Initiator = 0,
    Responder = 1
};

enum class SessionState : uint8_t {
    Idle = 0,
    Handshaking,
    Established,
    Failed
};

class NoiseXXSession {
public:
    NoiseXXSession() = default;
    ~NoiseXXSession() { reset(); }

    void reset();
    void begin(NoiseRole role, const X25519KeyPair& localStatic);

    bool writeHandshakeMessage(std::vector<uint8_t>& outMsg);
    bool readHandshakeMessage(const uint8_t* msg, size_t len);

    bool encryptTransport(const std::vector<uint8_t>& plaintext, std::vector<uint8_t>& ciphertextOut);
    bool decryptTransport(const uint8_t* ciphertext, size_t len, std::vector<uint8_t>& plaintextOut);

    SessionState state() const { return _state; }
    bool isEstablished() const { return _state == SessionState::Established; }
    bool isMyTurnToWrite() const;
    bool hasRemoteStatic() const { return _hasRemoteStatic; }
    const uint8_t* remoteStaticPub() const { return _rs; }
    uint8_t handshakeStep() const { return _step; }
    uint32_t sasCode() const { return _sasCode; }

private:
    NoiseRole    _role = NoiseRole::Initiator;
    SessionState _state = SessionState::Idle;
    uint8_t      _step = 0;

    X25519KeyPair _s;
    X25519KeyPair _e;
    uint8_t _rs[32] = {0};
    uint8_t _re[32] = {0};
    bool    _hasRemoteStatic = false;

    uint8_t _ck[32] = {0};
    uint8_t _h[32]  = {0};
    uint32_t _sasCode = 0;

    NoiseCipherState _handshakeCipher;
    NoiseCipherState _sendCipher;
    NoiseCipherState _recvCipher;

    void mixHash(const uint8_t* data, size_t len);
    void mixKey(const uint8_t* ikm, size_t len);
    bool dh(const uint8_t priv[32], const uint8_t pub[32], uint8_t sharedOut[32]);
    void splitCiphers();
    static void hkdf2(const uint8_t ck[32], const uint8_t* ikm, size_t ikmLen,
                      uint8_t out1[32], uint8_t out2[32]);
    static void hmacSha256(const uint8_t* key, size_t keyLen,
                           const uint8_t* data, size_t dataLen, uint8_t out[32]);
};

} // namespace MorseMatrix
