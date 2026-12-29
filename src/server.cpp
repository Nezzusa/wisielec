#include "protocol.hpp"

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

struct Config {
    uint16_t port = 8888;
    uint8_t maxPlayers = 6;
    uint8_t maxErrors = 6;
};

struct Player {
    uint32_t id = 0;
    std::string nick;
};

struct Connection {
    int fd = -1;
    std::vector<uint8_t> inBuf;
    std::vector<uint8_t> outBuf;
    size_t outSent = 0;
    bool closed = false;
    uint32_t playerId = 0; // 0 = not logged in
};

int g_listener = -1;
Config g_config;
std::vector<Connection> g_connections;
std::unordered_map<uint32_t, Player> g_players;
std::unordered_map<std::string, uint32_t> g_nicks;
uint32_t g_nextPlayerId = 1;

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

void acceptClients() {
    while (true) {
        sockaddr_in clientAddr{};
        socklen_t addrLen = sizeof(clientAddr);
        const int fd = accept(g_listener, reinterpret_cast<sockaddr*>(&clientAddr), &addrLen);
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
        g_connections.push_back(std::move(conn));
    }
}

void flush(Connection& conn) {
    while (conn.outSent < conn.outBuf.size()) {
        const ssize_t sent = send(conn.fd, conn.outBuf.data() + conn.outSent,
                                  conn.outBuf.size() - conn.outSent, MSG_NOSIGNAL);
        if (sent > 0) {
            conn.outSent += static_cast<size_t>(sent);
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
    conn.outSent = 0;
}

void sendFrame(Connection& conn, uint8_t type, const std::vector<uint8_t>& payload) {
    const std::vector<uint8_t> bytes = proto::encodeFrame(type, payload);
    conn.outBuf.insert(conn.outBuf.end(), bytes.begin(), bytes.end());
    flush(conn);
}

void sendError(Connection& conn, uint8_t errorCode) {
    sendFrame(conn, proto::S2C_ERROR, {errorCode});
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
    // Other message types are added in subsequent features.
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
    while (i < g_connections.size()) {
        if (!g_connections[i].closed) {
            ++i;
            continue;
        }
        Connection& conn = g_connections[i];
        if (conn.playerId != 0) {
            const auto playerIt = g_players.find(conn.playerId);
            if (playerIt != g_players.end()) {
                g_nicks.erase(playerIt->second.nick);
                g_players.erase(playerIt);
            }
        }
        if (conn.fd != -1) {
            close(conn.fd);
        }
        g_connections.erase(g_connections.begin() + static_cast<long>(i));
    }
}

} // namespace

int main(int argc, char** argv) {
    std::signal(SIGPIPE, SIG_IGN);

    const std::string configPath = (argc > 1) ? argv[1] : "server.conf";
    if (!loadConfig(configPath, g_config)) {
        return 1;
    }

    g_listener = socket(AF_INET, SOCK_STREAM, 0);
    if (g_listener == -1) {
        std::perror("socket");
        return 1;
    }
    int reuse = 1;
    if (setsockopt(g_listener, SOL_SOCKET, SO_REUSEADDR, &reuse, sizeof(reuse)) == -1) {
        std::perror("setsockopt");
        close(g_listener);
        return 1;
    }

    sockaddr_in serverAddr{};
    serverAddr.sin_family = AF_INET;
    serverAddr.sin_addr.s_addr = htonl(INADDR_ANY);
    serverAddr.sin_port = htons(g_config.port);

    if (bind(g_listener, reinterpret_cast<sockaddr*>(&serverAddr), sizeof(serverAddr)) == -1) {
        std::perror("bind");
        close(g_listener);
        return 1;
    }
    if (listen(g_listener, SOMAXCONN) == -1) {
        std::perror("listen");
        close(g_listener);
        return 1;
    }
    setNonBlocking(g_listener);
    std::fprintf(stderr, "Server listening on port %u\n", g_config.port);

    // main server loop
    while (true) {
        std::vector<pollfd> pfds;
        pfds.reserve(g_connections.size() + 1);
        pfds.push_back({g_listener, POLLIN, 0});
        for (const Connection& conn : g_connections) {
            short events = POLLIN;
            if (conn.outSent < conn.outBuf.size()) {
                events |= POLLOUT;
            }
            pfds.push_back({conn.fd, events, 0});
        }

        const int ready = poll(pfds.data(), pfds.size(), -1);
        if (ready == -1) {
            if (errno == EINTR) {
                continue;
            }
            std::perror("poll");
            break;
        }

        const size_t polledConnections = g_connections.size();
        if (pfds[0].revents & POLLIN) {
            acceptClients();
        }
        for (size_t i = 0; i < polledConnections; ++i) {
            const short revents = pfds[i + 1].revents;
            if (revents == 0) {
                continue;
            }
            if (revents & (POLLERR | POLLNVAL)) {
                g_connections[i].closed = true;
                continue;
            }
            if (revents & (POLLIN | POLLHUP)) {
                handleRead(g_connections[i]);
            }
            if (!g_connections[i].closed && (revents & POLLOUT)) {
                flush(g_connections[i]);
            }
            if (!g_connections[i].closed && (revents & POLLHUP) &&
                g_connections[i].outSent == g_connections[i].outBuf.size()) {
                g_connections[i].closed = true;
            }
        }
        cleanupClosed();
    }

    close(g_listener);
    return 0;
}
