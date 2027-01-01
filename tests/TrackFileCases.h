#pragma once
#include <filesystem>
#include <fstream>
#include <string_view>
#include <windows.h>
#include "TrackFile.h"

inline int trackFileCases()
{
    namespace fs = std::filesystem;
    struct Fixture {
        fs::path dir;
        ~Fixture()
        {
            if (dir.empty()) return;
            std::error_code ignored;
            for (const auto name : {L"track.TXT", L"next.txt", L"notes.log", L"folder.txt"})
                fs::remove(dir / name, ignored);
            fs::remove(dir, ignored);
        }
    } fixture;
    std::error_code error;
    const auto temp = fs::temp_directory_path(error);
    CHECK(!error);
    const auto dir = temp / (L"FluidlyTrackFile-" + std::to_wstring(GetCurrentProcessId()) + L"-" +
                             std::to_wstring(GetTickCount64()));
    CHECK(fs::create_directory(dir, error) && !error);
    fixture.dir = dir;
    const auto file = dir / L"track.TXT";
    const auto next = dir / L"next.txt";
    const auto utf8 = [](const fs::path &path) {
        const auto bytes = path.u8string();
        return std::string(bytes.begin(), bytes.end());
    };
    const auto write = [](const fs::path &path, std::string_view text) {
        std::ofstream out(path, std::ios::binary | std::ios::trunc);
        out.write(text.data(), static_cast<std::streamsize>(text.size()));
        out.close();
        return out.good();
    };

    fluidly::TrackFile reader(utf8(file));
    std::string title, artist;
    CHECK(!reader.poll(title, artist) && title.empty() && artist.empty());
    CHECK(write(file, "\xef\xbb\xbf\t First \xc2\xa0\r\n  Art\xc3\xadst\t\r\nignored"));
    CHECK(reader.poll(title, artist) && title == "First" && artist == "Art\xc3\xadst");
    CHECK(!reader.poll(title, artist) && title == "First" && artist == "Art\xc3\xadst");

    const auto replace = [&]() { return MoveFileExW(next.c_str(), file.c_str(), MOVEFILE_REPLACE_EXISTING); };
    CHECK(write(file, "Track A\n"));
    CHECK(reader.poll(title, artist) && title == "Track A" && artist.empty());
    const auto stamp = fs::last_write_time(file, error);
    CHECK(!error);
    CHECK(write(next, "Track B\n"));
    fs::last_write_time(next, stamp, error);
    CHECK(!error && replace());
    CHECK(reader.poll(title, artist) && title == "Track B" && artist.empty());
    CHECK(write(next, "Track B\n") && replace());
    CHECK(!reader.poll(title, artist) && title == "Track B" && artist.empty());
    CHECK(fs::remove(file, error) && !error);
    CHECK(reader.poll(title, artist) && title.empty() && artist.empty());
    CHECK(!reader.poll(title, artist));

    const std::string limit(4096, 'a'), oversized(4097, 'a');
    for (const std::string_view bad : {std::string_view(oversized), std::string_view("in\0valid", 8),
                                      std::string_view("title\nartist\n\x7f"), std::string_view("\xc0\xaf"),
                                      std::string_view("\xed\xa0\x80"), std::string_view(" \t\r\n ")}) {
        CHECK(write(file, limit));
        CHECK(reader.poll(title, artist) && title == limit && artist.empty());
        CHECK(write(next, bad) && replace());
        CHECK(reader.poll(title, artist) && title.empty() && artist.empty());
        CHECK(!reader.poll(title, artist));
    }
    CHECK(write(file, "\nSecond line"));
    CHECK(reader.poll(title, artist) && title.empty() && artist == "Second line");
    const HANDLE writer = CreateFileW(file.c_str(), GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                                      nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    CHECK(writer != INVALID_HANDLE_VALUE);
    const bool cleared = reader.poll(title, artist);
    CHECK(CloseHandle(writer));
    CHECK(cleared && title.empty() && artist.empty());
    CHECK(reader.poll(title, artist) && title.empty() && artist == "Second line");

    CHECK(write(dir / L"notes.log", "wrong extension"));
    CHECK(fs::create_directory(dir / L"folder.txt", error) && !error);
    const auto name = utf8(file);
    for (const auto &bad : {utf8(dir / L"notes.log"), utf8(dir / L"folder.txt"),
                           std::string("track.TXT"), std::string("\\\\?\\UNC\\"),
                           "\\\\?\\" + name, name + ":stream.txt", name.substr(0, 2) + "track.TXT",
                           utf8(dir) + "\\.\\track.TXT", name + "."}) {
        fluidly::TrackFile rejected(bad);
        title = "previous title";
        artist = "previous artist";
        CHECK(rejected.poll(title, artist) && title.empty() && artist.empty());
        CHECK(!rejected.poll(title, artist));
    }
    return 0;
}
