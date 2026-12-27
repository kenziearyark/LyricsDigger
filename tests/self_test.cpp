#include <cassert>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

#include "lyrics.hpp"
#include "metadata.hpp"

namespace fs = std::filesystem;

static void push_be24(std::vector<uint8_t>& b, uint32_t v) {
    b.push_back(static_cast<uint8_t>((v >> 16) & 0xFF));
    b.push_back(static_cast<uint8_t>((v >> 8) & 0xFF));
    b.push_back(static_cast<uint8_t>(v & 0xFF));
}

static void push_be32(std::vector<uint8_t>& b, uint32_t v) {
    b.push_back(static_cast<uint8_t>((v >> 24) & 0xFF));
    b.push_back(static_cast<uint8_t>((v >> 16) & 0xFF));
    b.push_back(static_cast<uint8_t>((v >> 8) & 0xFF));
    b.push_back(static_cast<uint8_t>(v & 0xFF));
}

static void push_le32(std::vector<uint8_t>& b, uint32_t v) {
    b.push_back(static_cast<uint8_t>(v & 0xFF));
    b.push_back(static_cast<uint8_t>((v >> 8) & 0xFF));
    b.push_back(static_cast<uint8_t>((v >> 16) & 0xFF));
    b.push_back(static_cast<uint8_t>((v >> 24) & 0xFF));
}

static void push_le64(std::vector<uint8_t>& b, uint64_t v) {
    for (int i = 0; i < 8; ++i) b.push_back(static_cast<uint8_t>((v >> (i * 8)) & 0xFF));
}

static void push_synchsafe(std::vector<uint8_t>& b, uint32_t v) {
    b.push_back(static_cast<uint8_t>((v >> 21) & 0x7F));
    b.push_back(static_cast<uint8_t>((v >> 14) & 0x7F));
    b.push_back(static_cast<uint8_t>((v >> 7) & 0x7F));
    b.push_back(static_cast<uint8_t>(v & 0x7F));
}

static void push_str(std::vector<uint8_t>& b, const std::string& s) {
    b.insert(b.end(), s.begin(), s.end());
}

static std::vector<uint8_t> make_id3v23_frame(const std::string& id, uint8_t enc, const std::string& text) {
    std::vector<uint8_t> f;
    push_str(f, id);
    push_be32(f, static_cast<uint32_t>(1 + text.size()));
    f.push_back(0);
    f.push_back(0);
    f.push_back(enc);
    push_str(f, text);
    return f;
}

static std::vector<uint8_t> make_id3v23_tag(const std::vector<std::vector<uint8_t>>& frames) {
    std::vector<uint8_t> body;
    for (const auto& f : frames) body.insert(body.end(), f.begin(), f.end());
    std::vector<uint8_t> out = {'I', 'D', '3', 3, 0, 0};
    push_synchsafe(out, static_cast<uint32_t>(body.size()));
    out.insert(out.end(), body.begin(), body.end());
    return out;
}

static void write_bin(const fs::path& p, const std::vector<uint8_t>& data) {
    std::ofstream out(p, std::ios::binary | std::ios::trunc);
    assert(out.good());
    out.write(reinterpret_cast<const char*>(data.data()), static_cast<std::streamsize>(data.size()));
    assert(out.good());
}

