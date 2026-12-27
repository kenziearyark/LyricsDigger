#include "lyrics.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <set>
#include <sstream>

namespace ld {
namespace {

constexpr int kRequestDelayMs = 150;
constexpr double kMinMatchScore = 45.0;
constexpr int kMaxCandidatesToTry = 3;

void append_utf8_cp(std::string& out, uint32_t cp) {
    if (cp <= 0x7F) {
        out.push_back(static_cast<char>(cp));
    } else if (cp <= 0x7FF) {
        out.push_back(static_cast<char>(0xC0 | (cp >> 6)));
        out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    } else if (cp <= 0xFFFF) {
        out.push_back(static_cast<char>(0xE0 | (cp >> 12)));
        out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
        out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    } else if (cp <= 0x10FFFF) {
        out.push_back(static_cast<char>(0xF0 | (cp >> 18)));
        out.push_back(static_cast<char>(0x80 | ((cp >> 12) & 0x3F)));
        out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
        out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    }
}

class JsonParser {
public:
    explicit JsonParser(std::string_view s) : s_(s) {}

    bool parse(JsonValue& out) {
        skip_ws();
        if (!parse_value(out, 0)) return false;
        skip_ws();
        return pos_ == s_.size();
    }

private:
    void skip_ws() {
        while (pos_ < s_.size()) {
            char c = s_[pos_];
            if (c == ' ' || c == '\t' || c == '\r' || c == '\n') ++pos_;
            else break;
        }
    }

    bool parse_hex4(uint32_t& out) {
        if (pos_ + 4 > s_.size()) return false;
        out = 0;
        for (int i = 0; i < 4; ++i) {
            char c = s_[pos_++];
            out <<= 4;
            if (c >= '0' && c <= '9') out |= static_cast<uint32_t>(c - '0');
            else if (c >= 'a' && c <= 'f') out |= static_cast<uint32_t>(c - 'a' + 10);
            else if (c >= 'A' && c <= 'F') out |= static_cast<uint32_t>(c - 'A' + 10);
            else return false;
        }
        return true;
    }

    bool parse_string(std::string& out) {
        if (pos_ >= s_.size() || s_[pos_] != '"') return false;
        ++pos_;
        out.clear();
        while (pos_ < s_.size()) {
            char c = s_[pos_++];
            if (c == '"') return true;
            if (c == '\\') {
                if (pos_ >= s_.size()) return false;
                char e = s_[pos_++];
                switch (e) {
                    case '"': out.push_back('"'); break;
                    case '\\': out.push_back('\\'); break;
                    case '/': out.push_back('/'); break;
                    case 'b': out.push_back('\b'); break;
                    case 'f': out.push_back('\f'); break;
                    case 'n': out.push_back('\n'); break;
                    case 'r': out.push_back('\r'); break;
                    case 't': out.push_back('\t'); break;
                    case 'u': {
                        uint32_t cp = 0;
                        if (!parse_hex4(cp)) return false;
                        if (cp >= 0xD800 && cp <= 0xDBFF && pos_ + 2 <= s_.size() &&
                            s_[pos_] == '\\' && s_[pos_ + 1] == 'u') {
                            size_t save = pos_;
                            pos_ += 2;
                            uint32_t low = 0;
                            if (parse_hex4(low) && low >= 0xDC00 && low <= 0xDFFF) {
                                cp = 0x10000 + ((cp - 0xD800) << 10) + (low - 0xDC00);
                            } else {
                                pos_ = save;
                            }
                        }
                        append_utf8_cp(out, cp);
                        break;
                    }
                    default: return false;
                }
            } else {
                out.push_back(c);
            }
        }
        return false;
    }

    bool parse_number(double& out) {
        size_t start = pos_;
        if (pos_ < s_.size() && s_[pos_] == '-') ++pos_;
        if (pos_ >= s_.size() || !std::isdigit(static_cast<unsigned char>(s_[pos_]))) return false;
        while (pos_ < s_.size() && std::isdigit(static_cast<unsigned char>(s_[pos_]))) ++pos_;
        if (pos_ < s_.size() && s_[pos_] == '.') {
            ++pos_;
            if (pos_ >= s_.size() || !std::isdigit(static_cast<unsigned char>(s_[pos_]))) return false;
            while (pos_ < s_.size() && std::isdigit(static_cast<unsigned char>(s_[pos_]))) ++pos_;
        }
        if (pos_ < s_.size() && (s_[pos_] == 'e' || s_[pos_] == 'E')) {
            ++pos_;
            if (pos_ < s_.size() && (s_[pos_] == '+' || s_[pos_] == '-')) ++pos_;
            if (pos_ >= s_.size() || !std::isdigit(static_cast<unsigned char>(s_[pos_]))) return false;
            while (pos_ < s_.size() && std::isdigit(static_cast<unsigned char>(s_[pos_]))) ++pos_;
        }
        std::string tmp(s_.substr(start, pos_ - start));
        char* endp = nullptr;
        out = std::strtod(tmp.c_str(), &endp);
        return endp == tmp.c_str() + tmp.size();
    }

