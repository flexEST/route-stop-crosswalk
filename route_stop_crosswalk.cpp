#include <charconv>
#include <fstream>
#include <iostream>
#include <map>
#include <stdexcept>
#include <string>
#include <vector>

using Row = std::vector<std::string>;
using Rows = std::vector<Row>;

static Rows read_tsv(const std::string& path, const Row& expected) {
    std::ifstream in(path);
    if (!in) throw std::runtime_error("cannot open " + path);
    Rows rows;
    std::string line;
    unsigned long n = 0;
    while (std::getline(in, line)) {
        ++n;
        if (!line.empty() && line.back() == '\r') line.pop_back();
        Row row;
        std::size_t pos = 0;
        while (true) {
            const auto end = line.find('\t', pos);
            row.push_back(line.substr(pos, end == std::string::npos ? end : end - pos));
            if (end == std::string::npos) break;
            pos = end + 1;
        }
        if (n == 1 && row != expected) throw std::runtime_error(path + ": unexpected TSV header");
        if (n > 1 && row.size() != expected.size())
            throw std::runtime_error(path + ":" + std::to_string(n) + ": wrong column count");
        for (const auto& s : row)
            for (const auto c : s)
                if (static_cast<unsigned char>(c) < 32 || c == 127)
                    throw std::runtime_error(path + ":" + std::to_string(n) + ": control character");
        if (n > 1) rows.push_back(row);
    }
    if (in.bad() || n == 0) throw std::runtime_error("cannot read header or rows from " + path);
    return rows;
}

static bool valid_id(const std::string& s) {
    if (s.empty() || s == "-" || s.front() == ' ' || s.back() == ' ') return false;
    return true;
}

static bool valid_direction(const std::string& s) { return s == "*" || s == "0" || s == "1"; }

struct Stop { std::string parent, direction; };
using Stops = std::map<std::string, Stop>;

static Stops stops(const std::string& path) {
    Stops out;
    for (const auto& r : read_tsv(path, {"stop_id","parent_id","direction"})) {
        if (!valid_id(r[0]) || !valid_direction(r[2]))
            throw std::runtime_error(path + ": invalid stop ID or direction: " + r[0]);
        if (!out.emplace(r[0], Stop{r[1], r[2]}).second)
            throw std::runtime_error(path + ": duplicate stop " + r[0]);
    }
    for (const auto& [id, s] : out) {
        if (s.parent.empty()) continue;
        const auto p = out.find(s.parent);
        if (p == out.end() || !p->second.parent.empty() || p->second.direction != "*")
            throw std::runtime_error(path + ": " + id + " needs a top-level, direction-neutral parent");
    }
    return out;
}

using Mapping = std::map<std::string, std::string>;
static Mapping mappings(const std::string& path, const Stops& old_stops, const Stops& new_stops) {
    Mapping out;
    for (const auto& r : read_tsv(path, {"old_id","new_id"})) {
        if (!old_stops.count(r[0])) throw std::runtime_error(path + ": unknown old stop " + r[0]);
        if (r[1] != "-" && !new_stops.count(r[1]))
            throw std::runtime_error(path + ": unknown new stop " + r[1] + " (use - for retirement)");
        if (!out.emplace(r[0], r[1]).second)
            throw std::runtime_error(path + ": multiple decisions for old stop " + r[0]);
    }
    return out;
}

static std::string replacement(const std::string& id, const Mapping& decisions, const Stops& new_stops) {
    const auto m = decisions.find(id);
    if (m != decisions.end()) return m->second;
    if (new_stops.count(id)) return id;
    return {};
}

struct Call { std::string id, direction; };
using Trips = std::map<std::string, std::map<unsigned, Call>>;
static Trips trips(const std::string& path) {
    Trips out;
    for (const auto& r : read_tsv(path, {"trip_id","sequence","stop_id","direction"})) {
        unsigned seq = 0;
        const auto result = std::from_chars(r[1].data(), r[1].data() + r[1].size(), seq);
        if (!valid_id(r[0]) || !valid_id(r[2]) || !valid_direction(r[3]) ||
            result.ec != std::errc{} || result.ptr != r[1].data() + r[1].size() || !seq)
            throw std::runtime_error(path + ": invalid trip call for " + r[0]);
        if (!out[r[0]].emplace(seq, Call{r[2], r[3]}).second)
            throw std::runtime_error(path + ": duplicate sequence for " + r[0]);
    }
    return out;
}

