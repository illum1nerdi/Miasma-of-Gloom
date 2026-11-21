// A disc file's bytes changed as the game reads them (translation.cpp: the Brazilian Portuguese pack's map screen), on
// the SDK's kernel::g_file_read, which gives each read by the file's Xbox path and its offset in the file. Pure
// functions, so a tool can try them on reads of its own (scratch tests of partial reads and other files).
#pragma once

#include <algorithm>
#include <cctype>
#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

namespace readpatch {

// at: where in the file; was: the bytes the file known by its SHA-1 has there; now: those the game gets instead
struct Patch {
    uint64_t at = 0;
    std::vector<uint8_t> was, now;
};

// the read of [offset, offset + size) the game got in data: each patch's part this read holds (a read can hold part of
// one, the rest in the read before or after) is changed only where the read holds the known file's bytes, so a file
// that says something else there is left as it is. The parts changed
inline int Apply(const std::vector<Patch>& patches, uint64_t offset, uint8_t* data, size_t size) {
    int changed = 0;
    for (const Patch& p : patches) {
        uint64_t lo = std::max<uint64_t>(offset, p.at), hi = std::min<uint64_t>(offset + size, p.at + p.now.size());
        if (lo >= hi) continue;
        size_t from = size_t(lo - p.at), n = size_t(hi - lo);
        uint8_t* at = data + (lo - offset);
        if (std::memcmp(at, p.was.data() + from, n) != 0) continue;
        std::memcpy(at, p.now.data() + from, n);
        changed++;
    }
    return changed;
}

// the file a read names (its Xbox path, kernel::g_file_read's) is the game disc's file at disc_path ("data\x.dar",
// lower case): on D:, as the game opens its files ("d:\data\x.dar"), or by the disc's device, in any case. Another
// file whose name ends the same (on another drive or in another folder) is not
inline bool IsDiscFile(const std::string& xbox_path, const std::string& disc_path) {
    for (const char* drive : {"d:\\", "\\device\\cdrom0\\"}) {
        size_t d = std::strlen(drive);
        if (xbox_path.size() != d + disc_path.size()) continue;
        bool same = true;
        for (size_t i = 0; same && i < xbox_path.size(); i++) {
            char c = char(std::tolower(static_cast<unsigned char>(xbox_path[i])));
            same = c == (i < d ? drive[i] : disc_path[i - d]);
        }
        if (same) return true;
    }
    return false;
}

}  // namespace readpatch