    bool parse_value(JsonValue& out, int depth) {
        if (depth > 64 || pos_ >= s_.size()) return false;
        char c = s_[pos_];
        if (c == 'n') {
            if (s_.substr(pos_, 4) != "null") return false;
            pos_ += 4;
            out.data = nullptr;
            return true;
        }
        if (c == 't') {
            if (s_.substr(pos_, 4) != "true") return false;
            pos_ += 4;
            out.data = true;
            return true;
        }
        if (c == 'f') {
            if (s_.substr(pos_, 5) != "false") return false;
            pos_ += 5;
            out.data = false;
            return true;
        }
        if (c == '"') {
            std::string str;
            if (!parse_string(str)) return false;
            out.data = std::move(str);
            return true;
        }
        if (c == '[') {
            ++pos_;
            JsonValue::Array arr;
            skip_ws();
            if (pos_ < s_.size() && s_[pos_] == ']') {
                ++pos_;
                out.data = std::move(arr);
                return true;
            }
            while (true) {
                skip_ws();
                JsonValue elem;
                if (!parse_value(elem, depth + 1)) return false;
                arr.push_back(std::move(elem));
                skip_ws();
                if (pos_ >= s_.size()) return false;
                if (s_[pos_] == ']') {
                    ++pos_;
                    out.data = std::move(arr);
                    return true;
                }
                if (s_[pos_] != ',') return false;
                ++pos_;
            }
        }
        if (c == '{') {
            ++pos_;
            JsonValue::Object obj;
            skip_ws();
            if (pos_ < s_.size() && s_[pos_] == '}') {
                ++pos_;
                out.data = std::move(obj);
                return true;
            }
            while (true) {
                skip_ws();
                std::string key;
                if (!parse_string(key)) return false;
                skip_ws();
                if (pos_ >= s_.size() || s_[pos_] != ':') return false;
                ++pos_;
                skip_ws();
                JsonValue val;
                if (!parse_value(val, depth + 1)) return false;
                obj.insert_or_assign(std::move(key), std::move(val));
                skip_ws();
                if (pos_ >= s_.size()) return false;
                if (s_[pos_] == '}') {
                    ++pos_;
                    out.data = std::move(obj);
                    return true;
                }
                if (s_[pos_] != ',') return false;
                ++pos_;
            }
        }
        if (c == '-' || std::isdigit(static_cast<unsigned char>(c))) {
            double num = 0.0;
            if (!parse_number(num)) return false;
            out.data = num;
            return true;
        }
        return false;
    }

