#include "settings_file.h"

#include <cctype>

namespace settings_file {

namespace {

// where the value that starts at `at` ends: past a quoted string, or before the blanks and comment after it
size_t ValueEnd(const std::string& line, size_t at) {
    if (at < line.size() && (line[at] == '"' || line[at] == '\'')) {
        const char quote = line[at];
        for (size_t i = at + 1; i < line.size(); i++) {
            if (line[i] == '\\' && quote == '"') i++;
            else if (line[i] == quote) return i + 1;
        }
        return line.size();
    }
    size_t end = line.find('#', at);
    if (end == std::string::npos) end = line.size();
    while (end > at && std::isspace(static_cast<unsigned char>(line[end - 1]))) end--;
    return end;
}

}  // namespace

std::string WithValues(const std::string& text, const std::map<std::string, std::string>& values) {
    std::map<std::string, std::string> left = values;
    std::string out;
    bool top = true;  // before any [table]
    size_t tables = std::string::npos;  // where the first one starts in `out`
    for (size_t at = 0; at < text.size();) {
        size_t nl = text.find('\n', at);
        const size_t next = nl == std::string::npos ? text.size() : nl + 1;
        std::string line = text.substr(at, next - at);
        at = next;
        const size_t k = line.find_first_not_of(" \t");
        if (top && k != std::string::npos && line[k] == '[') {
            top = false;
            tables = out.size();
        }
        if (top && k != std::string::npos && line[k] != '#') {
            const size_t eq = line.find('=', k);
            if (eq != std::string::npos) {
                size_t ke = eq;
                while (ke > k && (line[ke - 1] == ' ' || line[ke - 1] == '\t')) ke--;
                auto it = left.find(line.substr(k, ke - k));
                if (it != left.end()) {
                    size_t v = line.find_first_not_of(" \t", eq + 1);
                    if (v == std::string::npos) v = line.size();
                    line = line.substr(0, v) + it->second + line.substr(ValueEnd(line, v));
                    left.erase(it);
                }
            }
        }
        out += line;
    }
    if (left.empty()) return out;
    std::string added;
    for (const auto& [key, value] : left) added += key + " = " + value + "\n";
    if (tables != std::string::npos) return out.substr(0, tables) + added + "\n" + out.substr(tables);
    if (!out.empty() && out.back() != '\n') out += '\n';
    return out + added;
}

}  // namespace settings_file
