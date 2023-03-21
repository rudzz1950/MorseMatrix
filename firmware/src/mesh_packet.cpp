// SPDX-License-Identifier: MIT
// Copyright (c) 2023 Anirudh Bharadwaj — MorseMatrix

#include "mesh_packet.h"
#include "morse_codec.h"
#include <string.h>

namespace MorseMatrix {

static void writeBE64(std::vector<uint8_t>& buf, uint64_t v) {
    for (int i = 7; i >= 0; --i) buf.push_back(static_cast<uint8_t>((v >> (i * 8)) & 0xFF));
}

static uint64_t readBE64(const uint8_t* p) {
    uint64_t v = 0;
    for (int i = 0; i < 8; ++i) v = (v << 8) | p[i];
    return v;
}

static void writeBE16(std::vector<uint8_t>& buf, uint16_t v) {
    buf.push_back(static_cast<uint8_t>((v >> 8) & 0xFF));
    buf.push_back(static_cast<uint8_t>(v & 0xFF));
}

static uint16_t readBE16(const uint8_t* p) {
    return (static_cast<uint16_t>(p[0]) << 8) | p[1];
}

std::vector<uint8_t> padToBucket(const std::vector<uint8_t>& data) {
    static const size_t BUCKETS[] = {256, 512, 768, 1024, 1280, 1536, 1792, 2048};
    size_t target = data.size();
    for (size_t b : BUCKETS) {
        if (data.size() < b) {
            target = b;
            break;
        }
    }
    std::vector<uint8_t> out = data;
    if (target > data.size() && (target - data.size()) <= 255) {
        uint8_t padLen = static_cast<uint8_t>(target - data.size());
        out.insert(out.end(), padLen, padLen);
    }
    return out;
}

std::vector<uint8_t> unpadBucket(const std::vector<uint8_t>& data) {
    if (data.empty()) return data;
    uint8_t padLen = data.back();
    if (padLen == 0 || padLen > data.size()) return data;
    size_t start = data.size() - padLen;
    for (size_t i = start; i < data.size(); ++i) {
        if (data[i] != padLen) return data;
    }
    return std::vector<uint8_t>(data.begin(), data.begin() + start);
}

std::vector<uint8_t> encodeMeshPacket(const MeshPacket& pkt) {
    std::vector<uint8_t> out;
    out.reserve(32 + pkt.payload.size());

    uint8_t flags = pkt.flags;
    if (pkt.hasRecipient) flags |= FLAG_HAS_RECIPIENT;
    else flags &= ~FLAG_HAS_RECIPIENT;

    out.push_back(pkt.version);
    out.push_back(pkt.type);
    out.push_back(pkt.ttl);
    writeBE64(out, pkt.timestampMs);
    out.push_back(flags);
    writeBE16(out, static_cast<uint16_t>(pkt.payload.size()));
    out.insert(out.end(), pkt.senderID, pkt.senderID + 8);
    if (pkt.hasRecipient) {
        out.insert(out.end(), pkt.recipientID, pkt.recipientID + 8);
    }
    out.insert(out.end(), pkt.payload.begin(), pkt.payload.end());

    // Pad encrypted and handshake frames to 256-byte bucket stride
    if (pkt.type == static_cast<uint8_t>(MessageType::NoiseHandshake) ||
        pkt.type == static_cast<uint8_t>(MessageType::NoiseEncrypted)) {
        return padToBucket(out);
    }
    return out;
}

bool decodeMeshPacket(const uint8_t* raw, size_t len, MeshPacket& out) {
    if (raw == nullptr || len < 22) return false;

    std::vector<uint8_t> buf(raw, raw + len);
    uint8_t msgType = buf[1];
    if (msgType == static_cast<uint8_t>(MessageType::NoiseHandshake) ||
        msgType == static_cast<uint8_t>(MessageType::NoiseEncrypted)) {
        buf = unpadBucket(buf);
    }
    if (buf.size() < 22) return false;

    out.version     = buf[0];
    out.type        = buf[1];
    out.ttl         = buf[2];
    out.timestampMs = readBE64(&buf[3]);
    out.flags       = buf[11];
    uint16_t payLen = readBE16(&buf[12]);

    if (out.version != 1) return false;
    out.hasRecipient = (out.flags & FLAG_HAS_RECIPIENT) != 0;

    size_t offset = 14;
    if (buf.size() < offset + 8) return false;
    memcpy(out.senderID, &buf[offset], 8);
    offset += 8;

    if (out.hasRecipient) {
        if (buf.size() < offset + 8) return false;
        memcpy(out.recipientID, &buf[offset], 8);
        offset += 8;
    } else {
        memset(out.recipientID, 0, 8);
    }

    if (buf.size() < offset + payLen) return false;
    out.payload.assign(buf.begin() + offset, buf.begin() + offset + payLen);
    return true;
}

std::vector<uint8_t> encodeAnnouncement(const AnnouncementData& ann) {
    std::vector<uint8_t> out;
    uint8_t nameLen = static_cast<uint8_t>(min<size_t>(ann.nickname.length(), 64));
    out.push_back(0x01);
    out.push_back(nameLen);
    for (uint8_t i = 0; i < nameLen; ++i) out.push_back(static_cast<uint8_t>(ann.nickname[i]));

    out.push_back(0x02);
    out.push_back(32);
    out.insert(out.end(), ann.noisePubKey, ann.noisePubKey + 32);

    out.push_back(0x03);
    out.push_back(32);
    out.insert(out.end(), ann.signingPubKey, ann.signingPubKey + 32);
    return out;
}

bool decodeAnnouncement(const std::vector<uint8_t>& data, AnnouncementData& out) {
    size_t i = 0;
    bool gotName = false, gotNoise = false;
    while (i + 2 <= data.size()) {
        uint8_t t = data[i];
        uint8_t l = data[i + 1];
        i += 2;
        if (i + l > data.size()) return false;
        if (t == 0x01) {
            out.nickname = "";
            for (uint8_t k = 0; k < l; ++k) out.nickname += static_cast<char>(data[i + k]);
            gotName = true;
        } else if (t == 0x02 && l == 32) {
            memcpy(out.noisePubKey, &data[i], 32);
            gotNoise = true;
        } else if (t == 0x03 && l == 32) {
            memcpy(out.signingPubKey, &data[i], 32);
        }
        i += l;
    }
    return gotName && gotNoise;
}

static void appendTLV(std::vector<uint8_t>& out, uint8_t type, const uint8_t* val, uint8_t len) {
    out.push_back(type);
    out.push_back(len);
    out.insert(out.end(), val, val + len);
}

std::vector<uint8_t> encodeMorseNoisePayload(const MorseMessageData& msg) {
    std::vector<uint8_t> out;
    out.push_back(static_cast<uint8_t>(NoisePayloadType::MorseMessage));

    appendTLV(out, 0x01, msg.msgID, 8);
    uint8_t morseLen = static_cast<uint8_t>(min<size_t>(msg.morseSymbols.length(), 200));
    appendTLV(out, 0x02, reinterpret_cast<const uint8_t*>(msg.morseSymbols.c_str()), morseLen);

    String decoded = msg.decodedText.length() > 0 ? msg.decodedText : morseToText(msg.morseSymbols);
    uint8_t textLen = static_cast<uint8_t>(min<size_t>(decoded.length(), 120));
    if (textLen > 0) {
        appendTLV(out, 0x03, reinterpret_cast<const uint8_t*>(decoded.c_str()), textLen);
    }

    appendTLV(out, 0x04, &msg.wpm, 1);
    appendTLV(out, 0x05, &msg.flags, 1);
    return out;
}

bool decodeMorseNoisePayload(const std::vector<uint8_t>& plain, MorseMessageData& out) {
    if (plain.size() < 12) return false;
    if (plain[0] != static_cast<uint8_t>(NoisePayloadType::MorseMessage)) return false;

    size_t i = 1;
    bool gotID = false, gotMorse = false;
    out.decodedText = "";
    out.wpm = 15;
    out.flags = 0;

    while (i + 2 <= plain.size()) {
        uint8_t t = plain[i];
        uint8_t l = plain[i + 1];
        i += 2;
        if (i + l > plain.size()) return false;
        if (t == 0x01 && l == 8) {
            memcpy(out.msgID, &plain[i], 8);
            gotID = true;
        } else if (t == 0x02) {
            out.morseSymbols = "";
            for (uint8_t k = 0; k < l; ++k) out.morseSymbols += static_cast<char>(plain[i + k]);
            gotMorse = true;
        } else if (t == 0x03) {
            out.decodedText = "";
            for (uint8_t k = 0; k < l; ++k) out.decodedText += static_cast<char>(plain[i + k]);
        } else if (t == 0x04 && l == 1) {
            out.wpm = plain[i];
        } else if (t == 0x05 && l == 1) {
            out.flags = plain[i];
        }
        i += l;
    }

    if (!gotID || !gotMorse) return false;
    if (out.decodedText.length() == 0) out.decodedText = morseToText(out.morseSymbols);
    return true;
}

std::vector<uint8_t> encodeMorseAckPayload(const uint8_t msgID[8]) {
    std::vector<uint8_t> out;
    out.push_back(static_cast<uint8_t>(NoisePayloadType::MorseAck));
    out.insert(out.end(), msgID, msgID + 8);
    return out;
}

bool decodeMorseAckPayload(const std::vector<uint8_t>& plain, uint8_t msgIDOut[8]) {
    if (plain.size() != 9 || plain[0] != static_cast<uint8_t>(NoisePayloadType::MorseAck)) return false;
    memcpy(msgIDOut, &plain[1], 8);
    return true;
}

String peerIdToHex(const uint8_t id[8]) {
    char buf[17];
    for (int i = 0; i < 8; ++i) snprintf(&buf[i * 2], 3, "%02X", id[i]);
    buf[16] = '\0';
    return String(buf);
}

} // namespace MorseMatrix