    std::string_view s_;
    size_t pos_ = 0;
};

// Parses mm:ss(.x{1,3})? followed by expected closing delimiter (']' or '>').
bool parse_timestamp_at(std::string_view s, size_t pos, char close_ch, size_t& end_pos) {
    size_t i = pos;
    int min_digits = 0;
    while (i < s.size() && std::isdigit(static_cast<unsigned char>(s[i]))) {
        ++i;
        ++min_digits;
    }
    if (min_digits < 1 || min_digits > 3 || i >= s.size() || s[i] != ':') return false;
    ++i;
    if (i + 2 > s.size() ||
        !std::isdigit(static_cast<unsigned char>(s[i])) ||
        !std::isdigit(static_cast<unsigned char>(s[i + 1]))) {
        return false;
    }
    int sec = (s[i] - '0') * 10 + (s[i + 1] - '0');
    if (sec >= 60) return false;
    i += 2;
    if (i < s.size() && s[i] == '.') {
        ++i;
        int frac = 0;
        while (i < s.size() && std::isdigit(static_cast<unsigned char>(s[i]))) {
            ++i;
            ++frac;
        }
        if (frac < 1 || frac > 3) return false;
    }
    if (i >= s.size() || s[i] != close_ch) return false;
    end_pos = i + 1;
    return true;
}

std::string parse_yaml_scalar(std::string_view raw) {
    while (!raw.empty() && (raw.front() == ' ' || raw.front() == '\t')) raw.remove_prefix(1);
    while (!raw.empty() && (raw.back() == ' ' || raw.back() == '\t' || raw.back() == '\r')) raw.remove_suffix(1);
    if (raw.empty() || raw == "null" || raw == "~") return {};

    if (raw.front() == '\'' && raw.size() >= 2 && raw.back() == '\'') {
        std::string out;
        out.reserve(raw.size() - 2);
        for (size_t i = 1; i + 1 < raw.size(); ++i) {
            if (raw[i] == '\'' && i + 2 < raw.size() && raw[i + 1] == '\'') {
                out.push_back('\'');
                ++i;
            } else {
                out.push_back(raw[i]);
            }
        }
        return out;
    }
    if (raw.front() == '"' && raw.size() >= 2 && raw.back() == '"') {
        std::string out;
        out.reserve(raw.size() - 2);
        for (size_t i = 1; i + 1 < raw.size(); ++i) {
            if (raw[i] == '\\' && i + 2 < raw.size()) {
                char e = raw[++i];
                switch (e) {
                    case '"': out.push_back('"'); break;
                    case '\\': out.push_back('\\'); break;
                    case 'n': out.push_back('\n'); break;
                    case 'r': out.push_back('\r'); break;
                    case 't': out.push_back('\t'); break;
                    case 'u':
                        if (i + 4 < raw.size() - 1) {
                            std::string hex(raw.substr(i + 1, 4));
                            char* endp = nullptr;
                            unsigned long cp = std::strtoul(hex.c_str(), &endp, 16);
                            if (endp == hex.c_str() + 4) {
                                append_utf8_cp(out, static_cast<uint32_t>(cp));
                                i += 4;
                                break;
                            }
                        }
                        out.push_back(e);
                        break;
                    default: out.push_back(e); break;
                }
            } else {
                out.push_back(raw[i]);
            }
        }
        return out;
    }
    return std::string(raw);
}

bool parse_int64_scalar(std::string_view raw, int64_t& out) {
    std::string s = parse_yaml_scalar(raw);
    if (s.empty()) return false;
    char* endp = nullptr;
    double v = std::strtod(s.c_str(), &endp);
    if (endp != s.c_str() + s.size() || !std::isfinite(v)) return false;
    out = static_cast<int64_t>(std::llround(v));
    return true;
}

std::string normalize_match(std::string_view s) {
    std::string out;
    out.reserve(s.size());
    bool prev_space = true;
    for (unsigned char c : s) {
        if (c >= 0x80) {
            out.push_back(static_cast<char>(c));
            prev_space = false;
        } else if (std::isalnum(c)) {
            out.push_back(static_cast<char>(std::tolower(c)));
            prev_space = false;
        } else if (!prev_space) {
            out.push_back(' ');
            prev_space = true;
        }
    }
    if (!out.empty() && out.back() == ' ') out.pop_back();
    return out;
}

std::set<std::string> tokenize(std::string_view norm) {
    std::set<std::string> toks;
    size_t i = 0;
    while (i < norm.size()) {
        while (i < norm.size() && norm[i] == ' ') ++i;
        size_t j = i;
        while (j < norm.size() && norm[j] != ' ') ++j;
        if (j > i) toks.emplace(norm.substr(i, j - i));
        i = j;
    }
    return toks;
}

double token_overlap(const std::set<std::string>& a, const std::set<std::string>& b) {
    if (a.empty() || b.empty()) return 0.0;
    size_t inter = 0;
    for (const auto& t : a) {
        if (b.count(t)) ++inter;
    }
    return static_cast<double>(inter) / static_cast<double>(std::max(a.size(), b.size()));
}

double token_recall(const std::set<std::string>& need, const std::set<std::string>& have) {
    if (need.empty() || have.empty()) return 0.0;
    size_t inter = 0;
    for (const auto& t : need) {
        if (have.count(t)) ++inter;
    }
    return static_cast<double>(inter) / static_cast<double>(need.size());
}

std::pair<std::string, std::string> split_filename_hint(const std::string& stem) {
    size_t sep = stem.find(" - ");
    if (sep == std::string::npos || sep == 0 || sep + 3 >= stem.size()) return {{}, {}};
    return {trim_ascii(stem.substr(0, sep)), trim_ascii(stem.substr(sep + 3))};
}

std::string normalize_newlines(std::string_view text) {
    std::string out;
    out.reserve(text.size() + 1);
    size_t start = 0;
    if (text.size() >= 3 &&
        static_cast<uint8_t>(text[0]) == 0xEF &&
        static_cast<uint8_t>(text[1]) == 0xBB &&
        static_cast<uint8_t>(text[2]) == 0xBF) {
        start = 3;
    }
    for (size_t i = start; i < text.size(); ++i) {
        if (text[i] == '\r') {
            out.push_back('\n');
            if (i + 1 < text.size() && text[i + 1] == '\n') ++i;
        } else {
            out.push_back(text[i]);
        }
    }
    if (!out.empty() && out.back() != '\n') out.push_back('\n');
    return out;
}

bool sleep_if_needed(const std::atomic<bool>& cancelled, const std::function<void(int)>& sleep_ms) {
    if (cancelled.load()) return false;
    if (sleep_ms && kRequestDelayMs > 0) sleep_ms(kRequestDelayMs);
    return !cancelled.load();
}

std::vector<std::pair<double, Candidate>> rank_candidates(const TrackInfo& track, const std::vector<Candidate>& cands) {
    std::vector<std::pair<double, Candidate>> ranked;
    for (const auto& c : cands) {
        double s = score_candidate(track, c);
        if (s >= kMinMatchScore) ranked.emplace_back(s, c);
    }
    std::stable_sort(ranked.begin(), ranked.end(), [](const auto& a, const auto& b) {
        return a.first > b.first;
    });
    return ranked;
}

std::vector<Candidate> parse_lrcred_hits(const std::string& json_body) {
    JsonValue root;
    std::vector<Candidate> out;
    if (!parse_json(json_body, root)) return out;
    const JsonValue* hits = root.get("hits");
    if (!hits || !hits->is_array()) return out;
    for (const auto& h : std::get<JsonValue::Array>(hits->data)) {
        if (!h.is_object()) continue;
        const JsonValue* isrc = h.get("isrc");
        if (!isrc || !isrc->is_string()) continue;
        Candidate c;
        c.id = normalize_isrc(isrc->as_string());
        if (c.id.empty()) continue;
        if (const auto* t = h.get("title")) c.title = t->as_string();
        if (const auto* a = h.get("artist")) c.artist = a->as_string();
        if (const auto* d = h.get("duration")) c.duration_sec = d->as_number(0.0);
        out.push_back(std::move(c));
    }
    return out;
}

std::vector<Candidate> parse_lrclib_v2_hits(const std::string& json_body) {
    JsonValue root;
    std::vector<Candidate> out;
    if (!parse_json(json_body, root) || !root.is_array()) return out;
    for (const auto& h : std::get<JsonValue::Array>(root.data)) {
        if (!h.is_object()) continue;
        if (const auto* inst = h.get("instrumental"); inst && inst->as_bool(false)) continue;
        const JsonValue* ws = h.get("hasWordSync");
        if (!ws || !ws->as_bool(false)) continue;
        const JsonValue* id = h.get("id");
        if (!id || !id->is_number()) continue;
        Candidate c;
        c.id = std::to_string(static_cast<int64_t>(std::llround(id->as_number())));
        if (const auto* t = h.get("trackName")) c.title = t->as_string();
        if (const auto* a = h.get("artistName")) c.artist = a->as_string();
        if (const auto* d = h.get("duration")) c.duration_sec = d->as_number(0.0);
        out.push_back(std::move(c));
    }
    return out;
}

FetchResult try_lrcred(
    const TrackInfo& track,
    const HttpGetFn& http_get,
    const std::atomic<bool>& cancelled,
    const std::function<void(int)>& sleep_ms
) {
    if (!track.isrc.empty()) {
        if (cancelled.load()) return {};
        auto res = http_get("https://lrc.red/s/" + track.isrc + ".lrc");
        if (res.status == 200 && is_enhanced_lrc(res.body)) {
            return {true, "lrc.red", normalize_newlines(res.body)};
        }
        if (!sleep_if_needed(cancelled, sleep_ms)) return {};
    }

    std::vector<std::string> queries;
    if (!track.artist.empty() && !track.title.empty()) {
        queries.push_back(track.artist + " " + track.title);
    }
    queries.push_back(track.title);
    if (track.used_filename_fallback) {
        auto [hint_artist, hint_title] = split_filename_hint(track.stem);
        if (!hint_artist.empty() && !hint_title.empty()) {
            queries.push_back(hint_artist + " " + hint_title);
        }
    }

    std::set<std::string> tried_isrcs;
    if (!track.isrc.empty()) tried_isrcs.insert(track.isrc);

    std::set<std::string> seen_q;
    for (const auto& q : queries) {
        if (cancelled.load() || q.empty()) return {};
        if (!seen_q.insert(q).second) continue;

        auto sres = http_get("https://lrc.red/search.json?q=" + url_encode(q));
        if (!sleep_if_needed(cancelled, sleep_ms)) return {};
        if (sres.status != 200) continue;

        auto ranked = rank_candidates(track, parse_lrcred_hits(sres.body));
        int tried = 0;
        for (const auto& [score, cand] : ranked) {
            if (cancelled.load() || tried >= kMaxCandidatesToTry) break;
            if (!tried_isrcs.insert(cand.id).second) continue;
            ++tried;
            auto lres = http_get("https://lrc.red/s/" + cand.id + ".lrc");
            if (lres.status == 200 && is_enhanced_lrc(lres.body)) {
                return {true, "lrc.red", normalize_newlines(lres.body)};
            }
            if (!sleep_if_needed(cancelled, sleep_ms)) return {};
        }
        if (!ranked.empty()) break;
    }
    return {};
}

FetchResult try_lrclib(
    const TrackInfo& track,
    const HttpGetFn& http_get,
    const std::atomic<bool>& cancelled,
    const std::function<void(int)>& sleep_ms
) {
    std::vector<std::string> urls;
    if (!track.artist.empty() && !track.used_filename_fallback) {
        urls.push_back("https://lrclib.net/api/v2/search?track_name=" + url_encode(track.title) +
                       "&artist_name=" + url_encode(track.artist));
        urls.push_back("https://lrclib.net/api/v2/search?q=" + url_encode(track.artist + " " + track.title));
    } else {
        urls.push_back("https://lrclib.net/api/v2/search?q=" + url_encode(track.title));
        auto [hint_artist, hint_title] = split_filename_hint(track.stem);
        if (!hint_artist.empty() && !hint_title.empty()) {
            urls.push_back("https://lrclib.net/api/v2/search?track_name=" + url_encode(hint_title) +
                           "&artist_name=" + url_encode(hint_artist));
        }
    }

    std::set<std::string> tried_ids;
    for (const auto& url : urls) {
        if (cancelled.load()) return {};
        auto sres = http_get(url);
        if (!sleep_if_needed(cancelled, sleep_ms)) return {};
        if (sres.status != 200) continue;

        auto ranked = rank_candidates(track, parse_lrclib_v2_hits(sres.body));
        if (ranked.empty()) continue;

        int tried = 0;
        for (const auto& [score, cand] : ranked) {
            if (cancelled.load() || tried >= kMaxCandidatesToTry) break;
            if (!tried_ids.insert(cand.id).second) continue;
            ++tried;
            auto gres = http_get("https://lrclib.net/api/get/" + cand.id);
            if (!sleep_if_needed(cancelled, sleep_ms)) return {};
            if (gres.status != 200) continue;

            JsonValue doc;
            if (!parse_json(gres.body, doc) || !doc.is_object()) continue;
            if (const auto* synced = doc.get("syncedLyrics"); synced && synced->is_string()) {
                std::string s = synced->as_string();
                if (is_enhanced_lrc(s)) {
                    return {true, "lrclib.net", normalize_newlines(s)};
                }
            }
            if (const auto* lf = doc.get("lyricsfile"); lf && lf->is_string()) {
                std::string converted = lyricsfile_to_enhanced_lrc(lf->as_string(), track);
                if (is_enhanced_lrc(converted)) {
                    return {true, "lrclib.net", normalize_newlines(converted)};
                }
            }
        }
        break;
    }
    return {};
}

} // namespace

bool parse_json(std::string_view input, JsonValue& out) {
    JsonParser p(input);
    return p.parse(out);
}

std::string url_encode(std::string_view value) {
    static constexpr char kHex[] = "0123456789ABCDEF";
    std::string out;
    out.reserve(value.size() * 2);
    for (unsigned char c : value) {
        if ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') ||
            c == '-' || c == '_' || c == '.' || c == '~') {
            out.push_back(static_cast<char>(c));
        } else if (c == ' ') {
            out.push_back('+');
        } else {
            out.push_back('%');
            out.push_back(kHex[c >> 4]);
            out.push_back(kHex[c & 0x0F]);
        }
    }
    return out;
}

