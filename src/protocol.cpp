#include "protocol.hpp"

namespace proto {

namespace {

void appendString(std::vector<uint8_t>& out, const std::string& value) {
    out.push_back(static_cast<uint8_t>(value.size()));
    out.insert(out.end(), value.begin(), value.end());
}

void appendRoomDetails(std::vector<uint8_t>& out, const RoomSummary& room) {
    appendU32(out, room.id);
    out.push_back(static_cast<uint8_t>(room.status));
    out.push_back(static_cast<uint8_t>(room.players));
    appendString(out, room.name);
}

void appendRoomPlayer(std::vector<uint8_t>& out, const RoomPlayer& player) {
    appendU32(out, player.id);
    appendString(out, player.nick);
}

} // namespace

std::vector<uint8_t> encodeFrame(int type, const std::vector<uint8_t>& payload) {
    std::vector<uint8_t> frame;
    frame.reserve(HEADER_SIZE + payload.size());
    frame.push_back(static_cast<uint8_t>(type));
    appendU16(frame, static_cast<int>(payload.size()));
    frame.insert(frame.end(), payload.begin(), payload.end());
    return frame;
}

ParseResult parseFrame(const std::vector<uint8_t>& buf, Frame& out, size_t& consumed) {
    if (buf.size() < static_cast<size_t>(HEADER_SIZE)) {
        return ParseResult::Incomplete;
    }
    const int type = buf[0];
    const int len = readU16(buf.data() + 1);
    if (len > MAX_PAYLOAD) {
        return ParseResult::Malformed;
    }
    if (buf.size() < static_cast<size_t>(HEADER_SIZE + len)) {
        return ParseResult::Incomplete;
    }
    out.type = type;
    out.payload.assign(buf.begin() + HEADER_SIZE, buf.begin() + HEADER_SIZE + len);
    consumed = HEADER_SIZE + len;
    return ParseResult::Ok;
}

void appendU16(std::vector<uint8_t>& out, int value) {
    out.push_back(static_cast<uint8_t>((value >> 8) & 0xFF));
    out.push_back(static_cast<uint8_t>(value & 0xFF));
}

void appendU32(std::vector<uint8_t>& out, int value) {
    out.push_back(static_cast<uint8_t>((value >> 24) & 0xFF));
    out.push_back(static_cast<uint8_t>((value >> 16) & 0xFF));
    out.push_back(static_cast<uint8_t>((value >> 8) & 0xFF));
    out.push_back(static_cast<uint8_t>(value & 0xFF));
}

int readU16(const uint8_t* data) {
    return (static_cast<int>(data[0]) << 8) | static_cast<int>(data[1]);
}

int readU32(const uint8_t* data) {
    return static_cast<int>((static_cast<unsigned int>(data[0]) << 24) |
                            (static_cast<unsigned int>(data[1]) << 16) |
                            (static_cast<unsigned int>(data[2]) << 8) |
                            static_cast<unsigned int>(data[3]));
}

std::vector<uint8_t> loginOkPayload(int playerId, int maxPlayers, int maxErrors) {
    std::vector<uint8_t> payload;
    payload.reserve(6);
    appendU32(payload, playerId);
    payload.push_back(static_cast<uint8_t>(maxPlayers));
    payload.push_back(static_cast<uint8_t>(maxErrors));
    return payload;
}

std::vector<uint8_t> lobbySnapshotPayload(const std::vector<RoomSummary>& rooms) {
    std::vector<uint8_t> payload;
    appendU16(payload, static_cast<int>(rooms.size()));
    for (const RoomSummary& room : rooms) {
        appendRoomDetails(payload, room);
    }
    return payload;
}

std::vector<uint8_t> roomUpdatedPayload(const RoomSummary& room) {
    std::vector<uint8_t> payload;
    appendRoomDetails(payload, room);
    return payload;
}

std::vector<uint8_t> roomRemovedPayload(int roomId) {
    std::vector<uint8_t> payload;
    appendU32(payload, roomId);
    return payload;
}

std::vector<uint8_t> roomJoinedPayload(int roomId, int leaderId,
                                       const std::vector<RoomPlayer>& players) {
    std::vector<uint8_t> payload;
    appendU32(payload, roomId);
    appendU32(payload, leaderId);
    payload.push_back(static_cast<uint8_t>(players.size()));
    for (const RoomPlayer& player : players) {
        appendRoomPlayer(payload, player);
    }
    return payload;
}

std::vector<uint8_t> playerJoinedPayload(const RoomPlayer& player) {
    std::vector<uint8_t> payload;
    appendRoomPlayer(payload, player);
    return payload;
}

std::vector<uint8_t> playerLeftPayload(int playerId, int newLeaderId, int reason) {
    std::vector<uint8_t> payload;
    appendU32(payload, playerId);
    appendU32(payload, newLeaderId);
    payload.push_back(static_cast<uint8_t>(reason));
    return payload;
}

} // namespace proto
