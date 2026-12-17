#pragma once
// A reader for the ISO 9660 file system of a PS2 DVD image (2048-byte sectors).
#include <cstdint>
#include <cstdio>
#include <functional>
#include <string>
#include <vector>

struct IsoEntry
{
    std::string path; // "APE2_USA/BGM.BIN", '/' separated, no ";1"
    uint32_t lba = 0;
    uint64_t size = 0;
    bool dir = false;
};

class IsoReader
{
public:
    ~IsoReader();
    bool open(const std::wstring &file, std::string &error);
    void close();

    // every file and directory, depth first
    const std::vector<IsoEntry> &entries() const { return entries_; }
    const IsoEntry *find(const std::string &path) const; // case-insensitive
    std::string readText(const std::string &path, size_t maxBytes = 4096);

    // the file's bytes in chunks; false when the image cannot be read or chunk() returns false
    bool readFile(const IsoEntry &e, const std::function<bool(const uint8_t *, size_t)> &chunk);

private:
    bool readSectors(uint32_t lba, uint32_t count, uint8_t *out);
    bool walk(uint32_t lba, uint32_t size, const std::string &prefix, int depth);

    FILE *f_ = nullptr;
    std::vector<IsoEntry> entries_;
};