std::string format_lrc_timestamp(int64_t ms, bool angle_brackets) {
    if (ms < 0) ms = 0;
    int64_t total_cs = (ms + 5) / 10;
    int64_t cs = total_cs % 100;
    int64_t total_sec = total_cs / 100;
    int64_t sec = total_sec % 60;
    int64_t min = total_sec / 60;
    char buf[32];
    std::snprintf(buf, sizeof(buf), angle_brackets ? "<%02lld:%02lld.%02lld>" : "[%02lld:%02lld.%02lld]",
                  static_cast<long long>(min), static_cast<long long>(sec), static_cast<long long>(cs));
    return buf;
}

bool is_enhanced_lrc(std::string_view text) {
    int timed_lines = 0;
    int enhanced_lines = 0;
    int word_tags = 0;

    size_t pos = 0;
    while (pos < text.size()) {
        size_t eol = text.find('\n', pos);
        std::string_view line = (eol == std::string_view::npos) ? text.substr(pos) : text.substr(pos, eol - pos);
        pos = (eol == std::string_view::npos) ? text.size() : eol + 1;
        if (!line.empty() && line.back() == '\r') line.remove_suffix(1);
        if (line.empty() || line.front() != '[') continue;

        size_t after_ts = 0;
        if (!parse_timestamp_at(line, 1, ']', after_ts)) continue;
        ++timed_lines;

        int line_tags = 0;
        size_t scan = after_ts;
        while (scan < line.size()) {
            size_t lt = line.find('<', scan);
            if (lt == std::string_view::npos) break;
            size_t after_wt = 0;
            if (parse_timestamp_at(line, lt + 1, '>', after_wt)) {
                ++line_tags;
                scan = after_wt;
            } else {
                scan = lt + 1;
            }
        }
        if (line_tags > 0) {
            ++enhanced_lines;
            word_tags += line_tags;
        }
    }

    return enhanced_lines >= 1 && word_tags >= 2 && enhanced_lines * 2 >= timed_lines;
}

