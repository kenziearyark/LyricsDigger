#pragma once

#include "metadata.hpp"

#include <atomic>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <map>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

namespace ld {

struct HttpResponse {
    int status = 0;
    std::string body;
};

using HttpGetFn = std::function<HttpResponse(const std::string& url)>;
using LogFn = std::function<void(const std::string& line)>;

struct JsonValue {
    using Array = std::vector<JsonValue>;
    using Object = std::map<std::string, JsonValue>;
    std::variant<std::nullptr_t, bool, double, std::string, Array, Object> data = nullptr;

    bool is_null() const { return std::holds_alternative<std::nullptr_t>(data); }
    bool is_bool() const { return std::holds_alternative<bool>(data); }
    bool is_number() const { return std::holds_alternative<double>(data); }
    bool is_string() const { return std::holds_alternative<std::string>(data); }
    bool is_array() const { return std::holds_alternative<Array>(data); }
    bool is_object() const { return std::holds_alternative<Object>(data); }

    const JsonValue* get(const std::string& key) const {
        if (!is_object()) return nullptr;
        const auto& obj = std::get<Object>(data);
        auto it = obj.find(key);
        return it == obj.end() ? nullptr : &it->second;
    }
    std::string as_string() const { return is_string() ? std::get<std::string>(data) : std::string{}; }
    double as_number(double def = 0.0) const { return is_number() ? std::get<double>(data) : def; }
    bool as_bool(bool def = false) const { return is_bool() ? std::get<bool>(data) : def; }
};

bool parse_json(std::string_view input, JsonValue& out);

std::string url_encode(std::string_view value);
std::string format_lrc_timestamp(int64_t ms, bool angle_brackets);
bool is_enhanced_lrc(std::string_view text);
std::string lyricsfile_to_enhanced_lrc(std::string_view yaml, const TrackInfo& fallback);

struct Candidate {
    std::string id; // ISRC for lrc.red, numeric ID string for lrclib.net
    std::string title;
    std::string artist;
    double duration_sec = 0.0;
};

double score_candidate(const TrackInfo& track, const Candidate& cand);

struct FetchResult {
    bool found = false;
    std::string source;
    std::string lrc;
};

FetchResult fetch_enhanced_lyrics(
    const TrackInfo& track,
    const HttpGetFn& http_get,
    const std::atomic<bool>& cancelled,
    const std::function<void(int)>& sleep_ms
);

std::filesystem::path lrc_path_for(const std::filesystem::path& audio_path);
bool write_lrc_atomic(const std::filesystem::path& lrc_path, std::string_view content, std::string& err);

struct ScanSummary {
    int total = 0;
    int saved = 0;
    int skipped = 0;
    int missed = 0;
    int errors = 0;
    bool cancelled = false;
};

ScanSummary process_folder(
    const std::string& folder,
    const HttpGetFn& http_get,
    const std::atomic<bool>& cancelled,
    const std::function<void(int)>& sleep_ms,
    const std::function<void(int, int, int, int, int, const std::string&)>& on_progress
);

} // namespace ld
