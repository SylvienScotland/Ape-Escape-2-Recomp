#include "memcard.h"

#include <cstdio>
#include <cstring>

namespace
{
    constexpr uint16_t kExists = 0x8000, kDirectory = 0x0020, kFile = 0x0010;
    constexpr uint32_t kEntrySize = 512;

    uint16_t le16(const uint8_t *p)
    {
        return static_cast<uint16_t>(p[0] | (p[1] << 8));
    }
    uint32_t le32(const uint8_t *p)
    {
        return p[0] | (p[1] << 8) | (p[2] << 16) | (static_cast<uint32_t>(p[3]) << 24);
    }

    class Card
    {
    public:
        bool load(const std::wstring &file, std::string &error)
        {
            FILE *f = _wfopen(file.c_str(), L"rb");
            if (!f)
            {
                error = "The file could not be opened.";
                return false;
            }
            _fseeki64(f, 0, SEEK_END);
            const int64_t size = _ftelli64(f);
            _fseeki64(f, 0, SEEK_SET);
            if (size <= 0 || size > 64ll * 1024 * 1024)
            {
                std::fclose(f);
                error = "This is not a PS2 memory card file.";
                return false;
            }
            raw_.resize(static_cast<size_t>(size));
            const bool ok = std::fread(raw_.data(), 1, raw_.size(), f) == raw_.size();
            std::fclose(f);
            if (ok && raw_.size() >= 28 && raw_[0] == 0xFF && raw_[1] == 0xFF && raw_[27] == 0xFF)
            {
                error = "This memory card is blank (it was never formatted), so it has no saves.";
                return false;
            }
            if (!ok || raw_.size() < 512 || std::memcmp(raw_.data(), "Sony PS2 Memory Card Format ", 28) != 0)
            {
                error = "This is not a PS2 memory card file.";
                return false;
            }
            const uint8_t *sb = raw_.data();
            pageLen_ = le16(sb + 40);
            pagesPerCluster_ = le16(sb + 42);
            allocOffset_ = le32(sb + 52);
            rootCluster_ = le32(sb + 60);
            for (int i = 0; i < 32; ++i)
                ifc_[i] = le32(sb + 80 + 4 * i);
            if (pageLen_ != 512 || pagesPerCluster_ == 0 || pagesPerCluster_ > 16)
            {
                error = "This memory card file has a layout this tool does not know.";
                return false;
            }
            // with ECC every page carries 16 spare bytes
            const size_t pages = raw_.size() / pageLen_;
            stride_ = (raw_.size() % (pageLen_ + 16u) == 0 && raw_.size() / (pageLen_ + 16u) >= 1024) ? pageLen_ + 16u
                                                                                                         : pageLen_;
            (void)pages;
            clusterSize_ = static_cast<uint32_t>(pageLen_) * pagesPerCluster_;
            return true;
        }

        // an absolute cluster's bytes (clusterSize_), or empty when it is outside the image
        std::vector<uint8_t> cluster(uint32_t abs) const
        {
            std::vector<uint8_t> out;
            out.reserve(clusterSize_);
            for (uint32_t p = 0; p < pagesPerCluster_; ++p)
            {
                const size_t at = (static_cast<size_t>(abs) * pagesPerCluster_ + p) * stride_;
                if (at + pageLen_ > raw_.size())
                    return {};
                out.insert(out.end(), raw_.begin() + at, raw_.begin() + at + pageLen_);
            }
            return out;
        }

        // the FAT entry of a cluster (relative to the allocation area): next cluster, 0xFFFFFFFF at the end
        uint32_t fat(uint32_t rel) const
        {
            const uint32_t perCluster = clusterSize_ / 4;
            const uint32_t fatOffset = rel % perCluster;
            const uint32_t indirectIndex = rel / perCluster;
            const uint32_t indirectOffset = indirectIndex % perCluster;
            const uint32_t dblIndex = indirectIndex / perCluster;
            if (dblIndex >= 32)
                return 0xFFFFFFFFu;
            const std::vector<uint8_t> ind = cluster(ifc_[dblIndex]);
            if (ind.empty())
                return 0xFFFFFFFFu;
            const std::vector<uint8_t> fatc = cluster(le32(ind.data() + 4 * indirectOffset));
            if (fatc.empty())
                return 0xFFFFFFFFu;
            return le32(fatc.data() + 4 * fatOffset);
        }

