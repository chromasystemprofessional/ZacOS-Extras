#pragma once

/*
 * Bounds-checked big-endian reading for HyperCard's Macintosh data. Every
 * read past the end yields zero and clears ok() rather than touching memory
 * outside the buffer: stacks are untrusted input.
 */

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace zaccard {

using Bytes = std::vector<uint8_t>;

/* Some copies of classic Mac files have a four-byte "\x01src" marker
 * inserted after every 64K of the original stream.  Remove the markers
 * in place; returns whether any were found. */
bool cleanInsertedMarkers(Bytes &data);

constexpr uint32_t fourCC(const char (&s)[5]) {
	return (uint32_t(uint8_t(s[0])) << 24) | (uint32_t(uint8_t(s[1])) << 16)
		| (uint32_t(uint8_t(s[2])) << 8) | uint32_t(uint8_t(s[3]));
}
std::string fourCCString(uint32_t code);

class Reader {
public:
	Reader() = default;
	Reader(const uint8_t *data, size_t size) : m_data(data), m_size(size) {}
	explicit Reader(const Bytes &bytes) : Reader(bytes.data(), bytes.size()) {}

	size_t size() const { return m_size; }
	const uint8_t *data() const { return m_data; }
	bool has(size_t offset, size_t length) const {
		return offset <= m_size && length <= m_size - offset;
	}
	/* False once any read went out of bounds. */
	bool ok() const { return m_ok; }

	uint8_t u8(size_t offset) const;
	uint16_t u16(size_t offset) const;
	int16_t s16(size_t offset) const { return int16_t(u16(offset)); }
	uint32_t u32(size_t offset) const;
	int32_t s32(size_t offset) const { return int32_t(u32(offset)); }

	/* A view of [offset, offset + length), clipped to this one. */
	Reader sub(size_t offset, size_t length) const;
	/* A NUL-terminated string (MacRoman bytes), stopping at the end of the
	 * view if the NUL is missing; *next is the offset after the NUL. */
	std::string cString(size_t offset, size_t *next = nullptr) const;
	std::string pString(size_t offset) const;
	Bytes bytes(size_t offset, size_t length) const;

private:
	const uint8_t *m_data = nullptr;
	size_t m_size = 0;
	mutable bool m_ok = true;
};

/* Mac OS Roman, the encoding of all HyperCard text. Every character maps to
 * one UTF-16 unit, so character offsets (style runs, chunks) carry over. */
char16_t macRomanToUnicode(uint8_t c);
/* '?' for characters MacRoman lacks. */
uint8_t unicodeToMacRoman(char16_t c);
std::string macRomanToUtf8(const std::string &s);
std::string utf8ToMacRoman(const std::string &s);

} // namespace zaccard
