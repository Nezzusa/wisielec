#pragma once

#include <string>
#include <utility>
#include <vector>

// Text protocol, see "Communication Protocol.md".
// Every message is one '\n'-terminated line: CODE|arg1|arg2|...
namespace proto {

inline constexpr int MAX_LINE_LENGTH = 4096;

// Message codes.
inline constexpr const char* C2S_LOGIN = "LOGIN";
inline constexpr const char* C2S_CREATE_ROOM = "CREATE_ROOM";
inline constexpr const char* C2S_JOIN_ROOM = "JOIN_ROOM";
inline constexpr const char* C2S_LEAVE_ROOM = "LEAVE_ROOM";

inline constexpr const char* S2C_ERROR = "ERROR";
inline constexpr const char* S2C_LOGIN_OK = "LOGIN_OK";
inline constexpr const char* S2C_LOBBY_SNAPSHOT = "LOBBY_SNAPSHOT";
inline constexpr const char* S2C_ROOM_UPDATED = "ROOM_UPDATED";
inline constexpr const char* S2C_ROOM_REMOVED = "ROOM_REMOVED";
inline constexpr const char* S2C_ROOM_JOINED = "ROOM_JOINED";
inline constexpr const char* S2C_PLAYER_JOINED = "PLAYER_JOINED";
inline constexpr const char* S2C_PLAYER_LEFT = "PLAYER_LEFT";

// Error codes.
inline constexpr const char* ERR_NICK_TAKEN = "NICK_TAKEN";
inline constexpr const char* ERR_ROOM_FULL = "ROOM_FULL";
inline constexpr const char* ERR_GAME_ALREADY_STARTED = "GAME_ALREADY_STARTED";
inline constexpr const char* ERR_ROOM_NOT_FOUND = "ROOM_NOT_FOUND";

// Room statuses and leave reasons.
inline constexpr const char* ROOM_STATUS_WAITING = "waiting";
inline constexpr const char* ROOM_STATUS_IN_PROGRESS = "in_progress";
inline constexpr const char* LEAVE_VOLUNTARY = "voluntary";
inline constexpr const char* LEAVE_DISCONNECT = "disconnect";
inline constexpr const char* LEAVE_TIMEOUT = "timeout";

struct Message {
    std::string code;
    std::vector<std::string> args;
};

//statistics about one room
struct RoomSummary {
    int id = 0;
    std::string status;
    int players = 0;
    std::string name;
};

//player data inside the room
struct RoomPlayer {
    int id = 0;
    std::string nick;
};

inline Message makeMessage(std::string code, std::vector<std::string> args = {}) {
    return Message{std::move(code), std::move(args)};
}

// Encodes a message into one line (without the trailing '\n').
std::string encodeMessage(const Message& msg);

// Decodes one line (without the trailing '\n'). Returns false if malformed.
bool decodeMessage(const std::string& line, Message& out);

// Parses a non-negative decimal integer argument.
bool parseInt(const std::string& text, int& out);

// Nick and room names cannot contain protocol delimiters.
bool isValidName(const std::string& value);

// List fields: "id:nick;id:nick" and "id:status:players:name;...".
std::string encodePlayerList(const std::vector<RoomPlayer>& players);
std::string encodeRoomList(const std::vector<RoomSummary>& rooms);

} // namespace proto