        // the bytes of a chain of clusters starting at rel, at most maxBytes
        bool chain(uint32_t rel, uint64_t maxBytes, std::vector<uint8_t> &out) const
        {
            out.clear();
            for (int guard = 0; out.size() < maxBytes && guard < 65536; ++guard)
            {
                const std::vector<uint8_t> c = cluster(rel + allocOffset_);
                if (c.empty())
                    return false;
                out.insert(out.end(), c.begin(), c.end());
                const uint32_t next = fat(rel);
                if ((next & 0x80000000u) == 0 || next == 0xFFFFFFFFu)
                    break; // free cluster or end of chain
                rel = next & 0x7FFFFFFFu;
            }
            if (out.size() > maxBytes)
                out.resize(static_cast<size_t>(maxBytes));
            return true;
        }

        uint32_t root() const { return rootCluster_; }

    private:
        std::vector<uint8_t> raw_;
        uint16_t pageLen_ = 512, pagesPerCluster_ = 2;
        uint32_t stride_ = 512, clusterSize_ = 1024, allocOffset_ = 0, rootCluster_ = 0;
        uint32_t ifc_[32] = {};
    };

    struct Entry
    {
        uint16_t mode;
        uint32_t length, cluster;
        std::string name;
    };

    // a directory's entries: count of them (a directory's entry in its parent has the count in its length; the
    // root's is in its own "." entry)
    bool readDir(const Card &card, uint32_t cluster, uint32_t count, std::vector<Entry> &out)
    {
        if (count == 0 || count > 4096)
            return false;
        std::vector<uint8_t> all;
        if (!card.chain(cluster, static_cast<uint64_t>(count) * kEntrySize, all))
            return false;
        out.clear();
        for (uint32_t i = 0; i < count && (i + 1) * kEntrySize <= all.size(); ++i)
        {
            const uint8_t *e = all.data() + i * kEntrySize;
            Entry d;
            d.mode = le16(e);
            d.length = le32(e + 4);
            d.cluster = le32(e + 16);
            d.name.assign(reinterpret_cast<const char *>(e + 64), strnlen(reinterpret_cast<const char *>(e + 64), 32));
            if ((d.mode & kExists) != 0 && d.name != "." && d.name != "..")
                out.push_back(d);
        }
        return true;
    }

    uint32_t rootCount(const Card &card)
    {
        std::vector<uint8_t> first;
        if (!card.chain(card.root(), kEntrySize, first) || first.size() < kEntrySize)
            return 0;
        return le32(first.data() + 4);
    }
}

bool readMemoryCardFolders(const std::wstring &image, const std::string &prefix, std::vector<McFolder> &out,
                           std::string &error)
{
    out.clear();
    Card card;
    if (!card.load(image, error))
        return false;
    std::vector<Entry> root;
    if (!readDir(card, card.root(), rootCount(card), root))
    {
        error = "The memory card's file list could not be read.";
        return false;
    }
    for (const Entry &d : root)
    {
        if ((d.mode & kDirectory) == 0 || d.name.compare(0, prefix.size(), prefix) != 0)
            continue;
        std::vector<Entry> files;
        if (!readDir(card, d.cluster, d.length, files))
            continue;
        McFolder folder;
        folder.name = d.name;
        for (const Entry &f : files)
        {
            if ((f.mode & kFile) == 0)
                continue;
            McFile mf;
            mf.name = f.name;
            if (f.length > 0 && !card.chain(f.cluster, f.length, mf.data))
                continue;
            folder.files.push_back(std::move(mf));
        }
        if (!folder.files.empty())
            out.push_back(std::move(folder));
    }
    return true;
}
