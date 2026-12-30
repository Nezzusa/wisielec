#include "protocol.hpp"
#include <algorithm>
#include <arpa/inet.h>
#include <cerrno>
#include <csignal>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fcntl.h>
#include <fstream>
#include <netinet/in.h>
#include <poll.h>
#include <string>
#include <sys/socket.h>
#include <unistd.h>
#include <unordered_map>
#include <vector>

namespace {

//default values in case we forget the config file
struct Config {
    uint16_t port = 8888;
    uint8_t maxPlayers = 6;
    uint8_t maxErrors = 6;
};

//player data
struct Player {
    uint32_t id = 0;
    std::string nick;
    uint32_t roomId = 0; // 0 = in lobby
};

//room data
struct Room {
    uint32_t id = 0;
    std::string name;
    uint8_t status = proto::ROOM_STATUS_WAITING;
    uint32_t leaderId = 0;
    std::vector<uint32_t> members; // join order; front() is the longest waiting
};

//connection data 
struct Connection {
    int fd = -1;
    std::vector<uint8_t> inBuf;
    std::vector<uint8_t> outBuf;
    size_t dataSent = 0;
    bool closed = false;
    uint32_t playerId = 0; // 0 = not logged in
};

Config g_config;
std::vector<Connection> clientConnections;
std::unordered_map<uint32_t, Player> g_players;
std::unordered_map<std::string, uint32_t> g_nicks;
std::unordered_map<uint32_t, Room> g_rooms;
uint32_t g_nextPlayerId = 1;
uint32_t g_nextRoomId = 1;

void setNonBlocking(int fd) {
    int flags = fcntl(fd, F_GETFL, 0);
    if (flags != -1) {
        fcntl(fd, F_SETFL, flags | O_NONBLOCK);
    }
}

bool parseConfigLine(const std::string& line, Config& config) {
    if (line.empty() || line[0] == '#') {
        return true;
    }
    const size_t eq = line.find('=');
    if (eq == std::string::npos) {
        return true;
    }
    const std::string key = line.substr(0, eq);
    const std::string value = line.substr(eq + 1);
    char* end = nullptr;
    errno = 0;
    const long parsed = std::strtol(value.c_str(), &end, 10);
    if (errno != 0 || end == value.c_str() || *end != '\0') {
        return false;
    }
    if (key == "port" && parsed >= 1 && parsed <= 65535) {
        config.port = static_cast<uint16_t>(parsed);
    } else if (key == "max_players" && parsed >= 2 && parsed <= 255) {
        config.maxPlayers = static_cast<uint8_t>(parsed);
    } else if (key == "max_errors" && parsed >= 1 && parsed <= 255) {
        config.maxErrors = static_cast<uint8_t>(parsed);
    }
    return true;
}

bool loadConfig(const std::string& path, Config& config) {
    std::ifstream file(path);
    if (!file) {
        std::fprintf(stderr, "Config '%s' not found, using defaults\n", path.c_str());
        return true;
    }
    std::string line;
    while (std::getline(file, line)) {
        if (!line.empty() && line.back() == '\r') {
            line.pop_back();
        }
        if (!parseConfigLine(line, config)) {
            std::fprintf(stderr, "Invalid config line: %s\n", line.c_str());
            return false;
        }
    }
    return true;
}

void acceptClients(int servFd) {
    while (true) {
        sockaddr_in clientAddr{};
        socklen_t addrLen = sizeof(clientAddr);
        const int fd = accept(servFd, reinterpret_cast<sockaddr*>(&clientAddr), &addrLen);
        if (fd == -1) {
            if (errno == EAGAIN || errno == EWOULDBLOCK) {
                break;
            }
            if (errno == EINTR) {
                continue;
            }
            std::perror("accept");
            break;
        }
        setNonBlocking(fd);
        Connection conn;
        conn.fd = fd;
        clientConnections.push_back(std::move(conn));
    }
}

void flush(Connection& conn) {
    while (conn.dataSent
 < conn.outBuf.size()) {
        const ssize_t sent = send(conn.fd, conn.outBuf.data() + conn.dataSent
,
                                  conn.outBuf.size() - conn.dataSent
                            , MSG_NOSIGNAL);
        if (sent > 0) {
            conn.dataSent
     += static_cast<size_t>(sent);
            continue;
        }
        if (sent == -1 && errno == EINTR) {
            continue;
        }
        if (sent == -1 && (errno == EAGAIN || errno == EWOULDBLOCK)) {
            return;
        }
        conn.closed = true;
        return;
    }
    conn.outBuf.clear();
    conn.dataSent = 0;
}

void sendFrame(Connection& conn, uint8_t type, const std::vector<uint8_t>& payload) {
    const std::vector<uint8_t> bytes = proto::encodeFrame(type, payload);
    conn.outBuf.insert(conn.outBuf.end(), bytes.begin(), bytes.end());
    flush(conn);
}

void sendError(Connection& conn, uint8_t errorCode) {
    sendFrame(conn, proto::S2C_ERROR, {errorCode});
}

Connection* findConnectionByPlayerId(uint32_t playerId) {
    for (Connection& conn : clientConnections) {
        if (!conn.closed && conn.playerId == playerId) {
            return &conn;
        }
    }
    return nullptr;
}

proto::RoomSummary roomSummary(const Room& room) {
    return proto::RoomSummary{room.id, room.status,
                              static_cast<uint8_t>(room.members.size()), room.name};
}

std::vector<proto::RoomPlayer> roomPlayers(const Room& room) {
    std::vector<proto::RoomPlayer> players;
    players.reserve(room.members.size());
    for (const uint32_t playerId : room.members) {
        const auto it = g_players.find(playerId);
        if (it != g_players.end()) {
            players.push_back(proto::RoomPlayer{playerId, it->second.nick});
        }
    }
    return players;
}

// Sends a frame to every logged-in player who is currently in the lobby.
void broadcastToLobby(uint8_t type, const std::vector<uint8_t>& payload) {
    for (Connection& conn : clientConnections) {
        if (conn.closed || conn.playerId == 0) {
            continue;
        }
        const auto it = g_players.find(conn.playerId);
        if (it != g_players.end() && it->second.roomId == 0) {
            sendFrame(conn, type, payload);
        }
    }
}

void broadcastRoomUpdated(const Room& room) {
    broadcastToLobby(proto::S2C_ROOM_UPDATED, proto::roomUpdatedPayload(roomSummary(room)));
}

void sendLobbySnapshot(Connection& conn) {
    std::vector<proto::RoomSummary> rooms;
    rooms.reserve(g_rooms.size());
    for (const auto& entry : g_rooms) {
        rooms.push_back(roomSummary(entry.second));
    }
    std::sort(rooms.begin(), rooms.end(),
              [](const proto::RoomSummary& a, const proto::RoomSummary& b) {
                  return a.id < b.id;
              });
    sendFrame(conn, proto::S2C_LOBBY_SNAPSHOT, proto::lobbySnapshotPayload(rooms));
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
    auto playerIt = g_players.find(conn.playerId);
    if (playerIt == g_players.end() || playerIt->second.roomId != 0) {
        return;
    }

    Room room;
    room.id = g_nextRoomId++;
    room.name.assign(payload.begin() + 1, payload.end());
    room.leaderId = conn.playerId;
    room.members.push_back(conn.playerId);
    g_rooms[room.id] = room;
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
    auto playerIt = g_players.find(conn.playerId);
    if (playerIt == g_players.end() || playerIt->second.roomId != 0) {
        return;
    }

    const uint32_t roomId = proto::readU32(payload.data());
    const auto roomIt = g_rooms.find(roomId);
    if (roomIt == g_rooms.end()) {
        sendError(conn, proto::ERR_ROOM_NOT_FOUND);
        return;
    }
    Room& room = roomIt->second;
    if (room.status != proto::ROOM_STATUS_WAITING) {
        sendError(conn, proto::ERR_GAME_ALREADY_STARTED);
        return;
    }
    if (room.members.size() >= g_config.maxPlayers) {
        sendError(conn, proto::ERR_ROOM_FULL);
        return;
    }

    room.members.push_back(conn.playerId);
    playerIt->second.roomId = room.id;

    sendFrame(conn, proto::S2C_ROOM_JOINED,
              proto::roomJoinedPayload(room.id, room.leaderId, roomPlayers(room)));
    const std::vector<uint8_t> joined =
        proto::playerJoinedPayload(proto::RoomPlayer{conn.playerId, playerIt->second.nick});
    for (const uint32_t playerId : room.members) {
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
bool removePlayerFromRoom(uint32_t playerId, uint8_t reason) {
    auto playerIt = g_players.find(playerId);
    if (playerIt == g_players.end() || playerIt->second.roomId == 0) {
        return false;
    }
    const uint32_t roomId = playerIt->second.roomId;
    playerIt->second.roomId = 0;

    const auto roomIt = g_rooms.find(roomId);
    if (roomIt == g_rooms.end()) {
        return false;
    }
    Room& room = roomIt->second;
    room.members.erase(std::remove(room.members.begin(), room.members.end(), playerId),
                       room.members.end());

    if (room.members.empty()) {
        g_rooms.erase(roomIt);
        broadcastToLobby(proto::S2C_ROOM_REMOVED, proto::roomRemovedPayload(roomId));
        return true;
    }

    if (room.leaderId == playerId) {
        room.leaderId = room.members.front();
    }
    const std::vector<uint8_t> left = proto::playerLeftPayload(playerId, room.leaderId, reason);
    for (const uint32_t memberId : room.members) {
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

void handleLogin(Connection& conn, const std::vector<uint8_t>& payload) {
    if (payload.empty()) {
        conn.closed = true;
        return;
    }
    const size_t nickLen = payload[0];
    if (nickLen == 0 || payload.size() != 1 + nickLen) {
        conn.closed = true;
        return;
    }
    std::string nick(payload.begin() + 1, payload.end());
    if (g_nicks.find(nick) != g_nicks.end()) {
        sendError(conn, proto::ERR_NICK_TAKEN);
        return;
    }

    const uint32_t id = g_nextPlayerId++;
    g_players[id] = Player{id, nick};
    g_nicks[nick] = id;
    conn.playerId = id;
    sendFrame(conn, proto::S2C_LOGIN_OK,
              proto::loginOkPayload(id, g_config.maxPlayers, g_config.maxErrors));
    sendLobbySnapshot(conn);
}

void handleFrame(Connection& conn, const proto::Frame& frame) {
    const bool loggedIn = conn.playerId != 0;
    if (!loggedIn) {
        if (frame.type != proto::C2S_LOGIN) {
            conn.closed = true;
            return;
        }
        handleLogin(conn, frame.payload);
        return;
    }
    if (frame.type == proto::C2S_LOGIN) {
        // Already logged in on this connection.
        conn.closed = true;
        return;
    }
    switch (frame.type) {
    case proto::C2S_CREATE_ROOM:
        handleCreateRoom(conn, frame.payload);
        break;
    case proto::C2S_JOIN_ROOM:
        handleJoinRoom(conn, frame.payload);
        break;
    case proto::C2S_LEAVE_ROOM:
        handleLeaveRoom(conn);
        break;
    default:
        // Other message types are added in subsequent features.
        break;
    }
}

void processFrames(Connection& conn) {
    while (!conn.closed) {
        proto::Frame frame;
        size_t consumed = 0;
        const proto::ParseResult result = proto::parseFrame(conn.inBuf, frame, consumed);
        if (result == proto::ParseResult::Incomplete) {
            break;
        }
        if (result == proto::ParseResult::Malformed) {
            conn.closed = true;
            break;
        }
        conn.inBuf.erase(conn.inBuf.begin(), conn.inBuf.begin() + static_cast<long>(consumed));
        handleFrame(conn, frame);
    }
}

void handleRead(Connection& conn) {
    char chunk[4096];
    while (true) {
        const ssize_t received = recv(conn.fd, chunk, sizeof(chunk), 0);
        if (received > 0) {
            conn.inBuf.insert(conn.inBuf.end(), chunk, chunk + received);
            continue;
        }
        if (received == 0) {
            conn.closed = true;
            return;
        }
        if (errno == EINTR) {
            continue;
        }
        if (errno == EAGAIN || errno == EWOULDBLOCK) {
            break;
        }
        conn.closed = true;
        return;
    }
    processFrames(conn);
}

void cleanupClosed() {
    size_t i = 0;
    while (i < clientConnections.size()) {
        if (!clientConnections[i].closed) {
            ++i;
            continue;
        }
        Connection& conn = clientConnections[i];
        if (conn.playerId != 0) {
            removePlayerFromRoom(conn.playerId, proto::LEAVE_DISCONNECT);
            const auto playerIt = g_players.find(conn.playerId);
            if (playerIt != g_players.end()) {
                g_nicks.erase(playerIt->second.nick);
                g_players.erase(playerIt);
            }
        }
        if (conn.fd != -1) {
            close(conn.fd);
        }
        clientConnections.erase(clientConnections.begin() + static_cast<long>(i));
    }
}

} // namespace

int main(int argc, char** argv) {
    std::signal(SIGPIPE, SIG_IGN);

    //Reads the configuration file - returns 1 if couldn't read the file and uses defaults
    const std::string configPath = (argc > 1) ? argv[1] : "server.conf";
    if (!loadConfig(configPath, g_config)) {
        return 1;
    }

    //Server TCP socket
    int servFd = socket(AF_INET, SOCK_STREAM, 0);
    if (servFd == -1) {
        std::perror("Could not create a socket");
        return 1;
    }

    //Sets resuable port
    int reuse = 1;
    if (setsockopt(servFd, SOL_SOCKET, SO_REUSEADDR, &reuse, sizeof(reuse)) == -1) {
        std::perror("setsockopt error");
        close(servFd);
        return 1;
    }

    //Server conn config
    sockaddr_in serverAddr{};
    serverAddr.sin_family = AF_INET;
    serverAddr.sin_addr.s_addr = htonl(INADDR_ANY);
    serverAddr.sin_port = htons(g_config.port);

    if (bind(servFd, reinterpret_cast<sockaddr*>(&serverAddr), sizeof(serverAddr)) == -1) {
        std::perror("Could not bind the port");
        close(servFd);
        return 1;
    }
    //Somaxconn = 4096
    if (listen(servFd, SOMAXCONN) == -1) {
        std::perror("listen");
        close(servFd);
        return 1;
    }
    setNonBlocking(servFd);
    std::fprintf(stderr, "Server listening on port %u\n", g_config.port);

    // main server loop
    while (true) {
        //Creates a vector of poll fds with every server + client connection
        std::vector<pollfd> pfds;
        pfds.reserve(clientConnections.size() + 1);
        pfds.push_back({servFd, POLLIN, 0}); //server connection

        //each connection is set to POLLIN or POLLIN | POLLOUT if there is data to send
        for (const Connection& conn : clientConnections) {
            short events = POLLIN;
            if (conn.dataSent < conn.outBuf.size()) {
                events |= POLLOUT;
            }
            pfds.push_back({conn.fd, events, 0});
        }


        const int ready = poll(pfds.data(), pfds.size(), -1);
        if (ready == -1) {
            if (errno == EINTR) {
                continue; //Signal interruption ignore
            }
            std::perror("poll");
            break;
        }

        const size_t polledConnections = clientConnections.size();
        //Incomming data on server socket means incomming connection
        if (pfds[0].revents & POLLIN) {
            acceptClients(servFd);
        }


        for (size_t i = 0; i < polledConnections; ++i) {
            const short revents = pfds[i + 1].revents;
            if (revents == 0) {
                continue;
            }
            if (revents & (POLLERR | POLLNVAL)) {
                clientConnections[i].closed = true;
                continue;
            }
            if (revents & (POLLIN | POLLHUP)) {
                handleRead(clientConnections[i]);
            }
            if (!clientConnections[i].closed && (revents & POLLOUT)) {
                flush(clientConnections[i]);
            }
            if (!clientConnections[i].closed && (revents & POLLHUP) &&
                clientConnections[i].dataSent
         == clientConnections[i].outBuf.size()) {
                clientConnections[i].closed = true;
            }
        }
        cleanupClosed();
    }

    close(servFd);
    return 0;
}
