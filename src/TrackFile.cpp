#include "TrackFile.h"
#include <array>
#include <string_view>
#include <windows.h>
#include <winternl.h>

#pragma comment(lib, "ntdll.lib")

namespace fluidly {
namespace {
constexpr size_t maxFileBytes = 4096;
constexpr size_t maxPathChars = 1024;

bool txtExtension(std::wstring_view name)
{
    if (name.size() < 4) return false;
    const auto ext = name.substr(name.size() - 4);
    return ext[0] == L'.' && (ext[1] == L't' || ext[1] == L'T') &&
           (ext[2] == L'x' || ext[2] == L'X') && (ext[3] == L't' || ext[3] == L'T');
}

std::wstring localPath(std::string_view utf8)
{
    if (utf8.size() < 7 || utf8.size() > 4 * maxPathChars) return {};
    wchar_t wide[maxPathChars];
    const auto count = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, utf8.data(),
                                           static_cast<int>(utf8.size()), wide,
                                           static_cast<int>(maxPathChars));
    if (count < 7) return {};
    for (int i = 0; i < count; ++i)
        if (wide[i] == L'/') wide[i] = L'\\';
    const wchar_t drive = wide[0] | 0x20;
    const std::wstring_view path(wide, count);
    if (drive < L'a' || drive > L'z' || wide[1] != L':' || wide[2] != L'\\' ||
        !txtExtension(path)) return {};
    size_t start = 3;
    for (size_t i = start; i <= path.size(); ++i) {
        if (i == path.size() || path[i] == L'\\') {
            if (i == start || path[i - 1] == L'.' || path[i - 1] == L' ') return {};
            start = i + 1;
        } else if (path[i] < L' ' || std::wstring_view(L":*?\"<>|").find(path[i]) != std::wstring_view::npos) {
            return {};
        }
    }
    return std::wstring(path);
}

class File {
public:
    HANDLE handle = nullptr;
    File() = default;
    File(const File &) = delete;
    File &operator=(const File &) = delete;
    ~File() { if (handle) CloseHandle(handle); }

