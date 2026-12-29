#include "protocol.hpp"

namespace proto {

std::vector<uint8_t> encodeFrame(uint8_t type, const std::vector<uint8_t>& payload) {
    std::vector<uint8_t> frame;
    frame.reserve(HEADER_SIZE + payload.size());
    frame.push_back(type);
    appendU16(frame, static_cast<uint16_t>(payload.size()));
    frame.insert(frame.end(), payload.begin(), payload.end());
    return frame;
}

ParseResult parseFrame(const std::vector<uint8_t>& buf, Frame& out, size_t& consumed) {
    if (buf.size() < HEADER_SIZE) {
        return ParseResult::Incomplete;
    }
    const uint8_t type = buf[0];
    const uint16_t len = readU16(buf.data() + 1);
    if (len > MAX_PAYLOAD) {
        return ParseResult::Malformed;
    }
    if (buf.size() < HEADER_SIZE + len) {
        return ParseResult::Incomplete;
    }
    out.type = type;
    out.payload.assign(buf.begin() + HEADER_SIZE, buf.begin() + HEADER_SIZE + len);
    consumed = HEADER_SIZE + len;
    return ParseResult::Ok;
}

void appendU16(std::vector<uint8_t>& out, uint16_t value) {
    out.push_back(static_cast<uint8_t>((value >> 8) & 0xFF));
    out.push_back(static_cast<uint8_t>(value & 0xFF));
}

void appendU32(std::vector<uint8_t>& out, uint32_t value) {
    out.push_back(static_cast<uint8_t>((value >> 24) & 0xFF));
    out.push_back(static_cast<uint8_t>((value >> 16) & 0xFF));
    out.push_back(static_cast<uint8_t>((value >> 8) & 0xFF));
    out.push_back(static_cast<uint8_t>(value & 0xFF));
}

uint16_t readU16(const uint8_t* data) {
    return static_cast<uint16_t>((static_cast<uint16_t>(data[0]) << 8) | data[1]);
}

uint32_t readU32(const uint8_t* data) {
    return (static_cast<uint32_t>(data[0]) << 24) | (static_cast<uint32_t>(data[1]) << 16) |
           (static_cast<uint32_t>(data[2]) << 8) | static_cast<uint32_t>(data[3]);
}

std::vector<uint8_t> loginOkPayload(uint32_t playerId, uint8_t maxPlayers, uint8_t maxErrors) {
    std::vector<uint8_t> payload;
    payload.reserve(6);
    appendU32(payload, playerId);
    payload.push_back(maxPlayers);
    payload.push_back(maxErrors);
    return payload;
}

} // namespace proto
