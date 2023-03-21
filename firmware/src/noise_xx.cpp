// SPDX-License-Identifier: MIT
// Copyright (c) 2023 Anirudh Bharadwaj — MorseMatrix

#include "noise_xx.h"

#include <ChaChaPoly.h>
#include <Curve25519.h>
#include <SHA256.h>
#include <esp_random.h>
#include <string.h>

namespace MorseMatrix {

static void secureZero(void* ptr, size_t len) {
    volatile uint8_t* p = static_cast<volatile uint8_t*>(ptr);
    while (len--) *p++ = 0;
}

void generateX25519KeyPair(X25519KeyPair& kp) {
    esp_fill_random(kp.priv, 32);
    kp.priv[0] &= 248;
    kp.priv[31] &= 127;
    kp.priv[31] |= 64;
    uint8_t basepoint[32] = {0};
    basepoint[0] = 9;
    uint8_t privCopy[32];
    memcpy(privCopy, kp.priv, 32);
    memcpy(kp.pub, basepoint, 32);
    Curve25519::eval(kp.pub, privCopy, basepoint);
    secureZero(privCopy, sizeof(privCopy));
}

void computePeerID(const uint8_t staticPub[32], uint8_t peerIdOut[8]) {
    SHA256 sha;
    uint8_t digest[32];
    sha.reset();
    sha.update(staticPub, 32);
    sha.finalize(digest, 32);
    memcpy(peerIdOut, digest, 8);
}

void NoiseCipherState::initializeKey(const uint8_t key[32], bool useExtractedNonce) {
    memcpy(_key, key, 32);
    _hasKey = true;
    _useExtractedNonce = useExtractedNonce;
    _nonce = 0;
    _highestNonce = 0;
    memset(_replayRing, 0, sizeof(_replayRing));
}

void NoiseCipherState::clear() {
    secureZero(_key, sizeof(_key));
    _hasKey = false;
    _nonce = 0;
    _highestNonce = 0;
    memset(_replayRing, 0, sizeof(_replayRing));
}

void NoiseCipherState::buildNoiseIV(uint64_t n, uint8_t ivOut[12]) {
    ivOut[0] = 0; ivOut[1] = 0; ivOut[2] = 0; ivOut[3] = 0;
    for (int i = 0; i < 8; ++i) {
        ivOut[4 + i] = static_cast<uint8_t>((n >> (i * 8)) & 0xFF);
    }
}

bool NoiseCipherState::isValidNonce(uint64_t n) const {
    if (_highestNonce >= REPLAY_WINDOW && n <= (_highestNonce - REPLAY_WINDOW)) {
        return false;
    }
    if (n > _highestNonce) return true;
    size_t wordIdx = static_cast<size_t>((n >> 6) & (RING_WORDS - 1));
    uint64_t mask = uint64_t(1) << (n & 63);
    return (_replayRing[wordIdx] & mask) == 0;
}

void NoiseCipherState::markNonceSeen(uint64_t n) {
    if (n > _highestNonce) {
        uint64_t oldWord = _highestNonce >> 6;
        uint64_t newWord = n >> 6;
        uint64_t delta = newWord - oldWord;
        if (delta >= RING_WORDS) {
            memset(_replayRing, 0, sizeof(_replayRing));
        } else {
            for (uint64_t w = oldWord + 1; w <= newWord; ++w) {
                _replayRing[w & (RING_WORDS - 1)] = 0;
            }
        }
        _highestNonce = n;
    }
    size_t slot = static_cast<size_t>((n >> 6) & (RING_WORDS - 1));
    _replayRing[slot] |= (uint64_t(1) << (n & 63));
}

bool NoiseCipherState::encryptWithAd(const uint8_t* ad, size_t adLen,
                                     const uint8_t* plaintext, size_t ptLen,
                                     std::vector<uint8_t>& out) {
    if (!_hasKey || _nonce >= 0xFFFFFFFEULL) return false;

    uint64_t currentNonce = _nonce++;
    uint8_t iv[12];
    buildNoiseIV(currentNonce, iv);

    ChaChaPoly aead;
    aead.clear();
    if (!aead.setKey(_key, 32)) return false;
    if (!aead.setIV(iv, 12)) return false;
    if (ad && adLen > 0) aead.addAuthData(ad, adLen);

    size_t prefixLen = _useExtractedNonce ? 4 : 0;
    out.resize(prefixLen + ptLen + 16);

    if (_useExtractedNonce) {
        out[0] = static_cast<uint8_t>((currentNonce >> 24) & 0xFF);
        out[1] = static_cast<uint8_t>((currentNonce >> 16) & 0xFF);
        out[2] = static_cast<uint8_t>((currentNonce >> 8) & 0xFF);
        out[3] = static_cast<uint8_t>(currentNonce & 0xFF);
    }

    if (ptLen > 0) {
        aead.encrypt(&out[prefixLen], plaintext, ptLen);
    }
    aead.computeTag(&out[prefixLen + ptLen], 16);
    aead.clear();
    return true;
}

bool NoiseCipherState::decryptWithAd(const uint8_t* ad, size_t adLen,
                                     const uint8_t* ciphertext, size_t ctLen,
                                     std::vector<uint8_t>& out) {
    if (!_hasKey) return false;

    uint64_t decNonce = _nonce;
    const uint8_t* body = ciphertext;
    size_t bodyLen = ctLen;

    if (_useExtractedNonce) {
        if (ctLen < 20) return false;
        decNonce = (uint64_t(ciphertext[0]) << 24) |
                   (uint64_t(ciphertext[1]) << 16) |
                   (uint64_t(ciphertext[2]) << 8)  |
                   uint64_t(ciphertext[3]);
        if (!isValidNonce(decNonce)) return false;
        body = ciphertext + 4;
        bodyLen = ctLen - 4;
    } else {
        if (ctLen < 16) return false;
    }

    size_t ptLen = bodyLen - 16;
    uint8_t iv[12];
    buildNoiseIV(decNonce, iv);

    ChaChaPoly aead;
    aead.clear();
    if (!aead.setKey(_key, 32)) return false;
    if (!aead.setIV(iv, 12)) return false;
    if (ad && adLen > 0) aead.addAuthData(ad, adLen);

    out.resize(ptLen);
    if (ptLen > 0) {
        aead.decrypt(out.data(), body, ptLen);
    }
    bool ok = aead.checkTag(body + ptLen, 16);
    aead.clear();

    if (!ok) {
        out.clear();
        return false;
    }

    if (_useExtractedNonce) {
        markNonceSeen(decNonce);
    } else {
        _nonce++;
    }
    return true;
}

void NoiseXXSession::reset() {
    _state = SessionState::Idle;
    _step = 0;
    _hasRemoteStatic = false;
    _sasCode = 0;
    secureZero(&_e, sizeof(_e));
    secureZero(_rs, sizeof(_rs));
    secureZero(_re, sizeof(_re));
    secureZero(_ck, sizeof(_ck));
    secureZero(_h, sizeof(_h));
    _handshakeCipher.clear();
    _sendCipher.clear();
    _recvCipher.clear();
}

void NoiseXXSession::begin(NoiseRole role, const X25519KeyPair& localStatic) {
    reset();
    _role = role;
    _s = localStatic;
    _state = SessionState::Handshaking;
    _step = 0;

    static const char PROTO_NAME[32] = {
        'N','o','i','s','e','_','X','X','_','2','5','5','1','9','_','C',
        'h','a','C','h','a','P','o','l','y','_','S','H','A','2','5','6'
    };
    memcpy(_h, PROTO_NAME, 32);
    memcpy(_ck, PROTO_NAME, 32);
    mixHash(nullptr, 0);
}

bool NoiseXXSession::isMyTurnToWrite() const {
    if (_state != SessionState::Handshaking) return false;
    if (_role == NoiseRole::Initiator) return (_step == 0 || _step == 2);
    return (_step == 1);
}

void NoiseXXSession::mixHash(const uint8_t* data, size_t len) {
    SHA256 sha;
    sha.reset();
    sha.update(_h, 32);
    if (data && len > 0) sha.update(data, len);
    sha.finalize(_h, 32);
}

void NoiseXXSession::hmacSha256(const uint8_t* key, size_t keyLen,
                                const uint8_t* data, size_t dataLen, uint8_t out[32]) {
    SHA256 sha;
    sha.resetHMAC(key, keyLen);
    if (data && dataLen > 0) sha.update(data, dataLen);
    sha.finalizeHMAC(key, keyLen, out, 32);
}

void NoiseXXSession::hkdf2(const uint8_t ck[32], const uint8_t* ikm, size_t ikmLen,
                           uint8_t out1[32], uint8_t out2[32]) {
    uint8_t tempKey[32];
    hmacSha256(ck, 32, ikm, ikmLen, tempKey);

    uint8_t c1 = 0x01;
    hmacSha256(tempKey, 32, &c1, 1, out1);

    uint8_t in2[33];
    memcpy(in2, out1, 32);
    in2[32] = 0x02;
    hmacSha256(tempKey, 32, in2, 33, out2);

    secureZero(tempKey, sizeof(tempKey));
    secureZero(in2, sizeof(in2));
}

void NoiseXXSession::mixKey(const uint8_t* ikm, size_t len) {
    uint8_t newCk[32], tempK[32];
    hkdf2(_ck, ikm, len, newCk, tempK);
    memcpy(_ck, newCk, 32);
    _handshakeCipher.initializeKey(tempK, false);
    secureZero(newCk, sizeof(newCk));
    secureZero(tempK, sizeof(tempK));
}

bool NoiseXXSession::dh(const uint8_t priv[32], const uint8_t pub[32], uint8_t sharedOut[32]) {
    uint8_t pCopy[32];
    memcpy(pCopy, priv, 32);
    bool ok = Curve25519::eval(sharedOut, pCopy, pub);
    secureZero(pCopy, sizeof(pCopy));
    uint8_t acc = 0;
    for (int i = 0; i < 32; ++i) acc |= sharedOut[i];
    return ok && (acc != 0);
}

void NoiseXXSession::splitCiphers() {
    uint8_t k1[32], k2[32];
    hkdf2(_ck, nullptr, 0, k1, k2);

    if (_role == NoiseRole::Initiator) {
        _sendCipher.initializeKey(k1, true);
        _recvCipher.initializeKey(k2, true);
    } else {
        _sendCipher.initializeKey(k2, true);
        _recvCipher.initializeKey(k1, true);
    }

    uint32_t raw = (uint32_t(_h[0]) << 24) | (uint32_t(_h[1]) << 16) |
                   (uint32_t(_h[2]) << 8)  | uint32_t(_h[3]);
    _sasCode = raw % 1000000UL;

    secureZero(k1, sizeof(k1));
    secureZero(k2, sizeof(k2));
    secureZero(_ck, sizeof(_ck));
    secureZero(&_e, sizeof(_e));
    _handshakeCipher.clear();
    _state = SessionState::Established;
}

bool NoiseXXSession::writeHandshakeMessage(std::vector<uint8_t>& outMsg) {
    if (!isMyTurnToWrite()) return false;
    outMsg.clear();

    if (_step == 0 && _role == NoiseRole::Initiator) {
        generateX25519KeyPair(_e);
        outMsg.insert(outMsg.end(), _e.pub, _e.pub + 32);
        mixHash(_e.pub, 32);
        mixHash(nullptr, 0);
        _step = 1;
        return true;
    }

    if (_step == 1 && _role == NoiseRole::Responder) {
        generateX25519KeyPair(_e);
        outMsg.insert(outMsg.end(), _e.pub, _e.pub + 32);
        mixHash(_e.pub, 32);

        uint8_t shared[32];
        if (!dh(_e.priv, _re, shared)) { _state = SessionState::Failed; return false; }
        mixKey(shared, 32);

        std::vector<uint8_t> encS;
        if (!_handshakeCipher.encryptWithAd(_h, 32, _s.pub, 32, encS)) { _state = SessionState::Failed; return false; }
        mixHash(encS.data(), encS.size());
        outMsg.insert(outMsg.end(), encS.begin(), encS.end());

        if (!dh(_s.priv, _re, shared)) { _state = SessionState::Failed; return false; }
        mixKey(shared, 32);
        secureZero(shared, sizeof(shared));

        std::vector<uint8_t> encPay;
        if (!_handshakeCipher.encryptWithAd(_h, 32, nullptr, 0, encPay)) { _state = SessionState::Failed; return false; }
        mixHash(encPay.data(), encPay.size());
        outMsg.insert(outMsg.end(), encPay.begin(), encPay.end());

        _step = 2;
        return true;
    }

    if (_step == 2 && _role == NoiseRole::Initiator) {
        std::vector<uint8_t> encS;
        if (!_handshakeCipher.encryptWithAd(_h, 32, _s.pub, 32, encS)) { _state = SessionState::Failed; return false; }
        mixHash(encS.data(), encS.size());
        outMsg.insert(outMsg.end(), encS.begin(), encS.end());

        uint8_t shared[32];
        if (!dh(_s.priv, _re, shared)) { _state = SessionState::Failed; return false; }
        mixKey(shared, 32);
        secureZero(shared, sizeof(shared));

        std::vector<uint8_t> encPay;
        if (!_handshakeCipher.encryptWithAd(_h, 32, nullptr, 0, encPay)) { _state = SessionState::Failed; return false; }
        mixHash(encPay.data(), encPay.size());
        outMsg.insert(outMsg.end(), encPay.begin(), encPay.end());

        _step = 3;
        splitCiphers();
        return true;
    }

    return false;
}

bool NoiseXXSession::readHandshakeMessage(const uint8_t* msg, size_t len) {
    if (_state != SessionState::Handshaking || msg == nullptr) return false;

    if (_step == 0 && _role == NoiseRole::Responder) {
        if (len < 32) { _state = SessionState::Failed; return false; }
        memcpy(_re, msg, 32);
        mixHash(_re, 32);
        mixHash(msg + 32, len - 32);
        _step = 1;
        return true;
    }

    if (_step == 1 && _role == NoiseRole::Initiator) {
        if (len < 96) { _state = SessionState::Failed; return false; }
        memcpy(_re, msg, 32);
        mixHash(_re, 32);

        uint8_t shared[32];
        if (!dh(_e.priv, _re, shared)) { _state = SessionState::Failed; return false; }
        mixKey(shared, 32);

        std::vector<uint8_t> decS;
        if (!_handshakeCipher.decryptWithAd(_h, 32, msg + 32, 48, decS) || decS.size() != 32) {
            _state = SessionState::Failed;
            return false;
        }
        mixHash(msg + 32, 48);
        memcpy(_rs, decS.data(), 32);
        _hasRemoteStatic = true;

        if (!dh(_e.priv, _rs, shared)) { _state = SessionState::Failed; return false; }
        mixKey(shared, 32);
        secureZero(shared, sizeof(shared));

        std::vector<uint8_t> decPay;
        if (!_handshakeCipher.decryptWithAd(_h, 32, msg + 80, len - 80, decPay)) {
            _state = SessionState::Failed;
            return false;
        }
        mixHash(msg + 80, len - 80);

        _step = 2;
        return true;
    }

    if (_step == 2 && _role == NoiseRole::Responder) {
        if (len < 64) { _state = SessionState::Failed; return false; }

        std::vector<uint8_t> decS;
        if (!_handshakeCipher.decryptWithAd(_h, 32, msg, 48, decS) || decS.size() != 32) {
            _state = SessionState::Failed;
            return false;
        }
        mixHash(msg, 48);
        memcpy(_rs, decS.data(), 32);
        _hasRemoteStatic = true;

        uint8_t shared[32];
        if (!dh(_e.priv, _rs, shared)) { _state = SessionState::Failed; return false; }
        mixKey(shared, 32);
        secureZero(shared, sizeof(shared));

        std::vector<uint8_t> decPay;
        if (!_handshakeCipher.decryptWithAd(_h, 32, msg + 48, len - 48, decPay)) {
            _state = SessionState::Failed;
            return false;
        }
        mixHash(msg + 48, len - 48);

        _step = 3;
        splitCiphers();
        return true;
    }

    return false;
}

bool NoiseXXSession::encryptTransport(const std::vector<uint8_t>& plaintext,
                                      std::vector<uint8_t>& ciphertextOut) {
    if (_state != SessionState::Established) return false;
    return _sendCipher.encryptWithAd(nullptr, 0, plaintext.data(), plaintext.size(), ciphertextOut);
}

bool NoiseXXSession::decryptTransport(const uint8_t* ciphertext, size_t len,
                                      std::vector<uint8_t>& plaintextOut) {
    if (_state != SessionState::Established) return false;
    return _recvCipher.decryptWithAd(nullptr, 0, ciphertext, len, plaintextOut);
}

} // namespace MorseMatrix
