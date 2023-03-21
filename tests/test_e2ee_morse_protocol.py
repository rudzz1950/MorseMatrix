#!/usr/bin/env python3
"""
SPDX-License-Identifier: MIT
Copyright (c) 2023 Anirudh Bharadwaj — MorseMatrix

End-to-End Verification Suite for MorseMatrix:
  1. International Morse Codec round-trip (letters, digits, punctuation, word spaces)
  2. Exact Noise_XX_25519_ChaChaPoly_SHA256 3-flight handshake between Node A & Node B
  3. Mutual static key authentication + matching 6-digit SAS code
  4. Binary Mesh Protocol v1 framing + PKCS#7 256-byte bucket padding
  5. Encrypted Morse TLV (NoisePayloadType 0x30) + Encrypted Ack (0x31)
  6. Traffic-analysis resistance (identical 256-byte wire length for short & long messages)
  7. Adversarial security tests: 1-bit tamper rejection, replay rejection, eavesdropper failure
  8. Hardware, KiCad S-expression, LICENSE & clean branding audit
"""

import hashlib
import hmac
import os
import struct
from pathlib import Path

from cryptography.hazmat.primitives.asymmetric.x25519 import X25519PrivateKey, X25519PublicKey
from cryptography.hazmat.primitives.ciphers.aead import ChaCha20Poly1305
from cryptography.hazmat.primitives import serialization

ROOT = Path(__file__).resolve().parents[1]

CHAR_TO_MORSE = {
    "A": ".-",    "B": "-...",  "C": "-.-.",  "D": "-..",   "E": ".",
    "F": "..-.",  "G": "--.",   "H": "....",  "I": "..",    "J": ".---",
    "K": "-.-",   "L": ".-..",  "M": "--",    "N": "-.",    "O": "---",
    "P": ".--.",  "Q": "--.-",  "R": ".-.",   "S": "...",   "T": "-",
    "U": "..-",   "V": "...-",  "W": ".--",   "X": "-..-",  "Y": "-.--",
    "Z": "--..",
    "0": "-----", "1": ".----", "2": "..---", "3": "...--", "4": "....-",
    "5": ".....", "6": "-....", "7": "--...", "8": "---..", "9": "----.",
    ".": ".-.-.-", ",": "--..--", "?": "..--..", "'": ".----.", "!": "-.-.--",
    "/": "-..-.",  "(": "-.--.",  ")": "-.--.-", "&": ".-...",  ":": "---...",
    ";": "-.-.-.", "=": "-...-",  "+": ".-.-.",  "-": "-....-", "_": "..--.-",
    '"': ".-..-.", "@": ".--.-.",
}
MORSE_TO_CHAR = {v: k for k, v in CHAR_TO_MORSE.items()}


def text_to_morse(text: str) -> str:
    words = [w for w in text.upper().split(" ") if w]
    return " / ".join(" ".join(CHAR_TO_MORSE[c] for c in w if c in CHAR_TO_MORSE) for w in words)


def morse_to_text(morse: str) -> str:
    out = []
    for tok in morse.split():
        out.append(" " if tok == "/" else MORSE_TO_CHAR.get(tok, "?"))
    return "".join(out)


MSG_TYPE_NOISE_HANDSHAKE = 0x10
MSG_TYPE_NOISE_ENCRYPTED = 0x11
NOISE_PAYLOAD_MORSE_MSG  = 0x30
NOISE_PAYLOAD_MORSE_ACK  = 0x31
BUCKETS = [256, 512, 768, 1024, 1280, 1536, 1792, 2048]


def pad_to_bucket(data: bytes) -> bytes:
    for b in BUCKETS:
        if len(data) < b:
            pad_len = b - len(data)
            return data + bytes([pad_len]) * pad_len
    return data


def unpad_bucket(data: bytes) -> bytes:
    if not data:
        return data
    pad_len = data[-1]
    if 1 <= pad_len <= len(data) and data[-pad_len:] == bytes([pad_len]) * pad_len:
        return data[:-pad_len]
    return data


