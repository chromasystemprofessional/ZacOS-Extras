#include "macfile.h"
#include "hfsvolume.h"

#include <algorithm>
#include <cstdio>
#include <sys/stat.h>

namespace zaccard {

static uint16_t crc16Xmodem(const uint8_t *data, size_t length) {
	uint16_t crc = 0;
	for (size_t i = 0; i < length; i++) {
		crc ^= uint16_t(data[i] << 8);
		for (int bit = 0; bit < 8; bit++) {
			crc = (crc & 0x8000) ? uint16_t((crc << 1) ^ 0x1021) : uint16_t(crc << 1);
		}
	}
	return crc;
}

static size_t roundUp128(size_t n) {
	return (n + 127) & ~size_t(127);
}

/* MacBinary has no magic number of its own (III adds 'mBIN'), so it is
 * recognized by its zero bytes, a sane name and fork lengths that fit. */
static bool looksLikeMacBinary(const Reader &r) {
	if (r.size() < 128 || r.u8(0) != 0 || r.u8(74) != 0 || r.u8(82) != 0) {
		return false;
	}
	const uint8_t nameLength = r.u8(1);
	if (nameLength < 1 || nameLength > 63) {
		return false;
	}
	const uint32_t dataLength = r.u32(83), rsrcLength = r.u32(87);
	if (dataLength > kMaxStackFileSize || rsrcLength > kMaxStackFileSize) {
		return false;
	}
	const uint16_t secondary = r.u16(120);
	const size_t needed = 128 + roundUp128(secondary) + roundUp128(dataLength);
	if (needed + rsrcLength > r.size() + 127) {
		return false;
	}
	const uint16_t crc = r.u16(124);
	if (crc != 0 && crc == crc16Xmodem(r.data(), 124)) {
		return true; /* MacBinary II/III */
	}
	if (r.u32(102) == fourCC("mBIN")) {
		return true;
	}
	/* MacBinary I: bytes 99-125 were zero. */
	for (size_t i = 99; i < 126; i++) {
		if (r.u8(i) != 0) {
			return false;
		}
	}
	return true;
}

bool unwrapMacFile(Bytes file, MacFile &out, std::string &error) {
	const Reader r(file);
	const uint32_t magic = r.u32(0);
	if (magic == 0x00051600 || magic == 0x00051607) {
		const uint16_t entries = r.u16(24);
		if (!r.has(26, size_t(entries) * 12)) {
			error = "The AppleSingle header is damaged.";
			return false;
		}
		out.container = magic == 0x00051600 ? "AppleSingle" : "AppleDouble";
		bool haveData = false;
		for (uint16_t i = 0; i < entries; i++) {
			const size_t e = 26 + size_t(i) * 12;
			const uint32_t id = r.u32(e), offset = r.u32(e + 4), length = r.u32(e + 8);
			if (!r.has(offset, length)) {
				error = "An AppleSingle entry runs past the end of the file.";
				return false;
			}
			if (id == 1) {
				out.dataFork = r.bytes(offset, length);
				haveData = true;
			} else if (id == 2) {
				out.resourceFork = r.bytes(offset, length);
				out.resourceForkSource = out.container;
			} else if (id == 9 && length >= 8) {
				out.type = r.u32(offset);
				out.creator = r.u32(offset + 4);
			}
		}
		if (!haveData && magic == 0x00051607) {
			error = "This is an AppleDouble header; open the file beside it instead.";
			return false;
		}
		return true;
	}
	if (looksLikeMacBinary(r)) {
		const uint32_t dataLength = r.u32(83), rsrcLength = r.u32(87);
		const size_t dataOffset = 128 + roundUp128(r.u16(120));
		const size_t rsrcOffset = dataOffset + roundUp128(dataLength);
		out.container = "MacBinary";
		out.type = r.u32(65);
		out.creator = r.u32(69);
		out.dataFork = r.bytes(dataOffset, dataLength);
		if (rsrcLength > 0 && r.has(rsrcOffset, rsrcLength)) {
			out.resourceFork = r.bytes(rsrcOffset, rsrcLength);
			out.resourceForkSource = "MacBinary";
		}
		if (!r.ok()) {
			error = "The MacBinary file is truncated.";
			return false;
		}
		return true;
	}
	out.dataFork = std::move(file);
	return true;
}

bool parseAppleDouble(const Bytes &file, MacFile &out) {
	const Reader r(file);
	if (r.u32(0) != 0x00051607) {
		return false;
	}
	const uint16_t entries = r.u16(24);
	if (!r.has(26, size_t(entries) * 12)) {
		return false;
	}
	for (uint16_t i = 0; i < entries; i++) {
		const size_t e = 26 + size_t(i) * 12;
		const uint32_t id = r.u32(e), offset = r.u32(e + 4), length = r.u32(e + 8);
		if (!r.has(offset, length)) {
			return false;
		}
		if (id == 2) {
			out.resourceFork = r.bytes(offset, length);
		} else if (id == 9 && length >= 8 && out.type == 0) {
			out.type = r.u32(offset);
			out.creator = r.u32(offset + 4);
		}
	}
	return true;
}

static void put32(Bytes &b, size_t at, uint32_t v) {
	for (int i = 0; i < 4; i++) b[at + size_t(i)] = uint8_t(v >> (24 - 8 * i));
}

Bytes wrapMacBinary(const Bytes &dataFork, const Bytes &resourceFork, const std::string &name,
		uint32_t type, uint32_t creator) {
	Bytes out(128, 0);
	std::string macName = name;
	if (macName.size() > 63) {
		macName.resize(63);
	}
	out[1] = uint8_t(macName.size());
	std::copy(macName.begin(), macName.end(), out.begin() + 2);
	put32(out, 65, type);
	put32(out, 69, creator);
	put32(out, 83, uint32_t(dataFork.size()));
	put32(out, 87, uint32_t(resourceFork.size()));
	out.insert(out.end(), dataFork.begin(), dataFork.end());
	out.resize(roundUp128(out.size()), 0);
	out.insert(out.end(), resourceFork.begin(), resourceFork.end());
	return out;
}

Bytes wrapAppleSingle(const Bytes &dataFork, const Bytes &resourceFork, uint32_t type,
		uint32_t creator) {
	const bool haveRsrc = !resourceFork.empty();
	const uint16_t entries = haveRsrc ? 3 : 2; /* data, resource, Finder info */
	size_t offset = 26 + size_t(entries) * 12;
	const size_t dataOffset = offset;
	offset += dataFork.size();
	offset = (offset + 3) & ~size_t(3);
	const size_t rsrcOffset = offset;
	if (haveRsrc) {
		offset += resourceFork.size();
		offset = (offset + 3) & ~size_t(3);
	}
	const size_t finderOffset = offset;
	offset += 8;
	Bytes out(offset, 0);
	put32(out, 0, 0x00051600);
	put32(out, 4, 0x00020000);
	out[24] = uint8_t(entries >> 8);
	out[25] = uint8_t(entries);
	size_t e = 26;
	auto entry = [&](uint32_t id, size_t at, size_t length) {
		put32(out, e, id);
		put32(out, e + 4, uint32_t(at));
		put32(out, e + 8, uint32_t(length));
		e += 12;
	};
	entry(1, dataOffset, dataFork.size());
	if (haveRsrc) {
		entry(2, rsrcOffset, resourceFork.size());
	}
	entry(9, finderOffset, 8);
	std::copy(dataFork.begin(), dataFork.end(), out.begin() + ptrdiff_t(dataOffset));
	if (haveRsrc) {
		std::copy(resourceFork.begin(), resourceFork.end(), out.begin() + ptrdiff_t(rsrcOffset));
	}
	put32(out, finderOffset, type);
	put32(out, finderOffset + 4, creator);
	return out;
}

bool readFileLimited(const std::string &path, size_t limit, Bytes &out, std::string &error) {
	struct stat st;
	if (stat(path.c_str(), &st) != 0 || !S_ISREG(st.st_mode)) {
		error = "The file couldn't be found.";
		return false;
	}
	if (size_t(st.st_size) > limit) {
		error = "The file is too large to be a HyperCard stack.";
		return false;
	}
	FILE *f = fopen(path.c_str(), "rb");
	if (!f) {
		error = "The file couldn't be opened.";
		return false;
	}
	out.resize(size_t(st.st_size));
	const size_t got = out.empty() ? 0 : fread(out.data(), 1, out.size(), f);
	fclose(f);
	if (got != out.size()) {
		error = "The file couldn't be read.";
		return false;
	}
	return true;
}

static bool regularFile(const std::string &path) {
	struct stat st;
	return stat(path.c_str(), &st) == 0 && S_ISREG(st.st_mode) && st.st_size > 0;
}

bool loadMacFile(const std::string &path, MacFile &out, std::string &error) {
	Bytes file;
	if (!readFileLimited(path, kMaxStackFileSize, file, error)) {
		return false;
	}
	if (!unwrapMacFile(std::move(file), out, error)) {
		return false;
	}
	if (!out.resourceFork.empty()) {
		return true;
	}
	const size_t slash = path.rfind('/');
	const std::string dir = slash == std::string::npos ? "." : path.substr(0, slash);
	const std::string name = slash == std::string::npos ? path : path.substr(slash + 1);
	const size_t dot = name.rfind('.');
	const std::string stem = dot == std::string::npos || dot == 0 ? name : name.substr(0, dot);
	struct Candidate {
		std::string path;
		bool appleDouble;
	};
	const Candidate candidates[] = {
		{ path + "/..namedfork/rsrc", false },
		{ path + "/rsrc", false },
		{ dir + "/._" + name, true },
		{ dir + "/.AppleDouble/" + name, true },
		{ dir + "/.rsrc/" + name, false }, /* SheepShaver's shared folders */
		{ dir + "/" + stem + ".rsrc", false },
	};
	for (const Candidate &c : candidates) {
		if (!regularFile(c.path)) {
			continue;
		}
		Bytes fork;
		std::string ignored;
		if (!readFileLimited(c.path, kMaxStackFileSize, fork, ignored)) {
			continue;
		}
		if (c.appleDouble) {
			if (!parseAppleDouble(fork, out)) {
				continue;
			}
		} else {
			out.resourceFork = std::move(fork);
		}
		if (!out.resourceFork.empty()) {
			out.resourceForkSource = c.path;
			break;
		}
	}
	if (out.resourceFork.empty()) {
		/* Linux's HFS driver exposes only data forks; read the resource
		 * fork straight out of the loop-backed image instead. */
		Bytes fork;
		uint32_t type = 0, creator = 0;
		std::string source;
		if (mountedHfsResourceFork(path, fork, type, creator, source)) {
			if (!fork.empty()) {
				out.resourceFork = std::move(fork);
				out.resourceForkSource = source;
			}
			if (!out.type) {
				out.type = type;
				out.creator = creator;
			}
		}
	}
	return true;
}

} // namespace zaccard
