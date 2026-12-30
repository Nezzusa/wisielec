#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

// Wire format widths come from "Communication Protocol.md". Application code
// uses regular ints; fixed-width uint8_t is kept only for raw byte buffers and
// the 1-byte values pushed straight into a payload.
namespace proto {

// Message types (see "Communication Protocol.md").
constexpr int C2S_LOGIN = 0x01;
constexpr int C2S_CREATE_ROOM = 0x02;
constexpr int C2S_JOIN_ROOM = 0x03;
constexpr int C2S_LEAVE_ROOM = 0x04;

constexpr int S2C_ERROR = 0x80;
constexpr int S2C_LOGIN_OK = 0x81;
constexpr int S2C_LOBBY_SNAPSHOT = 0x82;
constexpr int S2C_ROOM_UPDATED = 0x83;
constexpr int S2C_ROOM_REMOVED = 0x84;
constexpr int S2C_ROOM_JOINED = 0x90;
constexpr int S2C_PLAYER_JOINED = 0x91;
constexpr int S2C_PLAYER_LEFT = 0x92;

// Error codes.
constexpr int ERR_NICK_TAKEN = 0x01;
constexpr int ERR_ROOM_FULL = 0x02;
constexpr int ERR_GAME_ALREADY_STARTED = 0x03;
constexpr int ERR_ROOM_NOT_FOUND = 0x04;

// Room statuses and leave reasons.
constexpr int ROOM_STATUS_WAITING = 0;
constexpr int ROOM_STATUS_IN_PROGRESS = 1;
constexpr int LEAVE_VOLUNTARY = 0;
constexpr int LEAVE_DISCONNECT = 1;
constexpr int LEAVE_TIMEOUT = 2;

constexpr int HEADER_SIZE = 3;
constexpr int MAX_PAYLOAD = 4096;

enum class ParseResult { Incomplete, Ok, Malformed };

struct Frame {
    int type = 0;
    std::vector<uint8_t> payload;
};

struct RoomSummary {
    int id = 0;
    int status = ROOM_STATUS_WAITING;
    int players = 0;
    std::string name;
};

struct RoomPlayer {
    int id = 0;
    std::string nick;
};

// Serializes a full frame: [type:1B][payload_len:2B BE][payload].
std::vector<uint8_t> encodeFrame(int type, const std::vector<uint8_t>& payload);

// Parses one frame from the front of buf.
// On Ok sets out/consumed; on Incomplete/Malformed leaves them untouched.
ParseResult parseFrame(const std::vector<uint8_t>& buf, Frame& out, size_t& consumed);

void appendU16(std::vector<uint8_t>& out, int value);
void appendU32(std::vector<uint8_t>& out, int value);
int readU16(const uint8_t* data);
int readU32(const uint8_t* data);

std::vector<uint8_t> loginOkPayload(int playerId, int maxPlayers, int maxErrors);

std::vector<uint8_t> lobbySnapshotPayload(const std::vector<RoomSummary>& rooms);
std::vector<uint8_t> roomUpdatedPayload(const RoomSummary& room);
std::vector<uint8_t> roomRemovedPayload(int roomId);
std::vector<uint8_t> roomJoinedPayload(int roomId, int leaderId,
                                       const std::vector<RoomPlayer>& players);
std::vector<uint8_t> playerJoinedPayload(const RoomPlayer& player);
std::vector<uint8_t> playerLeftPayload(int playerId, int newLeaderId, int reason);

} // namespace proto