static void test_metadata(const fs::path& dir) {
    // 1. MP3 with ID3v2.3 (UTF-16LE title + UTF-8 artist + TSRC + TLEN)
    std::string tit2_u16 = {'\xFF', '\xFE', 'I', 0, 'd', 0, 'o', 0, 'l', 0};
    auto tag = make_id3v23_tag({
        make_id3v23_frame("TIT2", 1, tit2_u16),
        make_id3v23_frame("TPE1", 3, "YOASOBI"),
        make_id3v23_frame("TALB", 3, "E-SIDE 3"),
        make_id3v23_frame("TSRC", 3, "jpp30-230-0335"),
        make_id3v23_frame("TLEN", 3, "213234"),
    });
    fs::path mp3_path = dir / "01_idol.mp3";
    write_bin(mp3_path, tag);
    auto mp3 = ld::read_track_metadata(mp3_path);
    assert(!mp3.used_filename_fallback);
    assert(mp3.title == "Idol");
    assert(mp3.artist == "YOASOBI");
    assert(mp3.album == "E-SIDE 3");
    assert(mp3.isrc == "JPP302300335");
    assert(mp3.duration_sec > 213.0 && mp3.duration_sec < 214.0);

    // 2. MP3 with no metadata -> filename fallback without extension
    fs::path bare_mp3 = dir / "Queen - Bohemian Rhapsody.mp3";
    write_bin(bare_mp3, {0x00, 0x01, 0x02, 0x03});
    auto bare = ld::read_track_metadata(bare_mp3);
    assert(bare.used_filename_fallback);
    assert(bare.title == "Queen - Bohemian Rhapsody");

    // 3. FLAC with STREAMINFO (44100 Hz, 44100*200 samples = 200s) + skipped PICTURE + VORBIS_COMMENT
    std::vector<uint8_t> flac = {'f', 'L', 'a', 'C'};
    // STREAMINFO block (not last, type 0, len 34)
    flac.push_back(0x00);
    push_be24(flac, 34);
    std::vector<uint8_t> si(34, 0);
    // 44100 = 0x0AC44 -> bits 0..19 of bytes 10..12
    si[10] = 0x0A;
    si[11] = 0xC4;
    si[12] = 0x40;
    uint64_t total_samples = 44100ULL * 200ULL;
    si[13] = static_cast<uint8_t>((total_samples >> 32) & 0x0F);
    si[14] = static_cast<uint8_t>((total_samples >> 24) & 0xFF);
    si[15] = static_cast<uint8_t>((total_samples >> 16) & 0xFF);
    si[16] = static_cast<uint8_t>((total_samples >> 8) & 0xFF);
    si[17] = static_cast<uint8_t>(total_samples & 0xFF);
    flac.insert(flac.end(), si.begin(), si.end());
    // Dummy PICTURE block (type 6, len 16)
    flac.push_back(0x06);
    push_be24(flac, 16);
    flac.resize(flac.size() + 16, 0xAA);
    // VORBIS_COMMENT block (last, type 4)
    std::vector<uint8_t> vc;
    std::string vendor = "test";
    push_le32(vc, static_cast<uint32_t>(vendor.size()));
    push_str(vc, vendor);
    std::vector<std::string> comments = {"title=Instant Crush", "ARTIST=Daft Punk", "artist=Julian Casablancas", "isrc=USQX91300105"};
    push_le32(vc, static_cast<uint32_t>(comments.size()));
    for (const auto& c : comments) {
        push_le32(vc, static_cast<uint32_t>(c.size()));
        push_str(vc, c);
    }
    flac.push_back(0x84);
    push_be24(flac, static_cast<uint32_t>(vc.size()));
    flac.insert(flac.end(), vc.begin(), vc.end());
    fs::path flac_path = dir / "sub" / "track.FLAC";
    fs::create_directories(flac_path.parent_path());
    write_bin(flac_path, flac);
    auto fi = ld::read_track_metadata(flac_path);
    assert(!fi.used_filename_fallback);
    assert(fi.title == "Instant Crush");
    assert(fi.artist == "Daft Punk, Julian Casablancas");
    assert(fi.isrc == "USQX91300105");
    assert(fi.duration_sec > 199.9 && fi.duration_sec < 200.1);

    // 4. DSF with fmt chunk (2822400 Hz, 2822400 * 355 samples) + trailing ID3v2.3
    auto dsf_tag = make_id3v23_tag({
        make_id3v23_frame("TIT2", 3, "Bohemian Rhapsody"),
        make_id3v23_frame("TPE1", 3, "Queen"),
    });
    uint64_t meta_off = 28 + 52 + 12;
    std::vector<uint8_t> dsf;
    push_str(dsf, "DSD ");
    push_le64(dsf, 28);
    push_le64(dsf, meta_off + dsf_tag.size());
    push_le64(dsf, meta_off);
    push_str(dsf, "fmt ");
    push_le64(dsf, 52);
    push_le32(dsf, 1); // format version
    push_le32(dsf, 0); // format id
    push_le32(dsf, 2); // stereo
    push_le32(dsf, 2); // channels
    push_le32(dsf, 2822400); // DSD64
    push_le32(dsf, 1);
    push_le64(dsf, 2822400ULL * 355ULL);
    push_le32(dsf, 4096);
    push_le32(dsf, 0);
    push_str(dsf, "data");
    push_le64(dsf, 12);
    dsf.insert(dsf.end(), dsf_tag.begin(), dsf_tag.end());
    fs::path dsf_path = dir / "br.dsf";
    write_bin(dsf_path, dsf);
    auto di = ld::read_track_metadata(dsf_path);
    assert(!di.used_filename_fallback);
    assert(di.title == "Bohemian Rhapsody");
    assert(di.artist == "Queen");
    assert(di.duration_sec > 354.9 && di.duration_sec < 355.1);

    // 5. Ignored extension check
    write_bin(dir / "ignore.wav", {1, 2, 3});
    auto scanned = ld::scan_audio_files(dir.string());
    assert(scanned.size() == 4);
}

