#include "bytes.h"

#include <cstring>

namespace zaccard {

bool cleanInsertedMarkers(Bytes &data) {
	if (data.size() <= 0x10004 || std::memcmp(data.data() + 0x10000, "\x01src", 4) != 0) {
		return false;
	}
	size_t write = 0, at = 0, original = 0;
	while (at < data.size()) {
		if (original > 0 && original % 0x10000 == 0 && at + 4 <= data.size()
				&& std::memcmp(data.data() + at, "\x01src", 4) == 0) {
			at += 4;
		}
		if (at >= data.size()) break;
		data[write++] = data[at++];
		original++;
	}
	data.resize(write);
	return true;
}

std::string fourCCString(uint32_t code) {
	std::string s;
	for (int shift = 24; shift >= 0; shift -= 8) {
		const char c = char((code >> shift) & 0xFF);
		s += (c >= 0x20 && c < 0x7F) ? c : '?';
	}
	return s;
}

uint8_t Reader::u8(size_t offset) const {
	if (!has(offset, 1)) {
		m_ok = false;
		return 0;
	}
	return m_data[offset];
}

uint16_t Reader::u16(size_t offset) const {
	if (!has(offset, 2)) {
		m_ok = false;
		return 0;
	}
	return uint16_t((m_data[offset] << 8) | m_data[offset + 1]);
}

uint32_t Reader::u32(size_t offset) const {
	if (!has(offset, 4)) {
		m_ok = false;
		return 0;
	}
	return (uint32_t(m_data[offset]) << 24) | (uint32_t(m_data[offset + 1]) << 16)
		| (uint32_t(m_data[offset + 2]) << 8) | uint32_t(m_data[offset + 3]);
}

Reader Reader::sub(size_t offset, size_t length) const {
	if (offset > m_size) {
		m_ok = false;
		return Reader();
	}
	if (length > m_size - offset) {
		m_ok = false;
		length = m_size - offset;
	}
	return Reader(m_data + offset, length);
}

std::string Reader::cString(size_t offset, size_t *next) const {
	std::string s;
	size_t i = offset;
	while (i < m_size && m_data[i] != 0) {
		s += char(m_data[i]);
		i++;
	}
	if (next) {
		*next = i < m_size ? i + 1 : m_size;
	}
	return s;
}

std::string Reader::pString(size_t offset) const {
	const size_t length = u8(offset);
	if (!has(offset + 1, length)) {
		return {};
	}
	return std::string(reinterpret_cast<const char *>(m_data + offset + 1), length);
}

Bytes Reader::bytes(size_t offset, size_t length) const {
	if (!has(offset, length)) {
		m_ok = false;
		return {};
	}
	return Bytes(m_data + offset, m_data + offset + length);
}

static const char16_t kMacRomanHigh[128] = {
	0x00C4, 0x00C5, 0x00C7, 0x00C9, 0x00D1, 0x00D6, 0x00DC, 0x00E1,
	0x00E0, 0x00E2, 0x00E4, 0x00E3, 0x00E5, 0x00E7, 0x00E9, 0x00E8,
	0x00EA, 0x00EB, 0x00ED, 0x00EC, 0x00EE, 0x00EF, 0x00F1, 0x00F3,
	0x00F2, 0x00F4, 0x00F6, 0x00F5, 0x00FA, 0x00F9, 0x00FB, 0x00FC,
	0x2020, 0x00B0, 0x00A2, 0x00A3, 0x00A7, 0x2022, 0x00B6, 0x00DF,
	0x00AE, 0x00A9, 0x2122, 0x00B4, 0x00A8, 0x2260, 0x00C6, 0x00D8,
	0x221E, 0x00B1, 0x2264, 0x2265, 0x00A5, 0x00B5, 0x2202, 0x2211,
	0x220F, 0x03C0, 0x222B, 0x00AA, 0x00BA, 0x03A9, 0x00E6, 0x00F8,
	0x00BF, 0x00A1, 0x00AC, 0x221A, 0x0192, 0x2248, 0x2206, 0x00AB,
	0x00BB, 0x2026, 0x00A0, 0x00C0, 0x00C3, 0x00D5, 0x0152, 0x0153,
	0x2013, 0x2014, 0x201C, 0x201D, 0x2018, 0x2019, 0x00F7, 0x25CA,
	0x00FF, 0x0178, 0x2044, 0x20AC, 0x2039, 0x203A, 0xFB01, 0xFB02,
	0x2021, 0x00B7, 0x201A, 0x201E, 0x2030, 0x00C2, 0x00CA, 0x00C1,
	0x00CB, 0x00C8, 0x00CD, 0x00CE, 0x00CF, 0x00CC, 0x00D3, 0x00D4,
	0xF8FF, 0x00D2, 0x00DA, 0x00DB, 0x00D9, 0x0131, 0x02C6, 0x02DC,
	0x00AF, 0x02D8, 0x02D9, 0x02DA, 0x00B8, 0x02DD, 0x02DB, 0x02C7,
};

char16_t macRomanToUnicode(uint8_t c) {
	return c < 0x80 ? char16_t(c) : kMacRomanHigh[c - 0x80];
}

uint8_t unicodeToMacRoman(char16_t c) {
	if (c < 0x80) {
		return uint8_t(c);
	}
	for (int i = 0; i < 128; i++) {
		if (kMacRomanHigh[i] == c) {
			return uint8_t(0x80 + i);
		}
	}
	return '?';
}

static void appendUtf8(std::string &out, uint32_t u) {
	if (u < 0x80) {
		out += char(u);
	} else if (u < 0x800) {
		out += char(0xC0 | (u >> 6));
		out += char(0x80 | (u & 0x3F));
	} else {
		out += char(0xE0 | (u >> 12));
		out += char(0x80 | ((u >> 6) & 0x3F));
		out += char(0x80 | (u & 0x3F));
	}
}

std::string macRomanToUtf8(const std::string &s) {
	std::string out;
	out.reserve(s.size());
	for (char c : s) {
		appendUtf8(out, macRomanToUnicode(uint8_t(c)));
	}
	return out;
}

std::string utf8ToMacRoman(const std::string &s) {
	std::string out;
	for (size_t i = 0; i < s.size();) {
		const uint8_t c = uint8_t(s[i]);
		uint32_t u = c;
		size_t length = 1;
		if (c >= 0xF0) {
			length = 4;
			u = '?';
		} else if (c >= 0xE0 && i + 2 < s.size()) {
			length = 3;
			u = ((c & 0x0F) << 12) | ((uint8_t(s[i + 1]) & 0x3F) << 6) | (uint8_t(s[i + 2]) & 0x3F);
		} else if (c >= 0xC0 && i + 1 < s.size()) {
			length = 2;
			u = ((c & 0x1F) << 6) | (uint8_t(s[i + 1]) & 0x3F);
		} else if (c >= 0x80) {
			u = '?';
		}
		out += char(u > 0xFFFF ? '?' : unicodeToMacRoman(char16_t(u)));
		i += length;
	}
	return out;
}

} // namespace zaccard
