#include "rooms.hpp"
#include <algorithm>
#include <map>

namespace {

//stores every created room in order
std::map<int, Room> rooms;
int nextRoomId = 1;

//returns a client-side onformation about the current Room
proto::RoomSummary roomSummary(const Room& room) {
    return proto::RoomSummary{room.id, room.status,static_cast<int>(room.members.size()), room.name};
}


//adds a nick for every player in the room
std::vector<proto::RoomPlayer> roomPlayer(const Room& room) {
    std::vector<proto::RoomPlayer> playerList;
    for (const int playerId : room.members) {
        const auto it = players.find(playerId);
        if (it != players.end()) {
            playerList.push_back(proto::RoomPlayer{playerId, it->second.nick});
        }
    }
    return playerList;
}

//makes a message about updated room status to be sent to lobby
proto::Message roomUpdatedMessage(const Room& room) {
    return proto::makeMessage(proto::S2C_ROOM_UPDATED,
                            {std::to_string(room.id), room.name, room.status,
                            std::to_string(room.members.size())});
}

// Sends a message to every logged-in player who is currently in the lobby.
void broadcastToLobby(const proto::Message& msg) {
    for (Connection& conn : clientConnections) {
        if (conn.closed || conn.playerId == 0) {
            continue;
        }
        const auto it = players.find(conn.playerId);
        if (it != players.end() && it->second.roomId == 0) {
            sendMessage(conn, msg);
        }
    }
}

//Here we will keep all the message broadcasts for rooms: \/

void broadcastRoomUpdated(const Room& room) {
    broadcastToLobby(roomUpdatedMessage(room));
}

} 



//Sends a looby snapshot to the client with room names
void sendLobbySnapshot(Connection& conn) {
    std::vector<proto::RoomSummary> summaries;
    for (const auto& room : rooms) {
        summaries.push_back(roomSummary(room.second)); //Room struct
    }
    if (summaries.empty()) {
        sendMessage(conn, proto::makeMessage(proto::S2C_LOBBY_SNAPSHOT)); //no rooms
    } else {
        sendMessage(conn, proto::makeMessage(proto::S2C_LOBBY_SNAPSHOT,{proto::encodeRoomList(summaries)})); // at least one room
    }
}

//creates a new room
void createRoom(Connection& conn, const proto::Message& msg) {
    if (msg.args.size() != 1 || !proto::isValidName(msg.args[0])) {
        conn.closed = true;
        return;
    }
    auto playerIt = players.find(conn.playerId);
    if (playerIt == players.end() || playerIt->second.roomId != 0) {
        return;
    }

    Room room;
    room.id = nextRoomId++;
    room.name = msg.args[0];
    room.leaderId = conn.playerId;
    room.members.push_back(conn.playerId);
    rooms[room.id] = room;
    playerIt->second.roomId = room.id;

    sendMessage(conn, proto::makeMessage(proto::S2C_ROOM_JOINED,
                        {std::to_string(room.id), std::to_string(room.leaderId),
                        proto::encodePlayerList(roomPlayer(room))}));
    broadcastRoomUpdated(room);
}

void joinRoom(Connection& conn, const proto::Message& msg) {
    int roomId = 0;
    if (msg.args.size() != 1 || !proto::parseInt(msg.args[0], roomId)) {
        conn.closed = true;
        return;
    }
    auto playerIt = players.find(conn.playerId);
    if (playerIt == players.end() || playerIt->second.roomId != 0) {
        return;
    }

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

    sendMessage(conn, proto::makeMessage(
                    proto::S2C_ROOM_JOINED,
                    {std::to_string(room.id), std::to_string(room.leaderId),
                    proto::encodePlayerList(roomPlayer(room))}));
    
    const proto::Message playerJoined = proto::makeMessage(proto::S2C_PLAYER_JOINED, 
                    {std::to_string(conn.playerId), playerIt->second.nick});
    
    for (const int playerId : room.members) {
        if (playerId == conn.playerId) {
            continue;
        }
        Connection* other = findConnectionByPlayerId(playerId);
        if (other != nullptr) {
            sendMessage(*other, playerJoined);
        }
    }
    broadcastRoomUpdated(room);
}

// Removes the player from their room and broadcasts the consequences.
// Returns true if the player was in a room.
bool removePlayerFromRoom(int playerId, const std::string& reason) {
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
        broadcastToLobby(proto::makeMessage(proto::S2C_ROOM_REMOVED, {std::to_string(roomId)}));
        return true;
    }

    if (room.leaderId == playerId) {
        room.leaderId = room.members.front();
    }
    const proto::Message left = proto::makeMessage(
        proto::S2C_PLAYER_LEFT,
        {std::to_string(playerId), std::to_string(room.leaderId), reason});
    for (const int memberId : room.members) {
        Connection* other = findConnectionByPlayerId(memberId);
        if (other != nullptr) {
            sendMessage(*other, left);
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
