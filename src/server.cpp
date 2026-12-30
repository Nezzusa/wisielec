#include "rooms.hpp"
#include "server.hpp"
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

Config config;
std::vector<Connection> clientConnections;
std::unordered_map<int, Player> players;
std::unordered_map<std::string, int> nicks;
int nextPlayerId = 1;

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
        config.port = static_cast<int>(parsed);
    } else if (key == "max_players" && parsed >= 2 && parsed <= 255) {
        config.maxPlayers = static_cast<int>(parsed);
    } else if (key == "max_errors" && parsed >= 1 && parsed <= 255) {
        config.maxErrors = static_cast<int>(parsed);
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

void sendFrame(Connection& conn, int type, const std::vector<uint8_t>& payload) {
    const std::vector<uint8_t> bytes = proto::encodeFrame(type, payload);
    conn.outBuf.insert(conn.outBuf.end(), bytes.begin(), bytes.end());
    flush(conn);
}

void sendError(Connection& conn, int errorCode) {
    sendFrame(conn, proto::S2C_ERROR, {static_cast<uint8_t>(errorCode)});
}

Connection* findConnectionByPlayerId(int playerId) {
    for (Connection& conn : clientConnections) {
        if (!conn.closed && conn.playerId == playerId) {
            return &conn;
        }
    }
    return nullptr;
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
    if (nicks.find(nick) != nicks.end()) {
        sendError(conn, proto::ERR_NICK_TAKEN);
        return;
    }

    const int id = nextPlayerId++;
    players[id] = Player{id, nick};
    nicks[nick] = id;
    conn.playerId = id;
    sendFrame(conn, proto::S2C_LOGIN_OK,
              proto::loginOkPayload(id, config.maxPlayers, config.maxErrors));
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
            const auto playerIt = players.find(conn.playerId);
            if (playerIt != players.end()) {
                nicks.erase(playerIt->second.nick);
                players.erase(playerIt);
            }
        }
        if (conn.fd != -1) {
            close(conn.fd);
        }
        clientConnections.erase(clientConnections.begin() + static_cast<long>(i));
    }
}

int main(int argc, char** argv) {
    std::signal(SIGPIPE, SIG_IGN);

    //Reads the configuration file - returns 1 if couldn't read the file and uses defaults
    const std::string configPath = (argc > 1) ? argv[1] : "server.conf";
    if (!loadConfig(configPath, config)) {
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
    serverAddr.sin_port = htons(static_cast<uint16_t>(config.port));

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
    std::fprintf(stderr, "Server listening on port %d\n", config.port);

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
