#pragma once

#include "server.hpp"
#include <string>
#include <vector>

//room data
struct Room {
    int id = 0;
    std::string name;
    int status = proto::ROOM_STATUS_WAITING;
    int leaderId = 0;
    std::vector<int> members; // join order; front() is the longest waiting
};

void sendLobbySnapshot(Connection& conn);
bool removePlayerFromRoom(int playerId, int reason);
void handleCreateRoom(Connection& conn, const std::vector<uint8_t>& payload);
void handleJoinRoom(Connection& conn, const std::vector<uint8_t>& payload);
void handleLeaveRoom(Connection& conn);