static void test_lyrics_formats() {
    assert(ld::format_lrc_timestamp(1999, true) == "<00:02.00>");
    assert(ld::format_lrc_timestamp(61234, false) == "[01:01.23]");

    std::string enhanced =
        "[ti:Test]\n[00:00.00]<00:00.00>Is <00:00.46>this <00:00.81>real? <00:01.20>\n";
    std::string plain_synced =
        "[00:00.00]Is this real?\n[00:02.00]Yes it is\n";
    assert(ld::is_enhanced_lrc(enhanced));
    assert(!ld::is_enhanced_lrc(plain_synced));
    assert(!ld::is_enhanced_lrc("plain lyrics\nno timestamps"));

    // Real LRCLIB lyricsfile structure (with escaped single quote and end_ms)
    std::string yaml =
        "version: '1.0'\n"
        "metadata:\n"
        "  title: Bohemian Rhapsody\n"
        "  artist: Queen\n"
        "  duration_ms: 353000\n"
        "lines:\n"
        "- text: I'm just a poor boy\n"
        "  start_ms: 25890\n"
        "  end_ms: 30356\n"
        "  words:\n"
        "  - text: 'I''m '\n"
        "    start_ms: 25890\n"
        "  - text: 'just '\n"
        "    start_ms: 26216\n"
        "  - text: 'a '\n"
        "    start_ms: 26577\n"
        "  - text: 'poor '\n"
        "    start_ms: 26749\n"
        "  - text: boy\n"
        "    start_ms: 27337\n";
    ld::TrackInfo fb;
    std::string lrc = ld::lyricsfile_to_enhanced_lrc(yaml, fb);
    assert(ld::is_enhanced_lrc(lrc));
    assert(lrc.find("[ti:Bohemian Rhapsody]") != std::string::npos);
    assert(lrc.find("[length:05:53]") != std::string::npos);
    assert(lrc.find("[00:25.89]<00:25.89>I'm <00:26.22>just <00:26.58>a <00:26.75>poor <00:27.34>boy<00:30.36>") != std::string::npos);

    // JSON with UTF-16 surrogate pair
    ld::JsonValue jv;
    assert(ld::parse_json(R"({"artist":"A\u0020B","sym":"\uD83D\uDE00","ok":true,"n":12.5})", jv));
    assert(jv.get("artist")->as_string() == "A B");
    assert(jv.get("sym")->as_string() == "\xF0\x9F\x98\x80");
    assert(jv.get("ok")->as_bool() == true);
    assert(jv.get("n")->as_number() == 12.5);
}

