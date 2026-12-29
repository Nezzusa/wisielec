#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace proto {

// Message types (see "Communication Protocol.md").
constexpr uint8_t C2S_LOGIN = 0x01;
constexpr uint8_t S2C_ERROR = 0x80;
constexpr uint8_t S2C_LOGIN_OK = 0x81;

// Error codes.
constexpr uint8_t ERR_NICK_TAKEN = 0x01;

constexpr size_t HEADER_SIZE = 3;
constexpr uint16_t MAX_PAYLOAD = 4096;

enum class ParseResult { Incomplete, Ok, Malformed };

struct Frame {
    uint8_t type = 0;
    std::vector<uint8_t> payload;
};

// Serializes a full frame: [type:1B][payload_len:2B BE][payload].
std::vector<uint8_t> encodeFrame(uint8_t type, const std::vector<uint8_t>& payload);

// Parses one frame from the front of buf.
// On Ok sets out/consumed; on Incomplete/Malformed leaves them untouched.
ParseResult parseFrame(const std::vector<uint8_t>& buf, Frame& out, size_t& consumed);

void appendU16(std::vector<uint8_t>& out, uint16_t value);
void appendU32(std::vector<uint8_t>& out, uint32_t value);
uint16_t readU16(const uint8_t* data);
uint32_t readU32(const uint8_t* data);

std::vector<uint8_t> loginOkPayload(uint32_t playerId, uint8_t maxPlayers, uint8_t maxErrors);

} // namespace proto
