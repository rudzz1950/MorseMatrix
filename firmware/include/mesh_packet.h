// SPDX-License-Identifier: MIT
// Copyright (c) 2023 Anirudh Bharadwaj — MorseMatrix

#pragma once

#include <Arduino.h>
#include <stdint.h>
#include <vector>

// ============================================================================
// MorseMatrix Binary Mesh Protocol v1 + PKCS#7 Bucket Padding + Morse TLV
// ============================================================================

namespace MorseMatrix {

enum class MessageType : uint8_t {
    Announce       = 0x01,
    PublicMessage  = 0x02,
    Leave          = 0x03,
    NoiseHandshake = 0x10,
    NoiseEncrypted = 0x11,
    Fragment       = 0x20
};

enum class NoisePayloadType : uint8_t {
    PrivateMessage = 0x01,
    ReadReceipt    = 0x02,
    Delivered      = 0x03,
    MorseMessage   = 0x30,  // End-to-end encrypted Morse TLV payload
    MorseAck       = 0x31   // End-to-end encrypted Morse delivery ACK
};

constexpr uint8_t FLAG_HAS_RECIPIENT = 0x01;
constexpr uint8_t FLAG_HAS_SIGNATURE = 0x02;
constexpr uint8_t FLAG_IS_COMPRESSED = 0x04;

constexpr uint8_t MORSE_FLAG_HAPTIC  = 1 << 0;
constexpr uint8_t MORSE_FLAG_SILENT  = 1 << 1;
constexpr uint8_t MORSE_FLAG_SOS     = 1 << 2;

struct MeshPacket {
    uint8_t  version = 1;
    uint8_t  type = 0;
    uint8_t  ttl = 7;
    uint64_t timestampMs = 0;
    uint8_t  flags = 0;
    uint8_t  senderID[8] = {0};
    uint8_t  recipientID[8] = {0};
    bool     hasRecipient = false;
    std::vector<uint8_t> payload;
};

struct AnnouncementData {
    String nickname;
    uint8_t noisePubKey[32] = {0};
    uint8_t signingPubKey[32] = {0};
};

struct MorseMessageData {
    uint8_t msgID[8] = {0};
    String  morseSymbols;
    String  decodedText;
    uint8_t wpm = 15;
    uint8_t flags = MORSE_FLAG_HAPTIC;
};

std::vector<uint8_t> padToBucket(const std::vector<uint8_t>& data);
std::vector<uint8_t> unpadBucket(const std::vector<uint8_t>& data);

std::vector<uint8_t> encodeMeshPacket(const MeshPacket& pkt);
bool decodeMeshPacket(const uint8_t* raw, size_t len, MeshPacket& out);

std::vector<uint8_t> encodeAnnouncement(const AnnouncementData& ann);
bool decodeAnnouncement(const std::vector<uint8_t>& data, AnnouncementData& out);

std::vector<uint8_t> encodeMorseNoisePayload(const MorseMessageData& msg);
bool decodeMorseNoisePayload(const std::vector<uint8_t>& plain, MorseMessageData& out);

std::vector<uint8_t> encodeMorseAckPayload(const uint8_t msgID[8]);
bool decodeMorseAckPayload(const std::vector<uint8_t>& plain, uint8_t msgIDOut[8]);

String peerIdToHex(const uint8_t id[8]);

} // namespace MorseMatrix
