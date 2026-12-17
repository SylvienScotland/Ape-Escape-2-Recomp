#pragma once
// Reads PS2 memory card images (PCSX2 .ps2 files, 8 MB, with or without the 16 ECC bytes per page) so the
// game's save folders can be copied into the recompiled game's mc0 folder.
#include <cstdint>
#include <string>
#include <vector>

struct McFile
{
    std::string name;
    std::vector<uint8_t> data;
};

struct McFolder
{
    std::string name; // e.g. "BASLUS-20685"
    std::vector<McFile> files;
};

// the save folders whose names start with prefix ("BASLUS-20685": Ape Escape 2 USA); false and error set when the
// file is not a memory card image
bool readMemoryCardFolders(const std::wstring &image, const std::string &prefix, std::vector<McFolder> &out,
                           std::string &error);
