#pragma once
// Shared test helpers: temp directory and legacy Python preset-builder database fixture.
#include <doctest.h>
#include <sqlite3.h>
#include <unistd.h>

#include <clocale>
#include <filesystem>
#include <string>

namespace legacyfx {
namespace fs = std::filesystem;

struct TempDir {
    fs::path path;
    TempDir() {
        static int n = 0;
        path = fs::temp_directory_path() /
               ("mt_legacy_test_" + std::to_string(static_cast<long>(::getpid())) + "_" + std::to_string(n++));
        fs::remove_all(path);
        fs::create_directories(path);
    }
    ~TempDir() { std::error_code ec; fs::remove_all(path, ec); }
};

// Switches LC_NUMERIC to a comma-decimal locale for the scope when one is
// installed (as the Qt GUI does through setlocale(LC_ALL, "")); `active`
// tells whether the switch happened.
struct CommaLocale {
    std::string previous;
    bool active = false;
    CommaLocale() {
        if (const char* cur = std::setlocale(LC_NUMERIC, nullptr)) previous = cur;
        for (const char* name : {"fr_FR.UTF-8", "fr_FR.utf8", "de_DE.UTF-8", "de_DE.utf8"}) {
            if (std::setlocale(LC_NUMERIC, name)) { active = true; break; }
        }
    }
    ~CommaLocale() { std::setlocale(LC_NUMERIC, previous.empty() ? "C" : previous.c_str()); }
    CommaLocale(const CommaLocale&) = delete;
    CommaLocale& operator=(const CommaLocale&) = delete;
};

inline void rawExec(const fs::path& file, const std::string& sql) {
    sqlite3* db = nullptr;
    REQUIRE(sqlite3_open(file.string().c_str(), &db) == SQLITE_OK);
    char* err = nullptr;
    const int rc = sqlite3_exec(db, sql.c_str(), nullptr, nullptr, &err);
    if (err) sqlite3_free(err);
    sqlite3_close(db);
    REQUIRE(rc == SQLITE_OK);
}

// Builds a database with the old Python preset-builder schema:
// 3 tracks (flac, mp3, no hash), 1 preset, 2 links.
inline void makeLegacy(const fs::path& file, bool withNoHashTrack = false) {
    rawExec(file, R"SQL(
CREATE TABLE tracks (id INTEGER PRIMARY KEY, file_path TEXT NOT NULL UNIQUE, file_hash TEXT,
  duration_s REAL, sample_rate INTEGER, channels INTEGER, added_at TEXT DEFAULT (datetime('now')),
  analyzed_at TEXT);
CREATE TABLE track_metadata (track_id INTEGER PRIMARY KEY REFERENCES tracks(id) ON DELETE CASCADE,
  title TEXT, artist TEXT, album TEXT, year INTEGER, genre TEXT, mood TEXT, source TEXT,
  mb_recording_id TEXT, updated_at TEXT DEFAULT (datetime('now')));
CREATE TABLE track_analysis (track_id INTEGER PRIMARY KEY REFERENCES tracks(id) ON DELETE CASCADE,
  band_rms_db TEXT NOT NULL, band_correlation TEXT NOT NULL, band_transient_db TEXT NOT NULL,
  overall_rms_db REAL NOT NULL, overall_correlation REAL NOT NULL, analyzed_at TEXT DEFAULT (datetime('now')));
CREATE TABLE presets (id INTEGER PRIMARY KEY, name TEXT NOT NULL UNIQUE, description TEXT,
  xml_path TEXT, track_count INTEGER, created_at TEXT DEFAULT (datetime('now')));
CREATE TABLE preset_tracks (preset_id INTEGER REFERENCES presets(id) ON DELETE CASCADE,
  track_id INTEGER REFERENCES tracks(id) ON DELETE CASCADE, PRIMARY KEY (preset_id, track_id));
INSERT INTO tracks(id,file_path,file_hash,duration_s,added_at) VALUES
  (1,'/m/a.flac','hashA',200.5,'2024-01-01 10:00:00'),
  (2,'/m/b.mp3','hashB',180.0,'2024-01-02 10:00:00'),
  (3,'/m/c.ogg','hashC',90.0,'2024-01-03 10:00:00');
INSERT INTO track_metadata(track_id,title,artist,genre,source) VALUES (1,'Song A','Artist A','Rock','embedded_tags');
INSERT INTO track_analysis VALUES (1,'[-20,-21,-22,-23,-24,-25,-26]','[1,0.9,0.8,0.7,0.6,0.5,0.4]',
  '[10,11,12,13,14,15,16]',-18.5,0.95,datetime('now'));
INSERT INTO presets(id,name,description) VALUES (1,'Rock ref','legacy preset');
INSERT INTO preset_tracks VALUES (1,1),(1,2);
)SQL");
    if (withNoHashTrack)
        rawExec(file, "INSERT INTO tracks(id,file_path,file_hash) VALUES (4,'/m/d.wav',NULL),(5,'/m/e.wav','');");
}

} // namespace legacyfx