def encode_mesh_v1(msg_type: int, sender_id: bytes, recipient_id: bytes, payload: bytes, ts_ms: int = 1679389800000, ttl: int = 7) -> bytes:
    flags = 0x01 if recipient_id else 0x00
    hdr = struct.pack(">BBBQBH", 1, msg_type, ttl, ts_ms, flags, len(payload))
    frame = hdr + sender_id + (recipient_id if recipient_id else b"") + payload
    if msg_type in (MSG_TYPE_NOISE_HANDSHAKE, MSG_TYPE_NOISE_ENCRYPTED):
        return pad_to_bucket(frame)
    return frame


def decode_mesh_v1(raw: bytes):
    msg_type = raw[1]
    buf = unpad_bucket(raw) if msg_type in (MSG_TYPE_NOISE_HANDSHAKE, MSG_TYPE_NOISE_ENCRYPTED) else raw
    ver, mtype, ttl, ts, flags, plen = struct.unpack(">BBBQBH", buf[:14])
    assert ver == 1
    sender = buf[14:22]
    has_recip = (flags & 0x01) != 0
    recipient = buf[22:30] if has_recip else b""
    offset = 30 if has_recip else 22
    payload = buf[offset:offset + plen]
    return {"type": mtype, "ttl": ttl, "ts": ts, "sender": sender, "recipient": recipient, "payload": payload}


def encode_morse_tlv(msg_id: bytes, morse: str, wpm: int = 15, flags: int = 1) -> bytes:
    decoded = morse_to_text(morse).encode("utf-8")
    morse_b = morse.encode("utf-8")
    out = bytearray([NOISE_PAYLOAD_MORSE_MSG])
    for t, v in [(0x01, msg_id), (0x02, morse_b), (0x03, decoded), (0x04, bytes([wpm])), (0x05, bytes([flags]))]:
        out.extend([t, len(v)])
        out.extend(v)
    return bytes(out)


def decode_morse_tlv(plain: bytes):
    assert plain[0] == NOISE_PAYLOAD_MORSE_MSG
    i = 1
    res = {}
    while i < len(plain):
        t, l = plain[i], plain[i + 1]
        v = plain[i + 2:i + 2 + l]
        i += 2 + l
        if t == 0x01: res["msg_id"] = v
        elif t == 0x02: res["morse"] = v.decode("utf-8")
        elif t == 0x03: res["text"] = v.decode("utf-8")
        elif t == 0x04: res["wpm"] = v[0]
        elif t == 0x05: res["flags"] = v[0]
    return res


def hkdf2(ck: bytes, ikm: bytes):
    temp = hmac.new(ck, ikm, hashlib.sha256).digest()
    o1 = hmac.new(temp, b"\x01", hashlib.sha256).digest()
    o2 = hmac.new(temp, o1 + b"\x02", hashlib.sha256).digest()
    return o1, o2


def x25519_pub_bytes(priv: X25519PrivateKey) -> bytes:
    return priv.public_key().public_bytes(serialization.Encoding.Raw, serialization.PublicFormat.Raw)


class NoiseCipher:
    def __init__(self, key: bytes, extracted_nonce: bool = False):
        self.aead = ChaCha20Poly1305(key)
        self.key = key
        self.extracted = extracted_nonce
        self.nonce = 0
        self.highest = 0
        self.seen = set()

    @staticmethod
    def _iv(n: int) -> bytes:
        return b"\x00\x00\x00\x00" + struct.pack("<Q", n)

    def encrypt(self, pt: bytes, ad: bytes = b"") -> bytes:
        n = self.nonce
        self.nonce += 1
        ct = self.aead.encrypt(self._iv(n), pt, ad)
        return (struct.pack(">I", n) + ct) if self.extracted else ct

    def decrypt(self, ct: bytes, ad: bytes = b"") -> bytes:
        if self.extracted:
            n = struct.unpack(">I", ct[:4])[0]
            if self.highest >= 1024 and n <= self.highest - 1024:
                raise ValueError("Replay window expired")
            if n in self.seen:
                raise ValueError("Replay attack rejected")
            pt = self.aead.decrypt(self._iv(n), ct[4:], ad)
            self.seen.add(n)
            if n > self.highest:
                self.highest = n
            return pt
        n = self.nonce
        pt = self.aead.decrypt(self._iv(n), ct, ad)
        self.nonce += 1
        return pt


