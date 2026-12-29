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

class Server {
public:
    explicit Server(Config config) : config_(config) {}

    bool start() {
        listener_ = socket(AF_INET, SOCK_STREAM, 0);
        if (listener_ == -1) {
            std::perror("socket");
            return false;
        }
        int reuse = 1;
        if (setsockopt(listener_, SOL_SOCKET, SO_REUSEADDR, &reuse, sizeof(reuse)) == -1) {
            std::perror("setsockopt");
            closeListener();
            return false;
        }

        sockaddr_in addr{};
        addr.sin_family = AF_INET;
        addr.sin_addr.s_addr = htonl(INADDR_ANY);
        addr.sin_port = htons(config_.port);

        if (bind(listener_, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) == -1) {
            std::perror("bind");
            closeListener();
            return false;
        }
        if (listen(listener_, SOMAXCONN) == -1) {
            std::perror("listen");
            closeListener();
            return false;
        }
        setNonBlocking(listener_);
        std::fprintf(stderr, "Server listening on port %u\n", config_.port);
        return true;
    }

    void run() {
        while (true) {
            std::vector<pollfd> pfds;
            pfds.reserve(connections_.size() + 1);
            pfds.push_back({listener_, POLLIN, 0});
            for (const Connection& conn : connections_) {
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

            const size_t polledConnections = connections_.size();
            if (pfds[0].revents & POLLIN) {
                acceptClients();
            }
            for (size_t i = 0; i < polledConnections; ++i) {
                const short revents = pfds[i + 1].revents;
                if (revents == 0) {
                    continue;
                }
                if (revents & (POLLERR | POLLNVAL)) {
                    connections_[i].closed = true;
                    continue;
                }
                if (revents & (POLLIN | POLLHUP)) {
                    handleRead(connections_[i]);
                }
                if (!connections_[i].closed && (revents & POLLOUT)) {
                    flush(connections_[i]);
                }
                if (!connections_[i].closed && (revents & POLLHUP) &&
                    connections_[i].outSent == connections_[i].outBuf.size()) {
                    connections_[i].closed = true;
                }
            }
            cleanupClosed();
        }
        closeListener();
    }

private:
    void acceptClients() {
        while (true) {
            sockaddr_in clientAddr{};
            socklen_t addrLen = sizeof(clientAddr);
            const int fd = accept(listener_, reinterpret_cast<sockaddr*>(&clientAddr), &addrLen);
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
            connections_.push_back(std::move(conn));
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
        if (nicks_.find(nick) != nicks_.end()) {
            sendError(conn, proto::ERR_NICK_TAKEN);
            return;
        }

        const uint32_t id = nextPlayerId_++;
        players_[id] = Player{id, nick};
        nicks_[nick] = id;
        conn.playerId = id;
        sendFrame(conn, proto::S2C_LOGIN_OK,
                  proto::loginOkPayload(id, config_.maxPlayers, config_.maxErrors));
    }

    void sendError(Connection& conn, uint8_t errorCode) {
        sendFrame(conn, proto::S2C_ERROR, {errorCode});
    }

    void sendFrame(Connection& conn, uint8_t type, const std::vector<uint8_t>& payload) {
        const std::vector<uint8_t> bytes = proto::encodeFrame(type, payload);
        conn.outBuf.insert(conn.outBuf.end(), bytes.begin(), bytes.end());
        flush(conn);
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

    void cleanupClosed() {
        size_t i = 0;
        while (i < connections_.size()) {
            if (!connections_[i].closed) {
                ++i;
                continue;
            }
            Connection& conn = connections_[i];
            if (conn.playerId != 0) {
                const auto playerIt = players_.find(conn.playerId);
                if (playerIt != players_.end()) {
                    nicks_.erase(playerIt->second.nick);
                    players_.erase(playerIt);
                }
            }
            if (conn.fd != -1) {
                close(conn.fd);
            }
            connections_.erase(connections_.begin() + static_cast<long>(i));
        }
    }

    void closeListener() {
        if (listener_ != -1) {
            close(listener_);
            listener_ = -1;
        }
    }

    Config config_;
    int listener_ = -1;
    std::vector<Connection> connections_;
    std::unordered_map<uint32_t, Player> players_;
    std::unordered_map<std::string, uint32_t> nicks_;
    uint32_t nextPlayerId_ = 1;
};

} // namespace

int main(int argc, char** argv) {
    std::signal(SIGPIPE, SIG_IGN);

    Config config;
    const std::string configPath = (argc > 1) ? argv[1] : "server.conf";
    if (!loadConfig(configPath, config)) {
        return 1;
    }

    Server server(config);
    if (!server.start()) {
        return 1;
    }
    server.run();
    return 0;
}