static void test_pipeline_and_fallback(const fs::path& dir) {
    // End-to-end mocked pipeline:
    // - 01_idol.mp3 -> hits lrc.red via ISRC directly
    // - track.FLAC -> lrc.red returns line-only, falls back to lrclib.net lyricsfile -> Enhanced LRC
    // - br.dsf -> already skipped? no, written via lrc.red search
    // - bare mp3 -> uses filename stem
    std::atomic<bool> cancel{false};
    auto http = [](const std::string& url) -> ld::HttpResponse {
        if (url == "https://lrc.red/s/JPP302300335.lrc") {
            return {200, "[00:00.57]<00:00.57>Hello <00:00.90>world <00:01.20>\n"};
        }
        if (url == "https://lrc.red/s/USQX91300105.lrc") {
            // Non-enhanced LRC must be rejected so we fall through to lrclib.net.
            return {200, "[00:10.00]Line synced only\n[00:14.00]Should not be accepted\n"};
        }
        if (url.find("https://lrc.red/search.json?q=") == 0) {
            if (url.find("Bohemian") != std::string::npos) {
                return {200, R"json({"hits":[{"isrc":"GBUM71029604","title":"Bohemian Rhapsody (Remastered 2011)","artist":"Queen","duration":356.5}]})json"};
            }
            return {200, R"({"hits":[]})"};
        }
        if (url == "https://lrc.red/s/GBUM71029604.lrc") {
            return {200, "[00:00.00]<00:00.00>Is <00:00.46>this <00:00.81>real? <00:01.50>\n"};
        }
        if (url.find("https://lrclib.net/api/v2/search?") == 0) {
            return {200, R"([{"id":999,"trackName":"Instant Crush","artistName":"Daft Punk","duration":200.0,"instrumental":false,"hasWordSync":true}])"};
        }
        if (url == "https://lrclib.net/api/get/999") {
            return {200, R"({"id":999,"syncedLyrics":"[00:10.00]plain","lyricsfile":"version: '1.0'\nmetadata:\n  title: Instant Crush\n  artist: Daft Punk\nlines:\n- text: I did not want\n  start_ms: 10000\n  end_ms: 12000\n  words:\n  - text: 'I '\n    start_ms: 10000\n  - text: 'did '\n    start_ms: 10400\n  - text: 'not '\n    start_ms: 10800\n  - text: want\n    start_ms: 11200\n"})"};
        }
        return {404, ""};
    };

    auto sum = ld::process_folder(dir.string(), http, cancel, [](int) {}, nullptr);
    assert(sum.total == 4 && sum.saved == 4 && sum.errors == 0 && sum.missed == 0);
    assert(fs::is_regular_file(dir / "01_idol.lrc"));
    assert(fs::is_regular_file(dir / "Queen - Bohemian Rhapsody.lrc"));
    assert(fs::is_regular_file(dir / "sub" / "track.lrc"));
    assert(fs::is_regular_file(dir / "br.lrc"));

    // Second run must skip all 4 because enhanced .lrc files already exist.
    auto sum2 = ld::process_folder(dir.string(), http, cancel, [](int) {}, nullptr);
    assert(sum2.total == 4 && sum2.skipped == 4 && sum2.saved == 0);

    // Ensure non-enhanced lyrics are never written as .lrc.
    fs::path miss_dir = dir / "miss";
    fs::create_directories(miss_dir);
    write_bin(miss_dir / "NoEnhanced.mp3", {0, 1, 2, 3});
    auto line_only_http = [](const std::string&) -> ld::HttpResponse {
        return {200, "[00:01.00]Line only\n[00:03.00]Still line only\n"};
    };
    auto sum3 = ld::process_folder(miss_dir.string(), line_only_http, cancel, [](int) {}, nullptr);
    assert(sum3.total == 1 && sum3.missed == 1 && sum3.saved == 0);
    assert(!fs::exists(miss_dir / "NoEnhanced.lrc"));
}

int main() {
    fs::path tmp = fs::temp_directory_path() / "lyricsdigger_self_test";
    fs::remove_all(tmp);
    fs::create_directories(tmp);
    test_metadata(tmp);
    test_lyrics_formats();
    test_pipeline_and_fallback(tmp);
    fs::remove_all(tmp);
    std::puts("ALL_SELF_TESTS_PASSED");
    return 0;
}
