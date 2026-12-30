#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace proto {

// Message types (see "Communication Protocol.md").
constexpr uint8_t C2S_LOGIN = 0x01;
constexpr uint8_t C2S_CREATE_ROOM = 0x02;
constexpr uint8_t C2S_JOIN_ROOM = 0x03;
constexpr uint8_t C2S_LEAVE_ROOM = 0x04;

constexpr uint8_t S2C_ERROR = 0x80;
constexpr uint8_t S2C_LOGIN_OK = 0x81;
constexpr uint8_t S2C_LOBBY_SNAPSHOT = 0x82;
constexpr uint8_t S2C_ROOM_UPDATED = 0x83;
constexpr uint8_t S2C_ROOM_REMOVED = 0x84;
constexpr uint8_t S2C_ROOM_JOINED = 0x90;
constexpr uint8_t S2C_PLAYER_JOINED = 0x91;
constexpr uint8_t S2C_PLAYER_LEFT = 0x92;

// Error codes.
constexpr uint8_t ERR_NICK_TAKEN = 0x01;
constexpr uint8_t ERR_ROOM_FULL = 0x02;
constexpr uint8_t ERR_GAME_ALREADY_STARTED = 0x03;
constexpr uint8_t ERR_ROOM_NOT_FOUND = 0x04;

// Room statuses and leave reasons.
constexpr uint8_t ROOM_STATUS_WAITING = 0;
constexpr uint8_t ROOM_STATUS_IN_PROGRESS = 1;
constexpr uint8_t LEAVE_VOLUNTARY = 0;
constexpr uint8_t LEAVE_DISCONNECT = 1;
constexpr uint8_t LEAVE_TIMEOUT = 2;

constexpr size_t HEADER_SIZE = 3;
constexpr uint16_t MAX_PAYLOAD = 4096;

enum class ParseResult { Incomplete, Ok, Malformed };

struct Frame {
    uint8_t type = 0;
    std::vector<uint8_t> payload;
};

struct RoomSummary {
    uint32_t id = 0;
    uint8_t status = ROOM_STATUS_WAITING;
    uint8_t players = 0;
    std::string name;
};

struct RoomPlayer {
    uint32_t id = 0;
    std::string nick;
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

std::vector<uint8_t> lobbySnapshotPayload(const std::vector<RoomSummary>& rooms);
std::vector<uint8_t> roomUpdatedPayload(const RoomSummary& room);
std::vector<uint8_t> roomRemovedPayload(uint32_t roomId);
std::vector<uint8_t> roomJoinedPayload(uint32_t roomId, uint32_t leaderId,
                                       const std::vector<RoomPlayer>& players);
std::vector<uint8_t> playerJoinedPayload(const RoomPlayer& player);
std::vector<uint8_t> playerLeftPayload(uint32_t playerId, uint32_t newLeaderId, uint8_t reason);

} // namespace proto