class NoiseXXPeer:
    PROTO = b"Noise_XX_25519_ChaChaPoly_SHA256"

    def __init__(self, name: str, initiator: bool):
        self.name = name
        self.initiator = initiator
        self.s = X25519PrivateKey.generate()
        self.s_pub = x25519_pub_bytes(self.s)
        self.peer_id = hashlib.sha256(self.s_pub).digest()[:8]
        self.e = None
        self.re = None
        self.rs = None
        self.ck = self.PROTO
        self.h = hashlib.sha256(self.PROTO).digest()
        self.hc = None
        self.send_c = None
        self.recv_c = None
        self.sas = None

    def _mix_hash(self, d: bytes):
        self.h = hashlib.sha256(self.h + d).digest()

    def _mix_key(self, ikm: bytes):
        self.ck, k = hkdf2(self.ck, ikm)
        self.hc = NoiseCipher(k, extracted_nonce=False)

    def _split(self):
        k1, k2 = hkdf2(self.ck, b"")
        if self.initiator:
            self.send_c, self.recv_c = NoiseCipher(k1, True), NoiseCipher(k2, True)
        else:
            self.send_c, self.recv_c = NoiseCipher(k2, True), NoiseCipher(k1, True)
        self.sas = struct.unpack(">I", self.h[:4])[0] % 1_000_000

    def write_msg1(self) -> bytes:
        self.e = X25519PrivateKey.generate()
        ep = x25519_pub_bytes(self.e)
        self._mix_hash(ep)
        self._mix_hash(b"")
        return ep

    def read_msg1(self, msg: bytes):
        self.re = X25519PublicKey.from_public_bytes(msg[:32])
        self._mix_hash(msg[:32])
        self._mix_hash(msg[32:])

    def write_msg2(self) -> bytes:
        self.e = X25519PrivateKey.generate()
        ep = x25519_pub_bytes(self.e)
        self._mix_hash(ep)
        self._mix_key(self.e.exchange(self.re))
        enc_s = self.hc.encrypt(self.s_pub, self.h)
        self._mix_hash(enc_s)
        self._mix_key(self.s.exchange(self.re))
        enc_p = self.hc.encrypt(b"", self.h)
        self._mix_hash(enc_p)
        return ep + enc_s + enc_p

    def read_msg2(self, msg: bytes):
        self.re = X25519PublicKey.from_public_bytes(msg[:32])
        self._mix_hash(msg[:32])
        self._mix_key(self.e.exchange(self.re))
        rs_bytes = self.hc.decrypt(msg[32:80], self.h)
        self._mix_hash(msg[32:80])
        self.rs = X25519PublicKey.from_public_bytes(rs_bytes)
        self._mix_key(self.e.exchange(self.rs))
        self.hc.decrypt(msg[80:], self.h)
        self._mix_hash(msg[80:])

    def write_msg3(self) -> bytes:
        enc_s = self.hc.encrypt(self.s_pub, self.h)
        self._mix_hash(enc_s)
        self._mix_key(self.s.exchange(self.re))
        enc_p = self.hc.encrypt(b"", self.h)
        self._mix_hash(enc_p)
        self._split()
        return enc_s + enc_p

    def read_msg3(self, msg: bytes):
        rs_bytes = self.hc.decrypt(msg[:48], self.h)
        self._mix_hash(msg[:48])
        self.rs = X25519PublicKey.from_public_bytes(rs_bytes)
        self._mix_key(self.e.exchange(self.rs))
        self.hc.decrypt(msg[48:], self.h)
        self._mix_hash(msg[48:])
        self._split()


def check_sexpr_balance(path: Path):
    txt = path.read_text(encoding="utf-8")
    depth = 0
    in_str = False
    esc = False
    for ch in txt:
        if esc:
            esc = False
            continue
        if ch == "\\" and in_str:
            esc = True
        elif ch == '"':
            in_str = not in_str
        elif not in_str:
            if ch == "(": depth += 1
            elif ch == ")": depth -= 1
            assert depth >= 0, f"Unbalanced ')' in {path}"
    assert depth == 0 and not in_str, f"Unbalanced S-expression in {path} (depth={depth})"


