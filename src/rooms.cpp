#include "rooms.hpp"
#include <algorithm>

namespace {

std::unordered_map<int, Room> rooms;
int nextRoomId = 1;

proto::RoomSummary roomSummary(const Room& room) {
    return proto::RoomSummary{room.id, room.status,
                              static_cast<int>(room.members.size()), room.name};
}

std::vector<proto::RoomPlayer> roomPlayers(const Room& room) {
    std::vector<proto::RoomPlayer> result;
    result.reserve(room.members.size());
    for (const int playerId : room.members) {
        const auto it = players.find(playerId);
        if (it != players.end()) {
            result.push_back(proto::RoomPlayer{playerId, it->second.nick});
        }
    }
    return result;
}

// Sends a frame to every logged-in player who is currently in the lobby.
void broadcastToLobby(int type, const std::vector<uint8_t>& payload) {
    for (Connection& conn : clientConnections) {
        if (conn.closed || conn.playerId == 0) {
            continue;
        }
        const auto it = players.find(conn.playerId);
        if (it != players.end() && it->second.roomId == 0) {
            sendFrame(conn, type, payload);
        }
    }
}

void broadcastRoomUpdated(const Room& room) {
    broadcastToLobby(proto::S2C_ROOM_UPDATED, proto::roomUpdatedPayload(roomSummary(room)));
}

} // namespace

void sendLobbySnapshot(Connection& conn) {
    std::vector<proto::RoomSummary> snapshot;
    snapshot.reserve(rooms.size());
    for (const auto& entry : rooms) {
        snapshot.push_back(roomSummary(entry.second));
    }
    std::sort(snapshot.begin(), snapshot.end(),
              [](const proto::RoomSummary& a, const proto::RoomSummary& b) {
                  return a.id < b.id;
              });
    sendFrame(conn, proto::S2C_LOBBY_SNAPSHOT, proto::lobbySnapshotPayload(snapshot));
}

void handleCreateRoom(Connection& conn, const std::vector<uint8_t>& payload) {
    if (payload.empty()) {
        conn.closed = true;
        return;
    }
    const size_t nameLen = payload[0];
    if (nameLen == 0 || payload.size() != 1 + nameLen) {
        conn.closed = true;
        return;
    }
    auto playerIt = players.find(conn.playerId);
    if (playerIt == players.end() || playerIt->second.roomId != 0) {
        return;
    }

    Room room;
    room.id = nextRoomId++;
    room.name.assign(payload.begin() + 1, payload.end());
    room.leaderId = conn.playerId;
    room.members.push_back(conn.playerId);
    rooms[room.id] = room;
    playerIt->second.roomId = room.id;

    sendFrame(conn, proto::S2C_ROOM_JOINED,
              proto::roomJoinedPayload(room.id, room.leaderId, roomPlayers(room)));
    broadcastRoomUpdated(room);
}

void handleJoinRoom(Connection& conn, const std::vector<uint8_t>& payload) {
    if (payload.size() != 4) {
        conn.closed = true;
        return;
    }
    auto playerIt = players.find(conn.playerId);
    if (playerIt == players.end() || playerIt->second.roomId != 0) {
        return;
    }

    const int roomId = proto::readU32(payload.data());
    const auto roomIt = rooms.find(roomId);
    if (roomIt == rooms.end()) {
        sendError(conn, proto::ERR_ROOM_NOT_FOUND);
        return;
    }
    Room& room = roomIt->second;
    if (room.status != proto::ROOM_STATUS_WAITING) {
        sendError(conn, proto::ERR_GAME_ALREADY_STARTED);
        return;
    }
    if (static_cast<int>(room.members.size()) >= config.maxPlayers) {
        sendError(conn, proto::ERR_ROOM_FULL);
        return;
    }

    room.members.push_back(conn.playerId);
    playerIt->second.roomId = room.id;

    sendFrame(conn, proto::S2C_ROOM_JOINED,
              proto::roomJoinedPayload(room.id, room.leaderId, roomPlayers(room)));
    const std::vector<uint8_t> joined =
        proto::playerJoinedPayload(proto::RoomPlayer{conn.playerId, playerIt->second.nick});
    for (const int playerId : room.members) {
        if (playerId == conn.playerId) {
            continue;
        }
        Connection* other = findConnectionByPlayerId(playerId);
        if (other != nullptr) {
            sendFrame(*other, proto::S2C_PLAYER_JOINED, joined);
        }
    }
    broadcastRoomUpdated(room);
}

// Removes the player from their room and broadcasts the consequences.
// Returns true if the player was in a room.
bool removePlayerFromRoom(int playerId, int reason) {
    auto playerIt = players.find(playerId);
    if (playerIt == players.end() || playerIt->second.roomId == 0) {
        return false;
    }
    const int roomId = playerIt->second.roomId;
    playerIt->second.roomId = 0;

    const auto roomIt = rooms.find(roomId);
    if (roomIt == rooms.end()) {
        return false;
    }
    Room& room = roomIt->second;
    room.members.erase(std::remove(room.members.begin(), room.members.end(), playerId),
                       room.members.end());

    if (room.members.empty()) {
        rooms.erase(roomIt);
        broadcastToLobby(proto::S2C_ROOM_REMOVED, proto::roomRemovedPayload(roomId));
        return true;
    }

    if (room.leaderId == playerId) {
        room.leaderId = room.members.front();
    }
    const std::vector<uint8_t> left = proto::playerLeftPayload(playerId, room.leaderId, reason);
    for (const int memberId : room.members) {
        Connection* other = findConnectionByPlayerId(memberId);
        if (other != nullptr) {
            sendFrame(*other, proto::S2C_PLAYER_LEFT, left);
        }
    }
    broadcastRoomUpdated(room);
    return true;
}

void handleLeaveRoom(Connection& conn) {
    const bool left = removePlayerFromRoom(conn.playerId, proto::LEAVE_VOLUNTARY);
    if (left) {
        sendLobbySnapshot(conn);
    }
}
