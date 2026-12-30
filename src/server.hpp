#pragma once

#include "protocol.hpp"
#include <string>
#include <unordered_map>
#include <vector>

//default values in case we forget the config file
struct Config {
    int port = 8888;
    int maxPlayers = 6;
    int maxErrors = 6;
};

//player data
struct Player {
    int id = 0;
    std::string nick;
    int roomId = 0; // 0 = in lobby
};

//connection data
struct Connection {
    int fd = -1;
    std::string inBuf;
    std::string outBuf;
    size_t dataSent = 0;
    bool closed = false;
    int playerId = 0; // 0 = not logged in
};

extern Config config;
extern std::vector<Connection> clientConnections;
extern std::unordered_map<int, Player> players;
extern std::unordered_map<std::string, int> nicks;

void sendMessage(Connection& conn, const proto::Message& msg);
void sendError(Connection& conn, const std::string& errorCode);
Connection* findConnectionByPlayerId(int playerId);