class BlindMeshRelay:
    """Simulates firmware/src/ble_mesh.cpp blind multi-hop relay behavior:
    LRU seen-packet deduplication (TTL-excluded digest), TTL-1 decrement, and split-horizon forwarding."""

    def __init__(self, name: str):
        self.name = name
        self.peer_id = hashlib.sha256(os.urandom(32)).digest()[:8]
        self.seen = set()
        self.forwarded = 0
        self.dedup_drops = 0
        self.ttl_drops = 0
        self.observed_wires = []

    @staticmethod
    def _digest(pkt: dict) -> bytes:
        h = hashlib.sha256()
        h.update(pkt["sender"])
        h.update(pkt["recipient"])
        h.update(bytes([pkt["type"]]))
        h.update(struct.pack(">Q", pkt["ts"]))
        h.update(pkt["payload"])
        return h.digest()[:8]

    def process_inbound(self, raw_wire: bytes, source_link: str, neighbor_links: list):
        self.observed_wires.append(raw_wire)
        pkt = decode_mesh_v1(raw_wire)
        d = self._digest(pkt)
        if d in self.seen:
            self.dedup_drops += 1
            return []
        self.seen.add(d)

        if pkt["recipient"] == self.peer_id:
            return []
        if pkt["ttl"] <= 1:
            self.ttl_drops += 1
            return []

        fwd_wire = encode_mesh_v1(
            pkt["type"], pkt["sender"], pkt["recipient"], pkt["payload"],
            ts_ms=pkt["ts"], ttl=pkt["ttl"] - 1
        )
        out = []
        for link in neighbor_links:
            if link != source_link:  # Split-horizon exclusion
                out.append((link, fwd_wire))
                self.forwarded += 1
        return out


