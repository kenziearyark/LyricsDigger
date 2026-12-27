#include "metadata.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <fstream>

namespace ld {
namespace {

constexpr uint64_t kMaxTagScanBytes = 16ULL * 1024 * 1024;
constexpr uint64_t kMaxTextFrameBytes = 64ULL * 1024;
constexpr uint64_t kMaxVorbisBlockBytes = 4ULL * 1024 * 1024;

std::string to_lower_ascii(std::string s) {
    for (char& c : s) {
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    }
    return s;
}

std::string to_upper_ascii(std::string s) {
    for (char& c : s) {
        c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
    }
    return s;
}

void append_utf8(std::string& out, uint32_t cp) {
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

std::string latin1_to_utf8(const uint8_t* data, size_t len) {
    std::string out;
    out.reserve(len);
    for (size_t i = 0; i < len; ++i) {
        append_utf8(out, data[i]);
    }
    return out;
}

std::string utf16_to_utf8(const uint8_t* data, size_t len, bool big_endian) {
    std::string out;
    out.reserve(len);
    size_t i = 0;
    while (i + 1 < len) {
        uint16_t u1 = big_endian
            ? static_cast<uint16_t>((data[i] << 8) | data[i + 1])
            : static_cast<uint16_t>(data[i] | (data[i + 1] << 8));
        i += 2;
        if (u1 >= 0xD800 && u1 <= 0xDBFF && i + 1 < len) {
            uint16_t u2 = big_endian
                ? static_cast<uint16_t>((data[i] << 8) | data[i + 1])
                : static_cast<uint16_t>(data[i] | (data[i + 1] << 8));
            if (u2 >= 0xDC00 && u2 <= 0xDFFF) {
                i += 2;
                uint32_t cp = 0x10000 + ((static_cast<uint32_t>(u1 - 0xD800) << 10) | (u2 - 0xDC00));
                append_utf8(out, cp);
                continue;
            }
        }
        if (u1 == 0xFEFF) continue;
        append_utf8(out, u1);
    }
    return out;
}

void strip_utf8_bom(std::string& s) {
    if (s.size() >= 3 &&
        static_cast<uint8_t>(s[0]) == 0xEF &&
        static_cast<uint8_t>(s[1]) == 0xBB &&
        static_cast<uint8_t>(s[2]) == 0xBF) {
        s.erase(0, 3);
    }
}

uint32_t read_be24(const uint8_t* p) {
    return (static_cast<uint32_t>(p[0]) << 16) |
           (static_cast<uint32_t>(p[1]) << 8) |
           static_cast<uint32_t>(p[2]);
}

uint32_t read_be32(const uint8_t* p) {
    return (static_cast<uint32_t>(p[0]) << 24) |
           (static_cast<uint32_t>(p[1]) << 16) |
           (static_cast<uint32_t>(p[2]) << 8) |
           static_cast<uint32_t>(p[3]);
}

uint32_t read_le32(const uint8_t* p) {
    return static_cast<uint32_t>(p[0]) |
           (static_cast<uint32_t>(p[1]) << 8) |
           (static_cast<uint32_t>(p[2]) << 16) |
           (static_cast<uint32_t>(p[3]) << 24);
}

uint64_t read_le64(const uint8_t* p) {
    uint64_t v = 0;
    for (int i = 0; i < 8; ++i) {
        v |= static_cast<uint64_t>(p[i]) << (i * 8);
    }
    return v;
}

bool read_synchsafe(const uint8_t* p, uint32_t& out) {
    if ((p[0] | p[1] | p[2] | p[3]) & 0x80) return false;
    out = (static_cast<uint32_t>(p[0]) << 21) |
          (static_cast<uint32_t>(p[1]) << 14) |
          (static_cast<uint32_t>(p[2]) << 7) |
          static_cast<uint32_t>(p[3]);
    return true;
}

std::vector<uint8_t> de_unsync(const uint8_t* data, size_t len) {
    std::vector<uint8_t> out;
    out.reserve(len);
    for (size_t i = 0; i < len; ++i) {
        out.push_back(data[i]);
        if (data[i] == 0xFF && i + 1 < len && data[i + 1] == 0x00) {
            ++i;
        }
    }
    return out;
}

// Decodes ID3 text frames; join_multi joins NUL-separated values (used for artists).
std::string decode_id3_text(const uint8_t* raw, size_t len, bool join_multi) {
    if (len == 0) return {};
    uint8_t enc = raw[0];
    const uint8_t* p = raw + 1;
    size_t n = len - 1;

    std::vector<std::string> parts;
    if (enc == 0 || enc == 3) {
        size_t start = 0;
        while (start < n) {
            size_t end = start;
            while (end < n && p[end] != 0) ++end;
            if (end > start) {
                std::string s = (enc == 0)
                    ? latin1_to_utf8(p + start, end - start)
                    : std::string(reinterpret_cast<const char*>(p + start), end - start);
                strip_utf8_bom(s);
                s = trim_ascii(std::move(s));
                if (!s.empty()) parts.push_back(std::move(s));
            }
            start = end + 1;
        }
    } else if (enc == 1 || enc == 2) {
        bool big_endian = (enc == 2);
        if (enc == 1 && n >= 2) {
            if (p[0] == 0xFF && p[1] == 0xFE) {
                big_endian = false;
                p += 2;
                n -= 2;
            } else if (p[0] == 0xFE && p[1] == 0xFF) {
                big_endian = true;
                p += 2;
                n -= 2;
            }
        }
        size_t start = 0;
        while (start + 1 < n) {
            size_t end = start;
            while (end + 1 < n && !(p[end] == 0 && p[end + 1] == 0)) {
                end += 2;
            }
            if (end > start) {
                std::string s = utf16_to_utf8(p + start, end - start, big_endian);
                s = trim_ascii(std::move(s));
                if (!s.empty()) parts.push_back(std::move(s));
            }
            start = end + 2;
        }
    } else {
        return {};
    }

    if (parts.empty()) return {};
    if (!join_multi || parts.size() == 1) return parts[0];
    std::string joined = parts[0];
    for (size_t i = 1; i < parts.size(); ++i) {
        joined += ", ";
        joined += parts[i];
    }
    return joined;
}

void apply_id3_field(const std::string& id, const uint8_t* payload, size_t len, TrackInfo& info) {
    bool is_title = (id == "TIT2" || id == "TT2");
    bool is_artist = (id == "TPE1" || id == "TP1");
    bool is_album = (id == "TALB" || id == "TAL");
    bool is_isrc = (id == "TSRC" || id == "TRC");
    bool is_len = (id == "TLEN" || id == "TLE");
    if (!is_title && !is_artist && !is_album && !is_isrc && !is_len) return;

    std::string val = decode_id3_text(payload, len, is_artist);
    if (val.empty()) return;

    if (is_title && info.title.empty()) info.title = std::move(val);
    else if (is_artist && info.artist.empty()) info.artist = std::move(val);
    else if (is_album && info.album.empty()) info.album = std::move(val);
    else if (is_isrc && info.isrc.empty()) info.isrc = normalize_isrc(std::move(val));
    else if (is_len && info.duration_sec <= 0.0) {
        char* endp = nullptr;
        double ms = std::strtod(val.c_str(), &endp);
        if (endp != val.c_str() && ms > 0.0) info.duration_sec = ms / 1000.0;
    }
}

bool is_wanted_id3_frame(const std::string& id) {
    return id == "TIT2" || id == "TPE1" || id == "TALB" || id == "TSRC" || id == "TLEN" ||
           id == "TT2"  || id == "TP1"  || id == "TAL"  || id == "TRC"  || id == "TLE";
}

bool is_valid_frame_id(const char* p, size_t n) {
    for (size_t i = 0; i < n; ++i) {
        unsigned char c = static_cast<unsigned char>(p[i]);
        if (!((c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9'))) return false;
    }
    return true;
}

void parse_id3v2_frames_buf(const uint8_t* buf, size_t len, uint8_t major, bool unsync_all, TrackInfo& info) {
    std::vector<uint8_t> storage;
    if (unsync_all && major <= 3) {
        storage = de_unsync(buf, len);
        buf = storage.data();
        len = storage.size();
    }
    size_t pos = 0;
    const size_t hdr_size = (major == 2) ? 6 : 10;
    const size_t id_len = (major == 2) ? 3 : 4;

    while (pos + hdr_size <= len) {
        if (buf[pos] == 0) break;
        if (!is_valid_frame_id(reinterpret_cast<const char*>(buf + pos), id_len)) break;
        std::string id(reinterpret_cast<const char*>(buf + pos), id_len);
        uint32_t frame_size = 0;
        uint8_t flags1 = 0;
        if (major == 2) {
            frame_size = read_be24(buf + pos + 3);
        } else if (major == 3) {
            frame_size = read_be32(buf + pos + 4);
            flags1 = buf[pos + 9];
        } else {
            if (!read_synchsafe(buf + pos + 4, frame_size)) break;
            flags1 = buf[pos + 9];
        }
        pos += hdr_size;
        if (frame_size == 0 || frame_size > len - pos) break;

        if (is_wanted_id3_frame(id) && frame_size <= kMaxTextFrameBytes) {
            const uint8_t* fdata = buf + pos;
            size_t fsize = frame_size;
            bool compressed = (major == 3) ? ((flags1 & 0x80) != 0) : (major == 4 && (flags1 & 0x08) != 0);
            bool encrypted = (major == 3) ? ((flags1 & 0x40) != 0) : (major == 4 && (flags1 & 0x04) != 0);
            if (!compressed && !encrypted) {
                std::vector<uint8_t> tmp;
                if (major == 4 && (flags1 & 0x02)) {
                    tmp = de_unsync(fdata, fsize);
                    fdata = tmp.data();
                    fsize = tmp.size();
                }
                if (major == 4 && (flags1 & 0x01) && fsize >= 4) {
                    fdata += 4;
                    fsize -= 4;
                }
                apply_id3_field(id, fdata, fsize, info);
            }
        }
        pos += frame_size;
    }
}

// Returns offset immediately after the ID3v2 tag, or `offset` if no ID3v2 tag is present.
uint64_t parse_id3v2(std::ifstream& in, uint64_t offset, uint64_t file_size, TrackInfo& info) {
    if (offset + 10 > file_size) return offset;
    in.seekg(static_cast<std::streamoff>(offset), std::ios::beg);
    uint8_t hdr[10];
    if (!in.read(reinterpret_cast<char*>(hdr), 10)) return offset;
    if (std::memcmp(hdr, "ID3", 3) != 0) return offset;

    uint8_t major = hdr[3];
    uint8_t flags = hdr[5];
    uint32_t tag_size = 0;
    if (major < 2 || major > 4 || !read_synchsafe(hdr + 6, tag_size)) return offset;

    uint64_t tag_end = offset + 10 + tag_size;
    if (tag_end > file_size) tag_end = file_size;
    uint64_t body_start = offset + 10;
    uint64_t body_len = tag_end - body_start;

    if ((flags & 0x80) != 0 && major <= 3) {
        // Global unsynchronization requires reading the body to decode frame sizes accurately.
        if (body_len <= kMaxTagScanBytes) {
            std::vector<uint8_t> buf(static_cast<size_t>(body_len));
            if (in.read(reinterpret_cast<char*>(buf.data()), static_cast<std::streamsize>(body_len))) {
                if ((flags & 0x40) != 0 && buf.size() >= 4) {
                    uint32_t ext_len = read_be32(buf.data());
                    size_t skip = (ext_len <= buf.size() - 4) ? (4 + ext_len) : buf.size();
                    parse_id3v2_frames_buf(buf.data() + skip, buf.size() - skip, major, true, info);
                } else {
                    parse_id3v2_frames_buf(buf.data(), buf.size(), major, true, info);
                }
            }
        }
        return tag_end;
    }

    // Stream frame headers directly so huge APIC/PIC artwork blocks are skipped via seekg.
    uint64_t pos = body_start;
    if ((flags & 0x40) != 0 && major >= 3 && pos + 4 <= tag_end) {
        uint8_t ext[4];
        in.seekg(static_cast<std::streamoff>(pos), std::ios::beg);
        if (in.read(reinterpret_cast<char*>(ext), 4)) {
            uint32_t ext_size = 0;
            if (major == 3) {
                ext_size = read_be32(ext);
                pos += 4 + ext_size;
            } else if (read_synchsafe(ext, ext_size)) {
                pos += ext_size;
            }
        }
    }

    const size_t fhdr_size = (major == 2) ? 6 : 10;
    const size_t id_len = (major == 2) ? 3 : 4;
    while (pos + fhdr_size <= tag_end) {
        in.seekg(static_cast<std::streamoff>(pos), std::ios::beg);
        uint8_t fhdr[10];
        if (!in.read(reinterpret_cast<char*>(fhdr), static_cast<std::streamsize>(fhdr_size))) break;
        if (fhdr[0] == 0) break;
        if (!is_valid_frame_id(reinterpret_cast<const char*>(fhdr), id_len)) break;

        std::string id(reinterpret_cast<const char*>(fhdr), id_len);
        uint32_t frame_size = 0;
        uint8_t flags1 = 0;
        if (major == 2) {
            frame_size = read_be24(fhdr + 3);
        } else if (major == 3) {
            frame_size = read_be32(fhdr + 4);
            flags1 = fhdr[9];
        } else {
            if (!read_synchsafe(fhdr + 4, frame_size)) break;
            flags1 = fhdr[9];
        }
        uint64_t payload_pos = pos + fhdr_size;
        if (frame_size == 0 || payload_pos + frame_size > tag_end) break;

        if (is_wanted_id3_frame(id) && frame_size <= kMaxTextFrameBytes) {
            bool compressed = (major == 3) ? ((flags1 & 0x80) != 0) : (major == 4 && (flags1 & 0x08) != 0);
            bool encrypted = (major == 3) ? ((flags1 & 0x40) != 0) : (major == 4 && (flags1 & 0x04) != 0);
            if (!compressed && !encrypted) {
                std::vector<uint8_t> data(frame_size);
                if (in.read(reinterpret_cast<char*>(data.data()), frame_size)) {
                    const uint8_t* fdata = data.data();
                    size_t fsize = data.size();
                    std::vector<uint8_t> tmp;
                    if (major == 4 && (flags1 & 0x02)) {
                        tmp = de_unsync(fdata, fsize);
                        fdata = tmp.data();
                        fsize = tmp.size();
                    }
                    if (major == 4 && (flags1 & 0x01) && fsize >= 4) {
                        fdata += 4;
                        fsize -= 4;
                    }
                    apply_id3_field(id, fdata, fsize, info);
                }
            }
        }
        pos = payload_pos + frame_size;
    }

    in.clear();
    return tag_end;
}

bool parse_id3v1(std::ifstream& in, uint64_t file_size, TrackInfo& info) {
    if (file_size < 128) return false;
    in.seekg(static_cast<std::streamoff>(file_size - 128), std::ios::beg);
    uint8_t buf[128];
    if (!in.read(reinterpret_cast<char*>(buf), 128)) return false;
    if (std::memcmp(buf, "TAG", 3) != 0) return false;

    auto read_slot = [](const uint8_t* p, size_t n) {
        size_t len = n;
        while (len > 0 && (p[len - 1] == 0 || p[len - 1] == ' ')) --len;
        return trim_ascii(latin1_to_utf8(p, len));
    };
    if (info.title.empty()) info.title = read_slot(buf + 3, 30);
    if (info.artist.empty()) info.artist = read_slot(buf + 33, 30);
    if (info.album.empty()) info.album = read_slot(buf + 63, 30);
    return true;
}

double estimate_mp3_duration(std::ifstream& in, uint64_t audio_start, uint64_t file_size, bool has_id3v1) {
    uint64_t audio_end = has_id3v1 && file_size >= 128 ? file_size - 128 : file_size;
    if (audio_end <= audio_start + 4) return 0.0;

    size_t probe_len = static_cast<size_t>(std::min<uint64_t>(audio_end - audio_start, 65536));
    std::vector<uint8_t> buf(probe_len);
    in.seekg(static_cast<std::streamoff>(audio_start), std::ios::beg);
    if (!in.read(reinterpret_cast<char*>(buf.data()), static_cast<std::streamsize>(probe_len))) {
        return 0.0;
    }

    static constexpr int kBitratesV1L3[16] = {0, 32, 40, 48, 56, 64, 80, 96, 112, 128, 160, 192, 224, 256, 320, 0};
    static constexpr int kBitratesV2L3[16] = {0, 8, 16, 24, 32, 40, 48, 56, 64, 80, 96, 112, 128, 144, 160, 0};
    static constexpr int kSampleRates[4][3] = {
        {11025, 12000, 8000},   // MPEG 2.5
        {0, 0, 0},              // reserved
        {22050, 24000, 16000},  // MPEG 2
        {44100, 48000, 32000},  // MPEG 1
    };

    for (size_t i = 0; i + 4 <= buf.size(); ++i) {
        if (buf[i] != 0xFF || (buf[i + 1] & 0xE0) != 0xE0) continue;
        int ver = (buf[i + 1] >> 3) & 0x03;
        int layer = (buf[i + 1] >> 1) & 0x03;
        int br_idx = (buf[i + 2] >> 4) & 0x0F;
        int sr_idx = (buf[i + 2] >> 2) & 0x03;
        int padding = (buf[i + 2] >> 1) & 0x01;
        int ch_mode = (buf[i + 3] >> 6) & 0x03;

        if (ver == 1 || layer != 1 || br_idx == 0 || br_idx == 15 || sr_idx == 3) continue;
        int sr = kSampleRates[ver][sr_idx];
        int br = (ver == 3) ? kBitratesV1L3[br_idx] : kBitratesV2L3[br_idx];
        if (sr <= 0 || br <= 0) continue;

        int samples_per_frame = (ver == 3) ? 1152 : 576;
        int frame_len = (samples_per_frame / 8) * (br * 1000) / sr + padding;
        if (frame_len < 24 || i + static_cast<size_t>(frame_len) > buf.size()) continue;

        // Require a second valid sync header unless Xing/Info/VBRI marks this as the header frame.
        size_t side_info = (ver == 3) ? (ch_mode == 3 ? 17 : 32) : (ch_mode == 3 ? 9 : 17);
        size_t xing_off = i + 4 + side_info;
        if (xing_off + 12 <= buf.size() &&
            (std::memcmp(buf.data() + xing_off, "Xing", 4) == 0 ||
             std::memcmp(buf.data() + xing_off, "Info", 4) == 0)) {
            uint32_t xflags = read_be32(buf.data() + xing_off + 4);
            if ((xflags & 0x01) != 0) {
                uint32_t frames = read_be32(buf.data() + xing_off + 8);
                if (frames > 0) return static_cast<double>(frames) * samples_per_frame / sr;
            }
        }
        size_t vbri_off = i + 4 + 32;
        if (vbri_off + 18 <= buf.size() && std::memcmp(buf.data() + vbri_off, "VBRI", 4) == 0) {
            uint32_t frames = read_be32(buf.data() + vbri_off + 14);
            if (frames > 0) return static_cast<double>(frames) * samples_per_frame / sr;
        }

        size_t next = i + static_cast<size_t>(frame_len);
        if (next + 2 <= buf.size() && buf[next] == 0xFF && (buf[next + 1] & 0xE0) == 0xE0) {
            uint64_t audio_bytes = audio_end - (audio_start + i);
            return (static_cast<double>(audio_bytes) * 8.0) / (br * 1000.0);
        }
    }
    return 0.0;
}

void parse_flac(std::ifstream& in, uint64_t file_size, TrackInfo& info) {
    char magic[4];
    if (!in.read(magic, 4) || std::memcmp(magic, "fLaC", 4) != 0) return;

    while (true) {
        uint8_t bh[4];
        if (!in.read(reinterpret_cast<char*>(bh), 4)) break;
        bool is_last = (bh[0] & 0x80) != 0;
        uint8_t btype = bh[0] & 0x7F;
        uint32_t blen = read_be24(bh + 1);

        auto pos = static_cast<uint64_t>(in.tellg());
        if (pos + blen > file_size) break;

        if (btype == 0 && blen >= 18) {
            uint8_t si[18];
            if (in.read(reinterpret_cast<char*>(si), 18)) {
                uint32_t sr = (static_cast<uint32_t>(si[10]) << 12) |
                              (static_cast<uint32_t>(si[11]) << 4) |
                              (static_cast<uint32_t>(si[12]) >> 4);
                uint64_t total_samples = (static_cast<uint64_t>(si[13] & 0x0F) << 32) |
                                         (static_cast<uint64_t>(si[14]) << 24) |
                                         (static_cast<uint64_t>(si[15]) << 16) |
                                         (static_cast<uint64_t>(si[16]) << 8) |
                                         static_cast<uint64_t>(si[17]);
                if (sr > 0 && total_samples > 0) {
                    info.duration_sec = static_cast<double>(total_samples) / static_cast<double>(sr);
                }
            }
            if (blen > 18) in.seekg(static_cast<std::streamoff>(blen - 18), std::ios::cur);
        } else if (btype == 4 && blen >= 8 && blen <= kMaxVorbisBlockBytes) {
            std::vector<uint8_t> buf(blen);
            if (in.read(reinterpret_cast<char*>(buf.data()), blen)) {
                size_t p = 0;
                uint32_t vendor_len = read_le32(buf.data() + p);
                p += 4;
                if (vendor_len <= buf.size() - p) {
                    p += vendor_len;
                    if (p + 4 <= buf.size()) {
                        uint32_t count = read_le32(buf.data() + p);
                        p += 4;
                        count = std::min<uint32_t>(count, 10000);
                        for (uint32_t i = 0; i < count && p + 4 <= buf.size(); ++i) {
                            uint32_t clen = read_le32(buf.data() + p);
                            p += 4;
                            if (clen > buf.size() - p) break;
                            std::string entry(reinterpret_cast<const char*>(buf.data() + p), clen);
                            p += clen;
                            size_t eq = entry.find('=');
                            if (eq == std::string::npos) continue;
                            std::string key = to_upper_ascii(trim_ascii(entry.substr(0, eq)));
                            std::string val = entry.substr(eq + 1);
                            strip_utf8_bom(val);
                            val = trim_ascii(std::move(val));
                            if (val.empty()) continue;
                            if (key == "TITLE" && info.title.empty()) info.title = std::move(val);
                            else if (key == "ARTIST") {
                                if (info.artist.empty()) info.artist = std::move(val);
                                else info.artist += ", " + val;
                            } else if (key == "ALBUM" && info.album.empty()) info.album = std::move(val);
                            else if (key == "ISRC" && info.isrc.empty()) info.isrc = normalize_isrc(std::move(val));
                        }
                    }
                }
            }
        } else {
            in.seekg(static_cast<std::streamoff>(blen), std::ios::cur);
        }

        if (is_last) break;
    }
}

void parse_dsf(std::ifstream& in, uint64_t file_size, TrackInfo& info) {
    if (file_size < 28) return;
    uint8_t dsd[28];
    if (!in.read(reinterpret_cast<char*>(dsd), 28)) return;
    if (std::memcmp(dsd, "DSD ", 4) != 0) return;

    uint64_t dsd_chunk_size = read_le64(dsd + 4);
    uint64_t meta_offset = read_le64(dsd + 20);
    if (dsd_chunk_size >= 28 && dsd_chunk_size + 52 <= file_size) {
        in.seekg(static_cast<std::streamoff>(dsd_chunk_size), std::ios::beg);
        uint8_t fmt[52];
        if (in.read(reinterpret_cast<char*>(fmt), 52) && std::memcmp(fmt, "fmt ", 4) == 0) {
            uint32_t sampling_freq = read_le32(fmt + 28);
            uint64_t sample_count = read_le64(fmt + 36);
            if (sampling_freq > 0 && sample_count > 0) {
                info.duration_sec = static_cast<double>(sample_count) / static_cast<double>(sampling_freq);
            }
        }
    }

    if (meta_offset >= 28 && meta_offset < file_size) {
        parse_id3v2(in, meta_offset, file_size, info);
    }
}

} // namespace

std::string trim_ascii(std::string s) {
    auto is_ws = [](unsigned char c) { return c == ' ' || c == '\t' || c == '\r' || c == '\n' || c == '\0'; };
    size_t start = 0;
    while (start < s.size() && is_ws(static_cast<unsigned char>(s[start]))) ++start;
    size_t end = s.size();
    while (end > start && is_ws(static_cast<unsigned char>(s[end - 1]))) --end;
    return s.substr(start, end - start);
}

std::string normalize_isrc(std::string s) {
    std::string out;
    out.reserve(12);
    for (char c : s) {
        unsigned char u = static_cast<unsigned char>(c);
        if (c == '-' || c == ' ' || c == '\t') continue;
        if (!std::isalnum(u)) return {};
        out.push_back(static_cast<char>(std::toupper(u)));
    }
    return out.size() == 12 ? out : std::string{};
}

bool is_supported_audio(const std::filesystem::path& path) {
    std::string ext = to_lower_ascii(path.extension().string());
    return ext == ".mp3" || ext == ".flac" || ext == ".dsf";
}

std::vector<std::filesystem::path> scan_audio_files(const std::string& folder) {
    std::vector<std::filesystem::path> files;
    std::error_code ec;
    std::filesystem::path root(folder);
    if (!std::filesystem::is_directory(root, ec)) return files;

    auto opts = std::filesystem::directory_options::skip_permission_denied;
    for (std::filesystem::recursive_directory_iterator it(root, opts, ec), end; it != end; it.increment(ec)) {
        if (ec) {
            ec.clear();
            continue;
        }
        std::error_code fec;
        if (!it->is_regular_file(fec) || fec) continue;
        const auto& p = it->path();
        if (is_supported_audio(p)) files.push_back(p);
    }
    std::sort(files.begin(), files.end());
    return files;
}

TrackInfo read_track_metadata(const std::filesystem::path& path) {
    TrackInfo info;
    info.path = path.string();
    info.stem = path.stem().string();
    info.ext = to_lower_ascii(path.extension().string());

    std::ifstream in(path, std::ios::binary);
    if (in) {
        in.seekg(0, std::ios::end);
        std::streamoff sz = in.tellg();
        if (sz > 0) {
            uint64_t file_size = static_cast<uint64_t>(sz);
            in.seekg(0, std::ios::beg);
            if (info.ext == ".mp3") {
                uint64_t audio_start = parse_id3v2(in, 0, file_size, info);
                bool has_v1 = false;
                if (info.title.empty() || info.artist.empty() || info.album.empty()) {
                    has_v1 = parse_id3v1(in, file_size, info);
                } else if (file_size >= 128) {
                    in.seekg(static_cast<std::streamoff>(file_size - 128), std::ios::beg);
                    char tag[3];
                    has_v1 = in.read(tag, 3) && std::memcmp(tag, "TAG", 3) == 0;
                }
                if (info.duration_sec <= 0.0) {
                    info.duration_sec = estimate_mp3_duration(in, audio_start, file_size, has_v1);
                }
            } else if (info.ext == ".flac") {
                parse_flac(in, file_size, info);
            } else if (info.ext == ".dsf") {
                parse_dsf(in, file_size, info);
            }
        }
    }

    if (trim_ascii(info.title).empty()) {
        info.title = info.stem;
        info.used_filename_fallback = true;
    }
    return info;
}

} // namespace ld
