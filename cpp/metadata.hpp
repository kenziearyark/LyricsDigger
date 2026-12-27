#pragma once

#include <filesystem>
#include <string>
#include <vector>

namespace ld {

struct TrackInfo {
    std::string path;
    std::string stem;
    std::string ext;
    std::string title;
    std::string artist;
    std::string album;
    std::string isrc;
    double duration_sec = 0.0;
    bool used_filename_fallback = false;
};

bool is_supported_audio(const std::filesystem::path& path);
std::vector<std::filesystem::path> scan_audio_files(const std::string& folder);
TrackInfo read_track_metadata(const std::filesystem::path& path);
std::string normalize_isrc(std::string s);
std::string trim_ascii(std::string s);

} // namespace ld