std::string lyricsfile_to_enhanced_lrc(std::string_view yaml, const TrackInfo& fallback) {
    struct Word {
        std::string text;
        int64_t start_ms = -1;
        int64_t end_ms = -1;
    };
    struct Line {
        std::string text;
        int64_t start_ms = -1;
        int64_t end_ms = -1;
        std::vector<Word> words;
    };

    std::string meta_title, meta_artist, meta_album;
    int64_t meta_dur_ms = -1;
    std::vector<Line> lines;

    enum class Section { None, Metadata, Lines };
    Section section = Section::None;
    int line_item_indent = -1;
    int word_item_indent = -1;
    bool in_words = false;

    size_t pos = 0;
    while (pos < yaml.size()) {
        size_t eol = yaml.find('\n', pos);
        std::string_view raw = (eol == std::string_view::npos) ? yaml.substr(pos) : yaml.substr(pos, eol - pos);
        pos = (eol == std::string_view::npos) ? yaml.size() : eol + 1;
        if (!raw.empty() && raw.back() == '\r') raw.remove_suffix(1);

        size_t indent = 0;
        while (indent < raw.size() && raw[indent] == ' ') ++indent;
        std::string_view body = raw.substr(indent);
        if (body.empty() || body.front() == '#') continue;

        if (indent == 0 && body == "metadata:") {
            section = Section::Metadata;
            in_words = false;
            continue;
        }
        if (indent == 0 && body == "lines:") {
            section = Section::Lines;
            line_item_indent = -1;
            word_item_indent = -1;
            in_words = false;
            continue;
        }
        if (indent == 0 && !body.empty() && body.front() != '-') {
            section = Section::None;
            in_words = false;
            continue;
        }

        if (section == Section::Metadata && indent > 0) {
            size_t colon = body.find(':');
            if (colon == std::string_view::npos) continue;
            auto k = body.substr(0, colon);
            auto v = body.substr(colon + 1);
            if (k == "title") meta_title = parse_yaml_scalar(v);
            else if (k == "artist") meta_artist = parse_yaml_scalar(v);
            else if (k == "album") meta_album = parse_yaml_scalar(v);
            else if (k == "duration_ms") parse_int64_scalar(v, meta_dur_ms);
            continue;
        }

        if (section != Section::Lines) continue;

        bool is_seq = body.size() >= 2 && body[0] == '-' && body[1] == ' ';
        if (is_seq) {
            int ind = static_cast<int>(indent);
            if (line_item_indent < 0) line_item_indent = ind;
            if (ind == line_item_indent) {
                lines.emplace_back();
                in_words = false;
                word_item_indent = -1;
                body.remove_prefix(2);
            } else if (in_words && !lines.empty()) {
                if (word_item_indent < 0) word_item_indent = ind;
                if (ind == word_item_indent) {
                    lines.back().words.emplace_back();
                    body.remove_prefix(2);
                } else {
                    continue;
                }
            } else {
                continue;
            }
        } else if (in_words && static_cast<int>(indent) <= word_item_indent) {
            in_words = false;
        }

        if (lines.empty()) continue;
        size_t colon = body.find(':');
        if (colon == std::string_view::npos) continue;
        std::string_view key = body.substr(0, colon);
        while (!key.empty() && key.back() == ' ') key.remove_suffix(1);
        std::string_view val = body.substr(colon + 1);

        if (in_words && !lines.back().words.empty()) {
            Word& w = lines.back().words.back();
            if (key == "text") w.text = parse_yaml_scalar(val);
            else if (key == "start_ms") parse_int64_scalar(val, w.start_ms);
            else if (key == "end_ms") parse_int64_scalar(val, w.end_ms);
        } else {
            Line& l = lines.back();
            if (key == "text") l.text = parse_yaml_scalar(val);
            else if (key == "start_ms") parse_int64_scalar(val, l.start_ms);
            else if (key == "end_ms") parse_int64_scalar(val, l.end_ms);
            else if (key == "words") in_words = true;
        }
    }

    std::string body_out;
    int word_lines = 0;
    for (const auto& l : lines) {
        std::vector<const Word*> valid;
        for (const auto& w : l.words) {
            if (w.start_ms >= 0 && !w.text.empty()) valid.push_back(&w);
        }
        if (valid.empty()) continue;

        int64_t line_start = (l.start_ms >= 0) ? l.start_ms : valid.front()->start_ms;
        body_out += format_lrc_timestamp(line_start, false);

        std::string concat;
        bool any_ws = false;
        for (const Word* w : valid) {
            concat += w->text;
            for (char c : w->text) {
                if (c == ' ' || c == '\t') {
                    any_ws = true;
                    break;
                }
            }
        }
        bool insert_spaces = !any_ws && valid.size() > 1 && (l.text.empty() || concat != l.text);

        for (size_t i = 0; i < valid.size(); ++i) {
            body_out += format_lrc_timestamp(valid[i]->start_ms, true);
            body_out += valid[i]->text;
            if (insert_spaces && i + 1 < valid.size()) body_out.push_back(' ');
        }

        int64_t end_ms = l.end_ms;
        if (end_ms < 0 && valid.back()->end_ms > valid.back()->start_ms) {
            end_ms = valid.back()->end_ms;
        }
        if (end_ms > valid.back()->start_ms) {
            body_out += format_lrc_timestamp(end_ms, true);
        }
        body_out.push_back('\n');
        ++word_lines;
    }

    if (word_lines == 0) return {};

    std::string out;
    const std::string& ti = !meta_title.empty() ? meta_title : fallback.title;
    const std::string& ar = !meta_artist.empty() ? meta_artist : fallback.artist;
    const std::string& al = !meta_album.empty() ? meta_album : fallback.album;
    if (!ti.empty()) out += "[ti:" + ti + "]\n";
    if (!ar.empty()) out += "[ar:" + ar + "]\n";
    if (!al.empty()) out += "[al:" + al + "]\n";
    int64_t dur_sec = (meta_dur_ms > 0) ? (meta_dur_ms / 1000) : static_cast<int64_t>(std::llround(fallback.duration_sec));
    if (dur_sec > 0) {
        char buf[32];
        std::snprintf(buf, sizeof(buf), "[length:%02lld:%02lld]\n",
                      static_cast<long long>(dur_sec / 60), static_cast<long long>(dur_sec % 60));
        out += buf;
    }
    if (!out.empty()) out.push_back('\n');
    out += body_out;
    return out;
}

