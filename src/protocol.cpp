#include "protocol.hpp"
#include <charconv>
#include <system_error>

namespace proto {

namespace {

std::vector<std::string> split(const std::string& text, char delimiter) {
    std::vector<std::string> parts;
    size_t start = 0;
    while (true) {
        const size_t pos = text.find(delimiter, start);
        if (pos == std::string::npos) {
            parts.push_back(text.substr(start));
            return parts;
        }
        parts.push_back(text.substr(start, pos - start));
        start = pos + 1;
    }
}

} // namespace

std::string encodeMessage(const Message& msg) {
    std::string line = msg.code;
    for (const std::string& arg : msg.args) {
        line.push_back('|');
        line += arg;
    }
    return line;
}

bool decodeMessage(const std::string& line, Message& out) {
    std::vector<std::string> parts = split(line, '|');
    if (parts.empty() || parts[0].empty()) {
        return false;
    }
    out.code = parts[0];
    out.args.assign(parts.begin() + 1, parts.end());
    return true;
}

bool parseInt(const std::string& text, int& out) {
    int parsed = 0;
    const char* begin = text.data();
    const char* end = begin + text.size();
    const auto result = std::from_chars(begin, end, parsed);
    if (result.ec != std::errc{} || result.ptr != end || parsed < 0) {
        return false;
    }
    out = parsed;
    return true;
}

bool isValidName(const std::string& value) {
    if (value.empty() || value.size() > 255) {
        return false;
    }
    for (const char c : value) {
        if (c == '|' || c == ';' || c == ':' || c == '\n' || c == '\r') {
            return false;
        }
    }
    return true;
}

std::string encodePlayerList(const std::vector<RoomPlayer>& players) {
    std::string list;
    for (size_t i = 0; i < players.size(); ++i) {
        if (i > 0) {
            list.push_back(';');
        }
        list += std::to_string(players[i].id);
        list.push_back(':');
        list += players[i].nick;
    }
    return list;
}

std::string encodeRoomList(const std::vector<RoomSummary>& rooms) {
    std::string list;
    for (size_t i = 0; i < rooms.size(); ++i) {
        if (i > 0) {
            list.push_back(';');
        }
        list += std::to_string(rooms[i].id);
        list.push_back(':');
        list += rooms[i].status;
        list.push_back(':');
        list += std::to_string(rooms[i].players);
        list.push_back(':');
        list += rooms[i].name;
    }
    return list;
}

} // namespace proto
