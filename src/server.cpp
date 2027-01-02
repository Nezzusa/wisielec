#include "rooms.hpp"
#include "server.hpp"
#include <arpa/inet.h>
#include <cerrno>
#include <charconv>
#include <csignal>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <fcntl.h>
#include <fstream>
#include <netinet/in.h>
#include <poll.h>
#include <string>
#include <sys/socket.h>
#include <unistd.h>
#include <unordered_map>
#include <utility>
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

//Parses a line from the config file
//Converts the string to numbers
//Assignes values to config struct
bool parseConfigLine(const std::string& line, Config& configFile) {
    if (line.empty() || line[0] == '#') {
        return true;
    }
    const size_t eq = line.find('=');
    if (eq == std::string::npos) {
        return true;
    }
    const std::string key = line.substr(0, eq);
    const std::string value = line.substr(eq + 1);

    int parsedNumber = 0;
    const char* begin = value.data();
    const char* end = begin + value.size();
    std::from_chars(begin, end, parsedNumber);
    

    //Config separator
    if (key == "port") {
        configFile.port = parsedNumber;
    } else if (key == "max_players") {
        configFile.maxPlayers = parsedNumber;
    } else if (key == "max_errors") {
        configFile.maxErrors = parsedNumber;
    }

    return true;
}

//Loads config file 
bool loadConfig(const std::string& path, Config& configFile) {
    std::ifstream file(path);
    if (!file) {
        std::printf("Config not found, using defaults\n");
        return true;
    }
    std::string line;
    
    while (std::getline(file, line)) {
        if (!line.empty() && line.back() == '\r') {
            line.pop_back();
        }
        if (!parseConfigLine(line, configFile)) {
            std::printf("Invalid config line:\n");
            return false;
        }
    }
    return true;
}


//Accepts a client and adds the connection to the list
void acceptClients(int servFd) {
    while (true) {
        const int fd = accept(servFd, nullptr, nullptr);
        if (fd == -1) {
            if (errno == EAGAIN || errno == EWOULDBLOCK) {
                break; //break when queue is empty
            }
            if (errno == EINTR) {
                continue;
            }
            std::perror("accept");
            break;
        }
        //Set nonblicking socket as they stary blocking
        setNonBlocking(fd);
        Connection conn;
        conn.fd = fd;
        clientConnections.push_back(std::move(conn));
    }
}

void flush(Connection& conn) {
    while (conn.dataSent < conn.outBuf.size()) {
        const ssize_t sent = send(conn.fd, conn.outBuf.data() + conn.dataSent,
                                  conn.outBuf.size() - conn.dataSent, MSG_NOSIGNAL);
        if (sent > 0) {
            conn.dataSent += static_cast<size_t>(sent);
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

void sendMessage(Connection& conn, const proto::Message& msg) {
    conn.outBuf += proto::encodeMessage(msg);
    conn.outBuf.push_back('\n');
    flush(conn);
}

void sendError(Connection& conn, const std::string& errorCode) {
    sendMessage(conn, proto::makeMessage(proto::S2C_ERROR, {errorCode}));
}

Connection* findConnectionByPlayerId(int playerId) {
    for (Connection& conn : clientConnections) {
        if (!conn.closed && conn.playerId == playerId) {
            return &conn;
        }
    }
    return nullptr;
}

void handleLogin(Connection& conn, const proto::Message& msg) {
    if (msg.args.size() != 1 || !proto::isValidName(msg.args[0])) {
        conn.closed = true;
        return;
    }
    const std::string& nick = msg.args[0];
    if (nicks.find(nick) != nicks.end()) {
        sendError(conn, proto::ERR_NICK_TAKEN);
        return;
    }

    const int id = nextPlayerId++;
    players[id] = Player{id, nick};
    nicks[nick] = id;
    conn.playerId = id;
    sendMessage(conn, proto::makeMessage(
                         proto::S2C_LOGIN_OK,
                         {std::to_string(id), std::to_string(config.maxPlayers),
                          std::to_string(config.maxErrors)}));
    sendLobbySnapshot(conn);
}

void handleMessage(Connection& conn, const proto::Message& msg) {
    const bool loggedIn = conn.playerId != 0;
    if (!loggedIn) {
        if (msg.code != proto::C2S_LOGIN) {
            conn.closed = true;
            return;
        }
        handleLogin(conn, msg);
        return;
    }
    if (msg.code == proto::C2S_LOGIN) {
        // Already logged in on this connection.
        conn.closed = true;
        return;
    }
    if (msg.code == proto::C2S_CREATE_ROOM) {
        createRoom(conn, msg);
    } else if (msg.code == proto::C2S_JOIN_ROOM) {
        joinRoom(conn, msg);
    } else if (msg.code == proto::C2S_LEAVE_ROOM) {
        handleLeaveRoom(conn);
    }
    // Other message codes are added in subsequent features.
}

void processMessages(Connection& conn) {
    while (!conn.closed) {
        const size_t newline = conn.inBuf.find('\n');
        if (newline == std::string::npos) {
            if (static_cast<int>(conn.inBuf.size()) > proto::MAX_LINE_LENGTH) {
                conn.closed = true;
            }
            break;
        }
        if (static_cast<int>(newline) > proto::MAX_LINE_LENGTH) {
            conn.closed = true;
            break;
        }
        std::string line = conn.inBuf.substr(0, newline);
        conn.inBuf.erase(0, newline + 1);
        if (!line.empty() && line.back() == '\r') {
            line.pop_back();
        }
        proto::Message msg;
        if (!proto::decodeMessage(line, msg)) {
            conn.closed = true;
            break;
        }
        handleMessage(conn, msg);
    }
}

void handleRead(Connection& conn) {
    char chunk[4096];
    while (true) {
        const ssize_t received = recv(conn.fd, chunk, sizeof(chunk), 0);
        if (received > 0) {
            conn.inBuf.append(chunk, static_cast<size_t>(received));
            processMessages(conn);
            if (conn.closed) {
                return;
            }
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
    std::string configPath;
    //Reads the configuration file - returns 1 if couldn't read the file and uses defaults
    if(argc > 1){
        configPath = argv[1];
    }else{
        configPath = "server.conf";
    }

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
        pfds.push_back({servFd, POLLIN, 0}); //server connection

        //each connection is set to POLLIN or POLLIN | POLLOUT if there is data to send
        for (const Connection& conn : clientConnections) {
            short events = POLLIN;
            if (conn.dataSent < conn.outBuf.size()) {
                events |= POLLOUT;
            }
            pfds.push_back({conn.fd, events, 0});
        }

        int ready = poll(pfds.data(), pfds.size(), -1);
        if (ready == -1) {
            if (errno == EINTR) {
                continue; //Signal interruption ignore
            }
            std::perror("poll");
            break;
        }

        size_t polledConnections = clientConnections.size();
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
                clientConnections[i].dataSent == clientConnections[i].outBuf.size()) {
                clientConnections[i].closed = true;
            }
        }
        cleanupClosed();
    }

    close(servFd);
    return 0;
}