    bool open(const std::wstring &path)
    {
        const wchar_t drive[] = {path[0], L':', L'\0'};
        wchar_t target[1024];
        if (!QueryDosDeviceW(drive, target, static_cast<DWORD>(std::size(target)))) return false;
        const std::wstring_view device(target); // The first entry is the current mapping.
        constexpr std::wstring_view volume = L"\\Device\\HarddiskVolume";
        if (!device.starts_with(volume) || device.size() == volume.size()) return false;
        for (const auto c : device.substr(volume.size()))
            if (c < L'0' || c > L'9') return false;

        // Resolve the drive mapping before opening; refuse *all* reparses in the
        // resulting volume path, including junctions that race a poll.
        wchar_t full[std::size(target) + maxPathChars];
        device.copy(full, device.size());
        path.copy(full + device.size(), path.size() - 2, 2);
        const auto bytes = static_cast<USHORT>((device.size() + path.size() - 2) * sizeof(wchar_t));
        UNICODE_STRING name{bytes, bytes, full};
        OBJECT_ATTRIBUTES attributes{sizeof(attributes), nullptr, &name,
                                     OBJ_CASE_INSENSITIVE | OBJ_DONT_REPARSE, nullptr, nullptr};
        IO_STATUS_BLOCK io{};
        // Do not wait for an oplock break, recall offline data, or share writes.
        return NtCreateFile(&handle, FILE_READ_DATA | FILE_READ_ATTRIBUTES | SYNCHRONIZE,
                            &attributes, &io, nullptr, 0, FILE_SHARE_READ | FILE_SHARE_DELETE,
                            FILE_OPEN, FILE_NON_DIRECTORY_FILE | FILE_SYNCHRONOUS_IO_NONALERT |
                            FILE_COMPLETE_IF_OPLOCKED | FILE_OPEN_NO_RECALL, nullptr, 0) == 0;
    }
};

bool textName(HANDLE file)
{
    // 8.3 aliases can give a file with a longer extension an apparent .TXT suffix.
    struct { DWORD length; wchar_t name[maxPathChars]; } normalized;
    return GetFileInformationByHandleEx(file, FileNormalizedNameInfo, &normalized, sizeof(normalized)) &&
           txtExtension({normalized.name, normalized.length / sizeof(wchar_t)});
}

bool stillCurrent(HANDLE file, const std::wstring &path)
{
    File current;
    FILE_ID_INFO before, after;
    return current.open(path) &&
           GetFileInformationByHandleEx(file, FileIdInfo, &before, sizeof(before)) &&
           GetFileInformationByHandleEx(current.handle, FileIdInfo, &after, sizeof(after)) &&
           before.VolumeSerialNumber == after.VolumeSerialNumber &&
           std::string_view(reinterpret_cast<const char *>(before.FileId.Identifier), sizeof(before.FileId.Identifier)) ==
           std::string_view(reinterpret_cast<const char *>(after.FileId.Identifier), sizeof(after.FileId.Identifier));
}

bool trimSpace(unsigned c)
{
    return c == '\t' || c == ' ' || c == 0xA0 || c == 0x1680 || (c >= 0x2000 && c <= 0x200A) ||
           c == 0x2028 || c == 0x2029 || c == 0x202F || c == 0x205F || c == 0x3000;
}

using Fields = std::array<std::string_view, 2>;

Fields parse(std::string_view text)
{
    if (text.starts_with("\xef\xbb\xbf")) text.remove_prefix(3);
    if (text.empty() || !MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, text.data(),
                                             static_cast<int>(text.size()), nullptr, 0)) return {};
    Fields fields{};
    size_t line = 0, first = 0;
    for (size_t i = 0; i < text.size();) {
        const auto start = i;
        unsigned c = static_cast<unsigned char>(text[i++]);
        if (c >= 0xC0) { // Strict UTF-8 validation above guarantees the continuation bytes.
            const unsigned tail = c < 0xE0 ? 1 : c < 0xF0 ? 2 : 3;
            c &= 0x7F >> (tail + 1);
            for (unsigned j = 0; j < tail; ++j)
                c = (c << 6) | (static_cast<unsigned char>(text[i++]) & 0x3F);
        }
        if (c == '\r' || c == '\n') {
            if (c == '\r' && i < text.size() && text[i] == '\n') ++i;
            ++line;
        } else if ((c < 0x20 && c != '\t') || (c >= 0x7F && c <= 0x9F)) {
            return {};
        } else if (line < fields.size() && !trimSpace(c)) {
            if (fields[line].empty()) first = start;
            fields[line] = text.substr(first, i - first);
        }
    }
    return fields;
}

Fields readTrack(const std::wstring &path, char (&buffer)[maxFileBytes + 1])
{
    File file;
    if (path.empty() || !file.open(path) || GetFileType(file.handle) != FILE_TYPE_DISK) return {};
    BY_HANDLE_FILE_INFORMATION info;
    constexpr DWORD rejected = FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_DEVICE | FILE_ATTRIBUTE_REPARSE_POINT |
                               FILE_ATTRIBUTE_OFFLINE | FILE_ATTRIBUTE_RECALL_ON_OPEN | FILE_ATTRIBUTE_RECALL_ON_DATA_ACCESS;
    if (!GetFileInformationByHandle(file.handle, &info) || (info.dwFileAttributes & rejected) ||
        info.nFileSizeHigh || info.nFileSizeLow > maxFileBytes || !textName(file.handle)) return {};
    DWORD size;
    if (!ReadFile(file.handle, buffer, static_cast<DWORD>(sizeof(buffer)), &size, nullptr) ||
        size != info.nFileSizeLow) return {};
    const auto fields = parse({buffer, size});
    if ((!fields[0].empty() || !fields[1].empty()) && !stillCurrent(file.handle, path)) return {};
    return fields;
}
}

TrackFile::TrackFile(const std::string &path) : path(localPath(path)) {}

bool TrackFile::poll(std::string &title, std::string &artist)
{
    char buffer[maxFileBytes + 1];
    const auto [newTitle, newArtist] = readTrack(path, buffer);
    const bool titleChanged = title != newTitle, artistChanged = artist != newArtist;
    if (titleChanged) title = newTitle;
    if (artistChanged) artist = newArtist;
    return titleChanged || artistChanged;
}
}
