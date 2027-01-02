#pragma once

#include "server.hpp"
#include <string>
#include <vector>

//Server side room data 
struct Room {
    int id = 0;
    std::string name;
    std::string status = proto::ROOM_STATUS_WAITING;
    int leaderId = 0;
    std::vector<int> members; // join order. ids of the players
};

void sendLobbySnapshot(Connection& conn);
bool removePlayerFromRoom(int playerId, const std::string& reason);
void createRoom(Connection& conn, const proto::Message& msg);
void joinRoom(Connection& conn, const proto::Message& msg);
void handleLeaveRoom(Connection& conn);