double score_candidate(const TrackInfo& track, const Candidate& cand) {
    std::string q_title = track.title;
    std::string q_artist = track.artist;
    if (track.used_filename_fallback && q_artist.empty()) {
        auto [ha, ht] = split_filename_hint(track.stem);
        if (!ha.empty() && !ht.empty()) {
            q_artist = ha;
            q_title = ht;
        }
    }

    std::string nt = normalize_match(q_title);
    std::string na = normalize_match(q_artist);
    std::string ct = normalize_match(cand.title);
    std::string ca = normalize_match(cand.artist);
    if (nt.empty() || ct.empty()) return -100.0;

    auto t_toks = tokenize(nt);
    auto a_toks = tokenize(na);
    auto ct_toks = tokenize(ct);
    auto ca_toks = tokenize(ca);

    auto combined_q = tokenize(nt + (na.empty() ? "" : " " + na));
    auto combined_c = tokenize(ct + (ca.empty() ? "" : " " + ca));

    double score = 0.0;
    double title_ov = token_overlap(t_toks, ct_toks);
    double title_rec = token_recall(t_toks, ct_toks);
    double comb_ov = token_overlap(combined_q, combined_c);

    if (nt == ct) score += 60.0;
    else if (title_rec >= 1.0) score += 45.0 * (0.5 + 0.5 * title_ov);
    else if (comb_ov >= 0.75) score += 48.0 * comb_ov;
    else if (title_ov >= 0.5) score += 45.0 * title_ov;
    else return -100.0;

    if (!na.empty()) {
        double art_ov = token_overlap(a_toks, ca_toks);
        double art_rec = token_recall(a_toks, ca_toks);
        double art_in_title = token_recall(a_toks, ct_toks);
        if (na == ca) score += 30.0;
        else if (art_rec >= 1.0) score += 24.0 * (0.5 + 0.5 * art_ov);
        else if (art_ov >= 0.5) score += 18.0 * art_ov;
        else if (art_in_title >= 1.0) score += 15.0; // Handles "Artist - Title" packed in trackName.
        else score -= 30.0;
    }

    if (track.duration_sec > 0.0 && cand.duration_sec > 0.0) {
        double diff = std::fabs(track.duration_sec - cand.duration_sec);
        if (diff <= 3.0) score += 30.0;
        else if (diff <= 6.0) score += 15.0;
        else if (diff <= 12.0) score += 0.0;
        else if (diff <= 20.0) score -= 20.0;
        else score -= 45.0;
    }

    return score;
}