int main(int argc, char** argv) {
    if (argc == 2 && std::string(argv[1]) == "--help") {
        std::cout << "Usage: route-stop-crosswalk OLD_STOPS NEW_STOPS MAP TRIPS\n";
        return 0;
    }
    if (argc != 5) {
        std::cerr << "Usage: route-stop-crosswalk OLD_STOPS NEW_STOPS MAP TRIPS\n";
        return 2;
    }
    try {
        const auto before = stops(argv[1]), after = stops(argv[2]);
        const auto decisions = mappings(argv[3], before, after);
        const auto timetable = trips(argv[4]);
        std::map<std::string, std::string> unsafe;
        std::map<std::string, std::vector<std::string>> target_sources;
        std::vector<std::string> issues;
        for (const auto& [id, old] : before) {
            const auto target = replacement(id, decisions, after);
            if (target.empty() || target == "-") continue;
            const auto& next = after.at(target);
            target_sources[target].push_back(id);
            if (old.parent.empty() != next.parent.empty())
                unsafe[id] = "station/platform level changes";
            else if (!old.parent.empty() && next.parent != replacement(old.parent, decisions, after))
                unsafe[id] = "platform's replacement is under the wrong station";
            else if (old.direction != next.direction && next.direction != "*")
                unsafe[id] = "restricts or changes platform direction";
        }
        for (const auto& [target, sources] : target_sources) {
            if (sources.size() < 2) continue;
            std::string found;
            for (const auto& source : sources) {
                if (!found.empty()) found += ", ";
                found += source;
                if (!unsafe.count(source)) unsafe[source] = "ambiguous many-to-one replacement: " + target;
            }
            issues.push_back("target " + target + " would merge: " + found);
        }
        for (const auto& [id, s] : before) {
            if (!s.parent.empty() && unsafe.count(s.parent) && !unsafe.count(id)) {
                const auto target = replacement(id, decisions, after);
                if (!target.empty() && target != "-") unsafe[id] = "parent station replacement is unsafe";
            }
        }
        for (const auto& [id, reason] : unsafe) issues.push_back("stop " + id + ": " + reason);
        Rows proposed;
        for (const auto& [tid, calls] : timetable) {
            std::string direction;
            for (const auto& [seq, c] : calls) {
                if (c.direction == "*") continue;
                if (!direction.empty() && direction != c.direction)
                    issues.push_back(tid + ":" + std::to_string(seq) + ": inconsistent direction within trip");
                else direction = c.direction;
            }
            for (const auto& [seq, c] : calls) {
                const auto loc = tid + ":" + std::to_string(seq);
                if (!before.count(c.id)) {
                    issues.push_back(loc + ": does not exist in old stop index: " + c.id);
                    continue;
                }
                const auto target = replacement(c.id, decisions, after);
                if (target.empty() || target == "-") {
                    issues.push_back(loc + ": " + c.id + (target == "-" ? " is retired but still referenced" : " has no replacement"));
                    continue;
                }
                if (unsafe.count(c.id)) {
                    issues.push_back(loc + ": references unsafe replacement of " + c.id);
                    continue;
                }
                const auto& old = before.at(c.id);
                const auto& next = after.at(target);
                if (!direction.empty() &&
                    ((old.direction != "*" && old.direction != direction) ||
                     (next.direction != "*" && next.direction != direction))) {
                    issues.push_back(loc + ": call direction conflicts with stop direction");
                    continue;
                }
                proposed.push_back({tid, std::to_string(seq), c.id, target, c.direction});
            }
        }
        if (!issues.empty()) {
            for (const auto& issue : issues) std::cerr << issue << '\n';
            std::cerr << issues.size() << " finding(s); no stop rewrite plan emitted\n";
            return 1;
        }
        std::cout << "trip_id\tsequence\told_stop_id\tnew_stop_id\tdirection\n";
        for (const auto& r : proposed)
            std::cout << r[0] << '\t' << r[1] << '\t' << r[2] << '\t' << r[3] << '\t' << r[4] << '\n';
        return std::cout ? 0 : 2;
    } catch (const std::exception& e) {
        std::cerr << e.what() << '\n';
        return 2;
    }
}