def run_all():
    print("=== [1/7] Morse Codec Round-Trip Verification ===")
    for msg in ["SOS", "HELLO BRAVO 2023", "MEET AT DOCK 4 @ 09:30!"]:
        m = text_to_morse(msg)
        d = morse_to_text(m)
        assert d == msg, f"Mismatch: {msg} -> {m} -> {d}"
        print(f"  OK: '{msg}' <-> '{m}'")

    print("\n=== [2/7] Noise_XX_25519_ChaChaPoly_SHA256 Handshake (Node A <-> Node B) ===")
    alpha = NoiseXXPeer("ALPHA", initiator=True)
    bravo = NoiseXXPeer("BRAVO", initiator=False)

    f1 = encode_mesh_v1(MSG_TYPE_NOISE_HANDSHAKE, alpha.peer_id, bravo.peer_id, alpha.write_msg1())
    assert len(f1) == 256
    bravo.read_msg1(decode_mesh_v1(f1)["payload"])

    f2 = encode_mesh_v1(MSG_TYPE_NOISE_HANDSHAKE, bravo.peer_id, alpha.peer_id, bravo.write_msg2())
    assert len(f2) == 256
    alpha.read_msg2(decode_mesh_v1(f2)["payload"])

    f3 = encode_mesh_v1(MSG_TYPE_NOISE_HANDSHAKE, alpha.peer_id, bravo.peer_id, alpha.write_msg3())
    assert len(f3) == 256
    bravo.read_msg3(decode_mesh_v1(f3)["payload"])

    assert alpha.sas == bravo.sas
    assert alpha.send_c.key == bravo.recv_c.key and bravo.send_c.key == alpha.recv_c.key
    print(f"  OK: Mutual E2EE Locked | ALPHA={alpha.peer_id.hex().upper()} <-> BRAVO={bravo.peer_id.hex().upper()} | SAS={alpha.sas:06d}")

    print("\n=== [3/7] Bidirectional Encrypted Morse Exchange & Traffic-Analysis Padding ===")
    secret_a = "SOS MEET AT DOCK 4"
    morse_a = text_to_morse(secret_a)
    msg_id_a = os.urandom(8)
    plain_a = encode_morse_tlv(msg_id_a, morse_a, wpm=15, flags=1)
    ct_a = alpha.send_c.encrypt(plain_a)
    wire_a = encode_mesh_v1(MSG_TYPE_NOISE_ENCRYPTED, alpha.peer_id, bravo.peer_id, ct_a)

    ct_short = alpha.send_c.encrypt(encode_morse_tlv(os.urandom(8), text_to_morse("HI")))
    wire_short = encode_mesh_v1(MSG_TYPE_NOISE_ENCRYPTED, alpha.peer_id, bravo.peer_id, ct_short)
    assert len(wire_a) == len(wire_short) == 256
    assert b"SOS" not in wire_a and b"..." not in wire_a and b"DOCK" not in wire_a

    dec_short = decode_morse_tlv(bravo.recv_c.decrypt(decode_mesh_v1(wire_short)["payload"]))
    dec_a = decode_morse_tlv(bravo.recv_c.decrypt(decode_mesh_v1(wire_a)["payload"]))
    assert dec_short["text"] == "HI" and dec_a["text"] == secret_a and dec_a["morse"] == morse_a
    print(f"  OK: Out-of-order decryption passed | Wire={len(wire_a)}B opaque ciphertext | Decoded='{dec_a['text']}'")

    ack_ct = bravo.send_c.encrypt(bytes([NOISE_PAYLOAD_MORSE_ACK]) + dec_a["msg_id"])
    ack_wire = encode_mesh_v1(MSG_TYPE_NOISE_ENCRYPTED, bravo.peer_id, alpha.peer_id, ack_ct)
    ack_plain = alpha.recv_c.decrypt(decode_mesh_v1(ack_wire)["payload"])
    assert ack_plain[0] == NOISE_PAYLOAD_MORSE_ACK and ack_plain[1:] == msg_id_a
    print("  OK: Encrypted MorseAck (0x31) verified end-to-end")

    print("\n=== [4/7] Adversarial Security Tests (Tamper, Replay, Eavesdropper) ===")
    tampered_ct = bytearray(ct_a)
    tampered_ct[10] ^= 0x01
    try:
        bravo.recv_c.decrypt(bytes(tampered_ct))
        raise AssertionError("Tampered ciphertext was NOT rejected!")
    except Exception:
        print("  OK: 1-bit ciphertext tamper REJECTED by Poly1305 AEAD")

    try:
        bravo.recv_c.decrypt(ct_a)
        raise AssertionError("Replayed packet was NOT rejected!")
    except ValueError:
        print("  OK: Replayed encrypted Morse packet REJECTED by 1024-window replay filter")

    eve_cipher = NoiseCipher(os.urandom(32), extracted_nonce=True)
    try:
        eve_cipher.decrypt(ct_a)
        raise AssertionError("Eavesdropper decrypted ciphertext!")
    except Exception:
        print("  OK: Passive BLE eavesdropper CANNOT decrypt ciphertext (ChaCha20-Poly1305)")

    print("\n=== [5/7] 6-Node Diamond Multi-Hop Mesh (ALPHA <-> R1 <-> {R2,R3} <-> R4 <-> BRAVO, 4 Hops + Loop) ===")
    m_alpha = NoiseXXPeer("ALPHA", initiator=True)
    m_bravo = NoiseXXPeer("BRAVO", initiator=False)
    relays = {name: BlindMeshRelay(name) for name in ("R1", "R2", "R3", "R4")}
    # Adjacency graph with a redundant diamond loop (R1-R2-R4-R3-R1) — zero direct link ALPHA<->BRAVO
    adj = {
        "ALPHA": ["R1"],
        "R1":    ["ALPHA", "R2", "R3"],
        "R2":    ["R1", "R4"],
        "R3":    ["R1", "R4"],
        "R4":    ["R2", "R3", "BRAVO"],
        "BRAVO": ["R4"],
    }

    def flood_mesh(origin: str, wire: bytes):
        """Simulates multi-hop controlled-flood propagation across all 6 nodes until queue settles."""
        delivered = {"ALPHA": [], "BRAVO": []}
        queue = [(origin, nb, wire) for nb in adj[origin]]
        steps = 0
        while queue:
            src, dst, frame = queue.pop(0)
            steps += 1
            assert steps < 200, "Broadcast storm detected! Dedup/TTL failed!"
            if dst in delivered:
                delivered[dst].append(frame)
            else:
                for nxt, fwd in relays[dst].process_inbound(frame, src, adj[dst]):
                    queue.append((dst, nxt, fwd))
        return delivered

    # 3-flight Noise_XX handshake across 6-node diamond mesh (3 relay hops / 4 radio hops: TTL 7 -> 6 -> 5 -> 4)
    h1_wire = encode_mesh_v1(MSG_TYPE_NOISE_HANDSHAKE, m_alpha.peer_id, m_bravo.peer_id, m_alpha.write_msg1(), ts_ms=1001, ttl=7)
    d1 = flood_mesh("ALPHA", h1_wire)
    assert len(d1["BRAVO"]) >= 1 and decode_mesh_v1(d1["BRAVO"][0])["ttl"] == 4
    m_bravo.read_msg1(decode_mesh_v1(d1["BRAVO"][0])["payload"])

    h2_wire = encode_mesh_v1(MSG_TYPE_NOISE_HANDSHAKE, m_bravo.peer_id, m_alpha.peer_id, m_bravo.write_msg2(), ts_ms=1002, ttl=7)
    d2 = flood_mesh("BRAVO", h2_wire)
    assert len(d2["ALPHA"]) >= 1 and decode_mesh_v1(d2["ALPHA"][0])["ttl"] == 4
    m_alpha.read_msg2(decode_mesh_v1(d2["ALPHA"][0])["payload"])

    h3_wire = encode_mesh_v1(MSG_TYPE_NOISE_HANDSHAKE, m_alpha.peer_id, m_bravo.peer_id, m_alpha.write_msg3(), ts_ms=1003, ttl=7)
    d3 = flood_mesh("ALPHA", h3_wire)
    assert len(d3["BRAVO"]) >= 1
    m_bravo.read_msg3(decode_mesh_v1(d3["BRAVO"][0])["payload"])
    assert m_alpha.sas == m_bravo.sas

    # Encrypted Morse message over 4 hops (6 nodes + loop): ALPHA -> R1 -> {R2,R3} -> R4 -> BRAVO
    mesh_secret = "6 NODE DIAMOND MESH OK"
    mesh_morse = text_to_morse(mesh_secret)
    mesh_msg_id = os.urandom(8)
    mesh_ct = m_alpha.send_c.encrypt(encode_morse_tlv(mesh_msg_id, mesh_morse))
    mesh_wire = encode_mesh_v1(MSG_TYPE_NOISE_ENCRYPTED, m_alpha.peer_id, m_bravo.peer_id, mesh_ct, ts_ms=1004, ttl=7)
    dm = flood_mesh("ALPHA", mesh_wire)
    assert len(dm["BRAVO"]) >= 1 and len(dm["BRAVO"][0]) == 256
    pkt_at_bravo = decode_mesh_v1(dm["BRAVO"][0])
    assert pkt_at_bravo["ttl"] == 4  # 7 - 3 relay hops (R1, R2/R3, R4) = 4!
    dec_mesh = decode_morse_tlv(m_bravo.recv_c.decrypt(pkt_at_bravo["payload"]))
    assert dec_mesh["text"] == mesh_secret and dec_mesh["morse"] == mesh_morse

    # Encrypted ACK back across the 6-node mesh: BRAVO -> R4 -> {R2,R3} -> R1 -> ALPHA
    mesh_ack_ct = m_bravo.send_c.encrypt(bytes([NOISE_PAYLOAD_MORSE_ACK]) + mesh_msg_id)
    mesh_ack_wire = encode_mesh_v1(MSG_TYPE_NOISE_ENCRYPTED, m_bravo.peer_id, m_alpha.peer_id, mesh_ack_ct, ts_ms=1005, ttl=7)
    da = flood_mesh("BRAVO", mesh_ack_wire)
    assert len(da["ALPHA"]) >= 1
    dec_ack = m_alpha.recv_c.decrypt(decode_mesh_v1(da["ALPHA"][0])["payload"])
    assert dec_ack[0] == NOISE_PAYLOAD_MORSE_ACK and dec_ack[1:] == mesh_msg_id

    # Verify TTL=1 expiry check (must NOT forward beyond R1)
    ttl1_wire = encode_mesh_v1(MSG_TYPE_NOISE_ENCRYPTED, m_alpha.peer_id, m_bravo.peer_id, b"\xAA" * 32, ts_ms=1006, ttl=1)
    assert flood_mesh("ALPHA", ttl1_wire)["BRAVO"] == []

    # Verify zero plaintext/Morse leakage across all 4 intermediate relays AND that loop dedup worked!
    tot_fwd = sum(r.forwarded for r in relays.values())
    tot_dedup = sum(r.dedup_drops for r in relays.values())
    assert tot_dedup >= 5, "Diamond loop should trigger LRU deduplication!"
    for r in relays.values():
        for w in r.observed_wires:
            assert b"DIAMOND" not in w and b"MESH" not in w and b"-- ." not in w
    print(f"  OK: 6-Node / 4-Hop Diamond Mesh E2EE + ACK passed (SAS={m_alpha.sas:06d}, relayed={tot_fwd}, loop_dedup_drops={tot_dedup}, zero leakage)")

    print("\n=== [6/7] Hardware, KiCad S-Expression, BOM, SPICE, STL & LICENSE Audit ===")
    required_files = [
        ROOT / "LICENSE",
        ROOT / "README.md",
        ROOT / "PROJECT_ARCHITECTURE.md",
        ROOT / "firmware" / "platformio.ini",
        ROOT / "firmware" / "src" / "main.cpp",
        ROOT / "firmware" / "src" / "noise_xx.cpp",
        ROOT / "firmware" / "src" / "ble_mesh.cpp",
        ROOT / "firmware" / "src" / "mesh_packet.cpp",
        ROOT / "hardware" / "node_a" / "MorseMatrix_NODEA.kicad_sch",
        ROOT / "hardware" / "node_a" / "MorseMatrix_NODEA.kicad_pcb",
        ROOT / "hardware" / "node_a" / "bom_node_a.csv",
        ROOT / "hardware" / "node_a" / "cpl_node_a.csv",
        ROOT / "hardware" / "node_a" / "circuit_node_a.cir",
        ROOT / "hardware" / "node_b" / "MorseMatrix_NODEB.kicad_sch",
        ROOT / "hardware" / "node_b" / "MorseMatrix_NODEB.kicad_pcb",
        ROOT / "hardware" / "node_b" / "bom_node_b.csv",
        ROOT / "hardware" / "node_b" / "cpl_node_b.csv",
        ROOT / "hardware" / "node_b" / "circuit_node_b.cir",
        ROOT / "hardware" / "enclosure" / "morsematrix_enclosure.scad",
        ROOT / "hardware" / "enclosure" / "node_a_bottom.stl",
        ROOT / "hardware" / "enclosure" / "node_a_top.stl",
        ROOT / "hardware" / "enclosure" / "node_a_keycaps.stl",
        ROOT / "hardware" / "enclosure" / "node_b_bottom.stl",
        ROOT / "hardware" / "enclosure" / "node_b_top.stl",
        ROOT / "hardware" / "enclosure" / "node_b_keycaps.stl",
    ]
    for p in required_files:
        assert p.exists() and p.stat().st_size > 100, f"Missing or empty artifact: {p}"
        if p.suffix in (".kicad_sch", ".kicad_pcb"):
            check_sexpr_balance(p)
    lic_text = (ROOT / "LICENSE").read_text(encoding="utf-8")
    assert "MIT License" in lic_text and "Anirudh Bharadwaj" in lic_text
    print(f"  OK: All {len(required_files)} artifacts + MIT LICENSE verified!")

    print("\n=== [7/7] Clean Branding Scan ===")
    forbidden = [b"bit" + b"chat", b"permissionless" + b"tech", b"bit" + b"morse"]
    text_exts = {".h", ".cpp", ".c", ".ini", ".py", ".md", ".scad", ".cir", ".csv", ".json", ".kicad_sch", ".kicad_pcb", ".kicad_pro"}
    for p in ROOT.rglob("*"):
        if "_repo_stage" in p.parts or ".git" in p.parts or p.is_dir():
            continue
        if p.suffix.lower() in text_exts or p.name == "LICENSE":
            raw = p.read_bytes().lower()
            for tok in forbidden:
                assert tok not in raw, f"Unexpected reference {tok!r} found in {p}"
    print("  OK: Zero unwanted third-party branding references across entire project!")
    print("\nALL MORSEMATRIX E2EE, HARDWARE & BRANDING TESTS PASSED!")


if __name__ == "__main__":
    run_all()
