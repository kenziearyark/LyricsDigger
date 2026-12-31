 <div align="center">
  <img src="./assets/ic_launcher.svg" alt="LyricsDigger logo" width="200">
  <h1>LyricsDigger</h1>
  <p>
    <strong>Automated lyrics fetching for your local music library.</strong>
  </p>
  <p>
    A lightweight Android application for finding and downloading
    synchronized lyrics for your offline music collection.
  </p>
  <p>
    <img src="https://img.shields.io/badge/Platform-Android-3DDC84?style=flat-square&logo=android&logoColor=white" alt="Android">
    <img src="https://img.shields.io/badge/Language-C%2B%2B17-00599C?style=flat-square&logo=cplusplus&logoColor=white" alt="C++17">
    <img src="https://img.shields.io/badge/Language-Java-ED8B00?style=flat-square&logo=openjdk&logoColor=white" alt="Java">
    <img src="https://img.shields.io/badge/Build-CMake-064F8C?style=flat-square&logo=cmake&logoColor=white" alt="CMake">
  </p>
  <p>
    <a href="#features">Features</a> ·
    <a href="#supported-formats">Formats</a> ·
    <a href="#installation">Installation</a> ·
    <a href="#building-from-source">Build</a> ·
    <a href="#architecture">Architecture</a>
  </p>
</div>

⸻

<h2>Features</h2>

* Automatic lyric fetching – Search online lyric databases without manually looking up individual tracks.
* Enhanced LRC support – Retrieves word-synchronized lyrics rather than settling for ordinary timestamped lyrics.
* Multiple audio formats – Supports MP3, FLAC, and DSF files.
* Metadata-based matching – Uses available track metadata to find accurate lyric matches.
* Recursive library scanning – Scans selected folders and their subdirectories.
* Automatic file placement – Saves lyrics next to their corresponding audio files.
* Existing lyric detection – Skips tracks that already have valid Enhanced LRC files.
* Live scan progress – Displays progress, successful downloads, skipped tracks, and failed matches.
* Lightweight architecture – Uses native C++ for metadata parsing and lyric processing.

<h2>How It Works</h2>

LyricsDigger automates the process of finding synchronized lyrics for your local music collection.

1. Select a music folder containing your audio files.
2. Scan your library for supported audio formats.
3. Extract track metadata to identify each song.
4. Search online databases for matching Enhanced LRC lyrics.
5. Save the results beside the original audio files.

Music/
├── Artist/
│   ├── Album/
│   │   ├── Track 01.flac
│   │   ├── Track 01.lrc
│   │   ├── Track 02.dsf
│   │   └── Track 02.lrc

Lyrics are saved using the same filename as the corresponding audio track.

<h2>Supported Formats</h2>

Format	Extension
MPEG Audio	.mp3
Free Lossless Audio Codec	.flac
Direct Stream Digital	.dsf

<h2>Lyric Sources</h2>

LyricsDigger currently searches these online providers:

* lrc.red
* LRCLIB

The application prioritizes Enhanced LRC results containing word-level timestamps.

If a suitable match cannot be found, the track is reported as a missed result.

<h2>Requirements</h2>

* Android 7.0 (API 24) or newer.
* Internet connection for online lyric searches.
* Access to the music directory.
* Supported audio files in the selected directory.

Storage permissions: LyricsDigger requires storage access to scan your music library and write .lrc files alongside your audio tracks. On Android 11 and newer, this uses Android’s All files access permission.

<h2>Disclaimer</h2>

LyricsDigger retrieves lyrics from third-party services. Availability, accuracy, and licensing of lyric content depend on the respective providers.

This project does not host or maintain its own lyric database.