FetchResult fetch_enhanced_lyrics(
    const TrackInfo& track,
    const HttpGetFn& http_get,
    const std::atomic<bool>& cancelled,
    const std::function<void(int)>& sleep_ms
) {
    auto res = try_lrcred(track, http_get, cancelled, sleep_ms);
    if (res.found || cancelled.load()) return res;
    return try_lrclib(track, http_get, cancelled, sleep_ms);
}

std::filesystem::path lrc_path_for(const std::filesystem::path& audio_path) {
    return audio_path.parent_path() / (audio_path.stem().string() + ".lrc");
}

bool write_lrc_atomic(const std::filesystem::path& lrc_path, std::string_view content, std::string& err) {
    auto tmp_path = lrc_path.parent_path() / (".ld_" + lrc_path.stem().string() + ".lrc.tmp");
    {
        std::ofstream out(tmp_path, std::ios::binary | std::ios::trunc);
        if (!out) {
            err = "cannot open temp file";
            return false;
        }
        out.write(content.data(), static_cast<std::streamsize>(content.size()));
        out.flush();
        if (!out) {
            err = "write failed";
            std::error_code ec;
            std::filesystem::remove(tmp_path, ec);
            return false;
        }
    }
    std::error_code ec;
    std::filesystem::rename(tmp_path, lrc_path, ec);
    if (ec) {
        err = ec.message();
        std::error_code rm_ec;
        std::filesystem::remove(tmp_path, rm_ec);
        return false;
    }
    return true;
}

