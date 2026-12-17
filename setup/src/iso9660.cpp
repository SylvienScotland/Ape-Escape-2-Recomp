#include "iso9660.h"

#include <algorithm>
#include <cctype>
#include <cstring>

namespace
{
    constexpr uint32_t kSector = 2048;

    uint32_t le32(const uint8_t *p)
    {
        return p[0] | (p[1] << 8) | (p[2] << 16) | (static_cast<uint32_t>(p[3]) << 24);
    }

    bool sameNoCase(const std::string &a, const std::string &b)
    {
        return a.size() == b.size() &&
               std::equal(a.begin(), a.end(), b.begin(), [](char x, char y) { return std::tolower(x) == std::tolower(y); });
    }
}

IsoReader::~IsoReader()
{
    close();
}

void IsoReader::close()
{
    if (f_)
        std::fclose(f_);
    f_ = nullptr;
    entries_.clear();
}

bool IsoReader::readSectors(uint32_t lba, uint32_t count, uint8_t *out)
{
    if (_fseeki64(f_, static_cast<int64_t>(lba) * kSector, SEEK_SET) != 0)
        return false;
    return std::fread(out, kSector, count, f_) == count;
}

bool IsoReader::open(const std::wstring &file, std::string &error)
{
    close();
    f_ = _wfopen(file.c_str(), L"rb");
    if (!f_)
    {
        error = "The file could not be opened.";
        return false;
    }
    // the primary volume descriptor is the first descriptor of type 1 from sector 16 on
    uint8_t pvd[kSector];
    bool found = false;
    for (uint32_t lba = 16; lba < 32 && readSectors(lba, 1, pvd); ++lba)
    {
        if (std::memcmp(pvd + 1, "CD001", 5) != 0)
            break;
        if (pvd[0] == 1)
        {
            found = true;
            break;
        }
        if (pvd[0] == 255)
            break;
    }
    if (!found)
    {
        error = "This is not a disc image (no ISO 9660 file system found).";
        close();
        return false;
    }
    const uint8_t *root = pvd + 156;
    if (!walk(le32(root + 2), le32(root + 10), "", 0))
    {
        error = "The disc image is damaged (its file list could not be read).";
        close();
        return false;
    }
    return true;
}

bool IsoReader::walk(uint32_t lba, uint32_t size, const std::string &prefix, int depth)
{
    if (depth > 16 || size == 0 || size > 16u * 1024 * 1024)
        return false;
    std::vector<uint8_t> data((size + kSector - 1) / kSector * kSector);
    if (!readSectors(lba, static_cast<uint32_t>(data.size() / kSector), data.data()))
        return false;
    for (size_t at = 0; at < size;)
    {
        const uint8_t len = data[at];
        if (len == 0)
        {
            at = (at / kSector + 1) * kSector; // records do not cross sectors: the rest of this one is padding
            continue;
        }
        if (at + len > data.size() || len < 34)
            return false;
        const uint8_t *r = data.data() + at;
        const uint8_t nameLen = r[32];
        const bool isDir = (r[25] & 2) != 0;
        at += len;
        if (nameLen == 1 && (r[33] == 0 || r[33] == 1))
            continue; // "." and ".."
        std::string name(reinterpret_cast<const char *>(r + 33), nameLen);
        if (const size_t semi = name.find(';'); semi != std::string::npos)
            name.resize(semi);
        if (!name.empty() && name.back() == '.')
            name.pop_back();
        IsoEntry e;
        e.path = prefix.empty() ? name : prefix + "/" + name;
        e.lba = le32(r + 2);
        e.size = le32(r + 10);
        e.dir = isDir;
        entries_.push_back(e);
        if (isDir && !walk(e.lba, static_cast<uint32_t>(e.size), e.path, depth + 1))
            return false;
    }
    return true;
}

const IsoEntry *IsoReader::find(const std::string &path) const
{
    for (const IsoEntry &e : entries_)
        if (sameNoCase(e.path, path))
            return &e;
    return nullptr;
}

std::string IsoReader::readText(const std::string &path, size_t maxBytes)
{
    const IsoEntry *e = find(path);
    if (!e || e->dir)
        return {};
    std::string text;
    readFile(*e, [&](const uint8_t *p, size_t n) {
        text.append(reinterpret_cast<const char *>(p), std::min(n, maxBytes - text.size()));
        return text.size() < maxBytes;
    });
    return text;
}

bool IsoReader::readFile(const IsoEntry &e, const std::function<bool(const uint8_t *, size_t)> &chunk)
{
    constexpr uint32_t kChunkSectors = 512; // 1 MiB
    std::vector<uint8_t> buf(kChunkSectors * kSector);
    uint64_t left = e.size;
    uint32_t lba = e.lba;
    while (left > 0)
    {
        const uint32_t sectors =
            static_cast<uint32_t>(std::min<uint64_t>(kChunkSectors, (left + kSector - 1) / kSector));
        if (!readSectors(lba, sectors, buf.data()))
            return false;
        const size_t n = static_cast<size_t>(std::min<uint64_t>(left, static_cast<uint64_t>(sectors) * kSector));
        if (!chunk(buf.data(), n))
            return false;
        left -= n;
        lba += sectors;
    }
    return true;
}
