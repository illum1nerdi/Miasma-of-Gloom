// Guest memory read for tests with both ends of every read checked (translation.cpp's textfill): pure functions over
// a page check, so a tool can try them on a memory of its own (scratch tests of a table at a page's end).
#pragma once

#include <cstdint>
#include <cstring>

namespace guestread {

// 4 bytes at va, when its first and last are in committed pages (committed(va): the page holding va is) and va is in
// the guest's space above its first 64 KB
template <class Committed>
bool Read32(const uint8_t* base, const Committed& committed, uint64_t va, uint32_t& out) {
    if (va < 0x10000 || va > 0xFFFFFFFCull || !committed(uint32_t(va)) || !committed(uint32_t(va + 3))) return false;
    std::memcpy(&out, base + va, 4);
    return true;
}

// why a text of the string table could not be had
enum class TableError { kNone, kPointer, kHeader, kCount, kEntries, kId, kEntry, kText };

inline const char* TableErrorName(TableError e) {
    switch (e) {
    case TableError::kNone: return "none";
    case TableError::kPointer: return "pointer";
    case TableError::kHeader: return "header";
    case TableError::kCount: return "count";
    case TableError::kEntries: return "entries";
    case TableError::kId: return "id";
    case TableError::kEntry: return "entry";
    case TableError::kText: return "text";
    }
    return "?";
}

// The game's string table (its address at table_at): a header of 0x10 bytes, its count of texts at +4, then one guest
// address a text ID. The address of text id, or 0 with error set: the table's address, its count (read, then 1 to
// 0xFFFF), its entries (the first's and the last's words committed), the ID (below the count, checked before any
// offset is made of it) and its entry, each in turn; a text's own bytes are its reader's to check
template <class Committed>
uint32_t TableText(const uint8_t* base, const Committed& committed, uint32_t table_at, uint32_t id, TableError& error) {
    uint32_t table = 0, count = 0, text = 0;
    error = TableError::kNone;
    if (!Read32(base, committed, table_at, table) || !table) return error = TableError::kPointer, 0;
    if (!Read32(base, committed, uint64_t(table) + 4, count)) return error = TableError::kHeader, 0;
    if (count == 0 || count > 0xFFFF) return error = TableError::kCount, 0;
    uint32_t first = 0, last = 0;
    if (!Read32(base, committed, uint64_t(table) + 0x10, first) ||
        !Read32(base, committed, uint64_t(table) + 0x10 + uint64_t(count - 1) * 4, last))
        return error = TableError::kEntries, 0;
    if (id >= count) return error = TableError::kId, 0;
    if (!Read32(base, committed, uint64_t(table) + 0x10 + uint64_t(id) * 4, text)) return error = TableError::kEntry, 0;
    if (!text) return error = TableError::kText, 0;
    return text;
}

}  // namespace guestread