ScanSummary process_folder(
    const std::string& folder,
    const HttpGetFn& http_get,
    const std::atomic<bool>& cancelled,
    const std::function<void(int)>& sleep_ms,
    const std::function<void(int, int, int, int, int, const std::string&)>& on_progress
) {
    ScanSummary sum;
    auto files = scan_audio_files(folder);
    sum.total = static_cast<int>(files.size());
    if (on_progress) {
        on_progress(0, sum.total, 0, 0, 0, "Found " + std::to_string(sum.total) + " audio file(s)");
    }

    int done = 0;
    for (const auto& path : files) {
        if (cancelled.load()) {
            sum.cancelled = true;
            break;
        }
        ++done;
        std::string name = path.filename().string();
        std::filesystem::path out_lrc = lrc_path_for(path);

        std::error_code ec;
        if (std::filesystem::is_regular_file(out_lrc, ec) && !ec) {
            std::ifstream existing(out_lrc, std::ios::binary);
            if (existing) {
                std::ostringstream ss;
                ss << existing.rdbuf();
                if (is_enhanced_lrc(ss.str())) {
                    ++sum.skipped;
                    if (on_progress) on_progress(done, sum.total, sum.saved, sum.skipped, sum.missed, "[SKIP] " + name + " (enhanced .lrc exists)");
                    continue;
                }
            }
        }

        TrackInfo track = read_track_metadata(path);
        std::string tag_note = track.used_filename_fallback ? " [filename]" : "";
        FetchResult fr = fetch_enhanced_lyrics(track, http_get, cancelled, sleep_ms);
        if (cancelled.load()) {
            sum.cancelled = true;
            break;
        }

        if (!fr.found) {
            ++sum.missed;
            if (on_progress) on_progress(done, sum.total, sum.saved, sum.skipped, sum.missed, "[MISS] " + name + tag_note);
            continue;
        }

        std::string werr;
        if (write_lrc_atomic(out_lrc, fr.lrc, werr)) {
            ++sum.saved;
            if (on_progress) {
                on_progress(done, sum.total, sum.saved, sum.skipped, sum.missed,
                            "[OK " + fr.source + "] " + name + tag_note);
            }
        } else {
            ++sum.errors;
            if (on_progress) {
                on_progress(done, sum.total, sum.saved, sum.skipped, sum.missed,
                            "[ERR] " + name + ": " + werr);
            }
        }
    }
    return sum;
}

} // namespace ld
