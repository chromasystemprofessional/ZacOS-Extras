#include "hfsvolume.h"

#include <algorithm>
#include <cctype>
#include <cerrno>
#include <climits>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fcntl.h>
#include <fstream>
#include <map>
#include <set>
#include <sstream>
#include <string>
#include <sys/stat.h>
#include <tuple>
#include <unistd.h>
#include <vector>

namespace zaccard {

namespace {

constexpr uint64_t kMaxForkSize = 256ull * 1024 * 1024;

uint16_t be16(const uint8_t *p) {
	return uint16_t((uint16_t(p[0]) << 8) | uint16_t(p[1]));
}

uint32_t be32(const uint8_t *p) {
	return (uint32_t(p[0]) << 24) | (uint32_t(p[1]) << 16) | (uint32_t(p[2]) << 8)
		| uint32_t(p[3]);
}

uint64_t be64(const uint8_t *p) {
	return (uint64_t(be32(p)) << 32) | uint64_t(be32(p + 4));
}

std::string trimLine(std::string text) {
	while (!text.empty() && (text.back() == '\n' || text.back() == '\r' || text.back() == ' ')) {
		text.pop_back();
	}
	size_t start = 0;
	while (start < text.size() && (text[start] == ' ' || text[start] == '\t')) {
		start++;
	}
	return text.substr(start);
}

bool readSmallFile(const std::string &path, std::string &out) {
	std::ifstream in(path);
	if (!in) return false;
	std::ostringstream buffer;
	buffer << in.rdbuf();
	out = buffer.str();
	return true;
}

/* mountinfo escapes spaces, tabs, newlines and backslashes as \ooo. */
std::string unescapeMount(const std::string &text) {
	std::string out;
	out.reserve(text.size());
	for (size_t i = 0; i < text.size(); i++) {
		if (text[i] == '\\' && i + 3 < text.size() && text[i + 1] >= '0' && text[i + 1] <= '7'
				&& text[i + 2] >= '0' && text[i + 2] <= '7'
				&& text[i + 3] >= '0' && text[i + 3] <= '7') {
			int value = (text[i + 1] - '0') * 64 + (text[i + 2] - '0') * 8
				+ (text[i + 3] - '0');
			out.push_back(char(value));
			i += 3;
		} else {
			out.push_back(text[i]);
		}
	}
	return out;
}

std::vector<std::string> splitPath(const std::string &path) {
	std::vector<std::string> parts;
	size_t at = 0;
	while (at < path.size()) {
		while (at < path.size() && path[at] == '/') at++;
		if (at >= path.size()) break;
		size_t end = path.find('/', at);
		if (end == std::string::npos) end = path.size();
		parts.push_back(path.substr(at, end - at));
		at = end;
	}
	return parts;
}

char asciiFold(char c) {
	if (c >= 'A' && c <= 'Z') return char(c - 'A' + 'a');
	return c;
}

bool namesEqual(const std::string &a, const std::string &b) {
	if (a.size() != b.size()) return false;
	for (size_t i = 0; i < a.size(); i++) {
		char ca = a[i], cb = b[i];
		/* HFS swaps ':' and '/' between Finder and POSIX names. */
		if ((ca == ':' && cb == '/') || (ca == '/' && cb == ':')) continue;
		if (asciiFold(ca) != asciiFold(cb)) return false;
	}
	return true;
}

std::string utf16beToUtf8(const uint8_t *bytes, size_t units) {
	std::string out;
	for (size_t i = 0; i < units; i++) {
		uint32_t cp = be16(bytes + i * 2);
		if (cp >= 0xD800 && cp <= 0xDBFF && i + 1 < units) {
			uint32_t low = be16(bytes + (i + 1) * 2);
			if (low >= 0xDC00 && low <= 0xDFFF) {
				cp = 0x10000 + ((cp - 0xD800) << 10) + (low - 0xDC00);
				i++;
			}
		}
		if (cp < 0x80) {
			out.push_back(char(cp));
		} else if (cp < 0x800) {
			out.push_back(char(0xC0 | (cp >> 6)));
			out.push_back(char(0x80 | (cp & 0x3F)));
		} else if (cp < 0x10000) {
			out.push_back(char(0xE0 | (cp >> 12)));
			out.push_back(char(0x80 | ((cp >> 6) & 0x3F)));
			out.push_back(char(0x80 | (cp & 0x3F)));
		} else {
			out.push_back(char(0xF0 | (cp >> 18)));
			out.push_back(char(0x80 | ((cp >> 12) & 0x3F)));
			out.push_back(char(0x80 | ((cp >> 6) & 0x3F)));
			out.push_back(char(0x80 | (cp & 0x3F)));
		}
	}
	return out;
}

struct Extent {
	uint32_t start = 0;
	uint32_t count = 0;
};

struct CatalogEntry {
	std::string name;
	bool folder = false;
	uint32_t parent = 0;
	uint32_t id = 0;
	uint32_t fileType = 0;
	uint32_t creator = 0;
	uint64_t resourceSize = 0;
	std::vector<Extent> resourceExtents;
};

using OverflowMap = std::map<std::tuple<uint8_t, uint32_t, uint32_t>, std::vector<Extent>>;

std::vector<Extent> extents16(const uint8_t *p, size_t pairs, size_t available) {
	std::vector<Extent> out;
	if (available < pairs * 4) return out;
	for (size_t i = 0; i < pairs; i++) {
		Extent e;
		e.start = be16(p + i * 4);
		e.count = be16(p + i * 4 + 2);
		if (e.count) out.push_back(e);
	}
	return out;
}

std::vector<Extent> extents32(const uint8_t *p, size_t pairs, size_t available) {
	std::vector<Extent> out;
	if (available < pairs * 8) return out;
	for (size_t i = 0; i < pairs; i++) {
		Extent e;
		e.start = be32(p + i * 8);
		e.count = be32(p + i * 8 + 4);
		if (e.count) out.push_back(e);
	}
	return out;
}

class ImageReader {
public:
	~ImageReader() {
		if (m_fd >= 0) ::close(m_fd);
	}

	bool open(const std::string &path, uint64_t base) {
		m_fd = ::open(path.c_str(), O_RDONLY | O_CLOEXEC);
		if (m_fd < 0) return false;
		struct stat st;
		if (fstat(m_fd, &st) != 0 || st.st_size < 0) return false;
		uint64_t size = uint64_t(st.st_size);
		if (base > size) return false;
		m_base = base;
		m_size = size - base;
		return true;
	}

	uint64_t size() const { return m_size; }

	bool readAt(uint64_t offset, size_t length, uint8_t *out) const {
		if (length == 0) return true;
		if (offset > m_size || uint64_t(length) > m_size - offset) return false;
		size_t got = 0;
		while (got < length) {
			ssize_t n = pread(m_fd, out + got, length - got, off_t(m_base + offset + got));
			if (n < 0) {
				if (errno == EINTR) continue;
				return false;
			}
			if (n == 0) return false;
			got += size_t(n);
		}
		return true;
	}

	bool readBytes(uint64_t offset, size_t length, Bytes &out) const {
		out.resize(length);
		return readAt(offset, length, out.data());
	}

private:
	int m_fd = -1;
	uint64_t m_base = 0;
	uint64_t m_size = 0;
};

template <typename Fn>
void forEachLeafRecord(const Bytes &tree, Fn fn) {
	if (tree.size() < 36) return;
	uint16_t nodeSize = be16(tree.data() + 32);
	if (nodeSize < 512 || (nodeSize & 1) || tree.size() < nodeSize) return;
	size_t nodes = tree.size() / nodeSize;
	for (size_t nodeIndex = 1; nodeIndex < nodes; nodeIndex++) {
		const uint8_t *node = tree.data() + nodeIndex * nodeSize;
		if (node[8] != 0xFF) continue; /* leaf node */
		size_t count = be16(node + 10);
		if (count == 0 || count > (size_t(nodeSize) - 14) / 2) continue;
		size_t table = size_t(nodeSize) - 2 * count;
		for (size_t index = 0; index < count; index++) {
			size_t slot = size_t(nodeSize) - 2 * (index + 1);
			size_t offset = be16(node + slot);
			if (offset < 14 || offset >= table) continue;
			fn(node, size_t(nodeSize), offset);
		}
	}
}

class HfsCatalog {
public:
	bool load(ImageReader &image) {
		Bytes header;
		if (!image.readBytes(1024, 512, header)) return false;
		if (header.size() >= 2 && header[0] == 'B' && header[1] == 'D') {
			return loadHfs(image, header);
		}
		if (header.size() >= 2 && header[0] == 'H' && (header[1] == '+' || header[1] == 'X')) {
			return loadHfsPlus(image, header);
		}
		return false;
	}

	bool findFile(const std::vector<std::string> &components, CatalogEntry &out) const {
		if (components.empty()) return false;
		uint32_t parent = 2;
		for (size_t i = 0; i < components.size(); i++) {
			bool last = i + 1 == components.size();
			auto it = m_children.find(parent);
			if (it == m_children.end()) return false;
			const CatalogEntry *found = nullptr;
			for (const CatalogEntry &entry : it->second) {
				if (entry.folder != !last || !namesEqual(entry.name, components[i])) continue;
				found = &entry;
				break;
			}
			if (!found) return false;
			if (last) {
				out = *found;
				return !out.folder;
			}
			parent = found->id;
		}
		return false;
	}

	bool readResourceFork(ImageReader &image, const CatalogEntry &entry, Bytes &out) const {
		return readFork(image, entry.resourceSize, entry.resourceExtents, entry.id, 0xFF, out);
	}

private:
	bool loadHfs(ImageReader &image, const Bytes &mdb) {
		m_blockSize = be32(mdb.data() + 20);
		uint16_t blockStartSectors = be16(mdb.data() + 28);
		if (m_blockSize < 512 || (m_blockSize % 512) != 0) return false;
		m_blockStart = uint64_t(blockStartSectors) * 512;

		Bytes extentsTree;
		uint32_t extentsSize = be32(mdb.data() + 130);
		auto extentsFirst = extents16(mdb.data() + 134, 3, 12);
		if (!readFork(image, extentsSize, extentsFirst, 0, 0, extentsTree)) return false;
		parseOverflowHfs(extentsTree);

		Bytes catalogTree;
		uint32_t catalogSize = be32(mdb.data() + 146);
		auto catalogFirst = extents16(mdb.data() + 150, 3, 12);
		if (!readFork(image, catalogSize, catalogFirst, 4, 0, catalogTree)) return false;
		parseCatalogHfs(catalogTree);
		return true;
	}

	bool loadHfsPlus(ImageReader &image, const Bytes &header) {
		if (header.size() < 512) return false;
		m_blockSize = be32(header.data() + 40);
		if (m_blockSize < 512 || (m_blockSize % 512) != 0) return false;
		m_blockStart = 0;

		const uint8_t *catalogDesc = header.data() + 272;
		const uint8_t *extentsDesc = header.data() + 192;

		Bytes extentsTree;
		uint64_t extentsSize = be64(extentsDesc);
		auto extentsFirst = extents32(extentsDesc + 16, 8, 64);
		if (!readFork(image, extentsSize, extentsFirst, 0, 0, extentsTree)) return false;
		parseOverflowHfsPlus(extentsTree);

		Bytes catalogTree;
		uint64_t catalogSize = be64(catalogDesc);
		auto catalogFirst = extents32(catalogDesc + 16, 8, 64);
		if (!readFork(image, catalogSize, catalogFirst, 4, 0, catalogTree)) return false;
		parseCatalogHfsPlus(catalogTree);
		return true;
	}

	bool readFork(ImageReader &image, uint64_t size, const std::vector<Extent> &first,
			uint32_t id, uint8_t forkType, Bytes &out) const {
		out.clear();
		if (size == 0) return true;
		if (size > kMaxForkSize || m_blockSize == 0) return false;
		uint64_t remaining = size;
		auto append = [&](const std::vector<Extent> &list) {
			for (const Extent &extent : list) {
				if (!remaining) return;
				uint64_t bytes = uint64_t(extent.count) * m_blockSize;
				uint64_t take = std::min<uint64_t>(bytes, remaining);
				uint64_t offset = m_blockStart + uint64_t(extent.start) * m_blockSize;
				if (offset > image.size() || take > image.size() - offset) {
					remaining = UINT64_MAX;
					return;
				}
				if (!remaining) return;
				if (take > size_t(INT_MAX)) {
					remaining = UINT64_MAX;
					return;
				}
				uint8_t *dst = out.data() + (size - remaining);
				if (!image.readAt(offset, size_t(take), dst)) {
					remaining = UINT64_MAX;
					return;
				}
				remaining -= take;
			}
		};
		out.resize(size_t(size));
		append(first);
		if (remaining != 0 && remaining != UINT64_MAX) {
			auto it = m_overflow.lower_bound(std::make_tuple(forkType, id, uint32_t(0)));
			while (it != m_overflow.end() && std::get<0>(it->first) == forkType
					&& std::get<1>(it->first) == id) {
				append(it->second);
				if (remaining == 0 || remaining == UINT64_MAX) break;
				++it;
			}
		}
		if (remaining != 0) {
			out.clear();
			return false;
		}
		return true;
	}

	void parseOverflowHfs(const Bytes &tree) {
		forEachLeafRecord(tree, [&](const uint8_t *node, size_t nodeSize, size_t offset) {
			size_t keyLen = node[offset];
			if (keyLen < 7 || offset + 1 + keyLen > nodeSize) return;
			uint8_t forkType = node[offset + 1];
			uint32_t id = be32(node + offset + 2);
			uint32_t startBlock = be16(node + offset + 6);
			size_t record = offset + 1 + keyLen;
			if (record & 1) record++;
			if (record + 12 > nodeSize) return;
			m_overflow[std::make_tuple(forkType, id, startBlock)] =
				extents16(node + record, 3, 12);
		});
	}

	void parseCatalogHfs(const Bytes &tree) {
		forEachLeafRecord(tree, [&](const uint8_t *node, size_t nodeSize, size_t offset) {
			size_t keyLen = node[offset];
			if (keyLen < 7 || offset + 1 + keyLen > nodeSize) return;
			uint32_t parent = be32(node + offset + 2);
			size_t nameLen = node[offset + 6];
			if (nameLen > 31 || offset + 7 + nameLen > nodeSize) return;
			std::string raw(reinterpret_cast<const char *>(node + offset + 7), nameLen);
			std::string name = macRomanToUtf8(raw);
			size_t record = offset + 1 + keyLen;
			if (record & 1) record++;
			if (record + 2 > nodeSize) return;
			uint16_t kind = be16(node + record);
			if (kind == 0x0100 && record + 10 <= nodeSize) {
				CatalogEntry entry;
				entry.folder = true;
				entry.parent = parent;
				entry.name = std::move(name);
				entry.id = be32(node + record + 6);
				m_children[parent].push_back(std::move(entry));
			} else if (kind == 0x0200 && record + 98 <= nodeSize) {
				CatalogEntry entry;
				entry.parent = parent;
				entry.name = std::move(name);
				entry.id = be32(node + record + 20);
				entry.fileType = be32(node + record + 4);
				entry.creator = be32(node + record + 8);
				entry.resourceSize = be32(node + record + 36);
				entry.resourceExtents = extents16(node + record + 86, 3, 12);
				m_children[parent].push_back(std::move(entry));
			}
		});
	}

	void parseOverflowHfsPlus(const Bytes &tree) {
		forEachLeafRecord(tree, [&](const uint8_t *node, size_t nodeSize, size_t offset) {
			if (offset + 16 > nodeSize) return;
			size_t keyLen = be16(node + offset);
			if (keyLen < 10 || offset + 2 + keyLen > nodeSize) return;
			uint8_t forkType = node[offset + 2];
			uint32_t id = be32(node + offset + 4);
			uint32_t startBlock = be32(node + offset + 8);
			size_t record = offset + 2 + keyLen;
			if (record & 1) record++;
			if (record + 64 > nodeSize) return;
			m_overflow[std::make_tuple(forkType, id, startBlock)] =
				extents32(node + record, 8, 64);
		});
	}

	void parseCatalogHfsPlus(const Bytes &tree) {
		forEachLeafRecord(tree, [&](const uint8_t *node, size_t nodeSize, size_t offset) {
			if (offset + 8 > nodeSize) return;
			size_t keyLen = be16(node + offset);
			uint32_t parent = be32(node + offset + 2);
			size_t nameLen = be16(node + offset + 6);
			if (nameLen > 255 || offset + 8 + nameLen * 2 > nodeSize) return;
			std::string name = utf16beToUtf8(node + offset + 8, nameLen);
			size_t record = offset + 2 + keyLen;
			if (record & 1) record++;
			if (record + 2 > nodeSize) return;
			uint16_t kind = be16(node + record);
			if (kind == 0x0001 && record + 12 <= nodeSize) {
				CatalogEntry entry;
				entry.folder = true;
				entry.parent = parent;
				entry.name = std::move(name);
				entry.id = be32(node + record + 8);
				m_children[parent].push_back(std::move(entry));
			} else if (kind == 0x0002 && record + 248 <= nodeSize) {
				CatalogEntry entry;
				entry.parent = parent;
				entry.name = std::move(name);
				entry.id = be32(node + record + 8);
				entry.resourceSize = be64(node + record + 168);
				entry.resourceExtents = extents32(node + record + 184, 8, 64);
				m_children[parent].push_back(std::move(entry));
			}
		});
	}

	uint32_t m_blockSize = 0;
	uint64_t m_blockStart = 0;
	OverflowMap m_overflow;
	std::map<uint32_t, std::vector<CatalogEntry>> m_children;
};

struct MountedVolume {
	std::string mountPoint;
	std::vector<std::string> mountRoot;
	std::string majorMinor;
	std::string fstype;
	std::string imagePath;
	uint64_t baseOffset = 0;
};

bool parseProcMountInfo(const std::string &hostPath, MountedVolume &out) {
	std::ifstream in("/proc/self/mountinfo");
	if (!in) return false;
	std::string line;
	bool have = false;
	size_t bestLength = 0;
	while (std::getline(in, line)) {
		std::vector<std::string> fields;
		std::istringstream tokens(line);
		std::string field;
		while (tokens >> field) fields.push_back(field);
		size_t sep = 0;
		while (sep < fields.size() && fields[sep] != "-") sep++;
		if (sep == fields.size() || sep < 5 || fields.size() <= sep + 2) continue;
		const std::string &fstype = fields[sep + 1];
		if (fstype != "hfs" && fstype != "hfsplus") continue;
		std::string mountPoint = unescapeMount(fields[4]);
		char mountResolved[PATH_MAX];
		if (realpath(mountPoint.c_str(), mountResolved)) {
			mountPoint = mountResolved;
		}
		bool under = false;
		if (mountPoint == "/") {
			under = !hostPath.empty() && hostPath[0] == '/';
		} else if (hostPath == mountPoint) {
			under = true;
		} else if (hostPath.size() > mountPoint.size()
				&& hostPath.compare(0, mountPoint.size(), mountPoint) == 0
				&& hostPath[mountPoint.size()] == '/') {
			under = true;
		}
		if (!under || (have && mountPoint.size() <= bestLength)) continue;
		bestLength = mountPoint.size();
		have = true;
		out.mountPoint = mountPoint;
		out.mountRoot = splitPath(unescapeMount(fields[3]));
		out.majorMinor = fields[2];
		out.fstype = fstype;
	}
	return have;
}

bool determineBackingImage(MountedVolume &volume) {
	char resolved[PATH_MAX];
	std::string sys = "/sys/dev/block/" + volume.majorMinor;
	if (!realpath(sys.c_str(), resolved)) return false;
	std::string block(resolved);
	std::string loopDir;
	std::string current = block;
	while (!current.empty()) {
		if (access((current + "/loop/backing_file").c_str(), R_OK) == 0) {
			loopDir = current;
			break;
		}
		size_t slash = current.rfind('/');
		if (slash == std::string::npos || slash == 0) break;
		current = current.substr(0, slash);
	}
	if (loopDir.empty()) return false;
	std::string backing;
	if (!readSmallFile(loopDir + "/loop/backing_file", backing)) return false;
	backing = trimLine(backing);
	if (backing.empty()) return false;
	if (backing[0] != '/') backing = "/" + backing;
	struct stat st;
	if (stat(backing.c_str(), &st) != 0 || !S_ISREG(st.st_mode)) return false;
	volume.imagePath = backing;

	uint64_t loopOffset = 0;
	std::string text;
	if (readSmallFile(loopDir + "/loop/offset", text)) {
		std::istringstream parse(trimLine(text));
		parse >> loopOffset;
	}
	uint64_t partitionSectors = 0;
	if (readSmallFile(block + "/start", text)) {
		std::istringstream parse(trimLine(text));
		parse >> partitionSectors;
	}
	uint64_t offset = loopOffset;
	if (partitionSectors > (UINT64_MAX - offset) / 512) return false;
	offset += partitionSectors * 512;
	if (offset >= uint64_t(st.st_size)) return false;
	volume.baseOffset = offset;

	/* Check the filesystem signature before accepting the fallback. */
	ImageReader image;
	if (!image.open(volume.imagePath, volume.baseOffset)) return false;
	Bytes signature;
	if (!image.readBytes(1024, 2, signature) || signature.size() != 2) return false;
	if (volume.fstype == "hfs") return signature[0] == 'B' && signature[1] == 'D';
	return signature[0] == 'H' && (signature[1] == '+' || signature[1] == 'X');
}

} // namespace

bool mountedHfsResourceFork(const std::string &hostPath, Bytes &fork, uint32_t &type,
		uint32_t &creator, std::string &source) {
	char resolved[PATH_MAX];
	std::string path = hostPath;
	if (realpath(hostPath.c_str(), resolved)) path = resolved;

	MountedVolume volume;
	if (!parseProcMountInfo(path, volume)) return false;
	if (!determineBackingImage(volume)) return false;

	std::vector<std::string> components = volume.mountRoot;
	if (path.size() > volume.mountPoint.size()) {
		std::string relative = path.substr(volume.mountPoint.size());
		if (!relative.empty() && relative[0] == '/') relative.erase(0, 1);
		for (std::string &part : splitPath(relative)) components.push_back(std::move(part));
	}

	ImageReader image;
	if (!image.open(volume.imagePath, volume.baseOffset)) return false;
	HfsCatalog catalog;
	if (!catalog.load(image)) return false;
	CatalogEntry entry;
	if (!catalog.findFile(components, entry)) return false;
	Bytes data;
	if (!catalog.readResourceFork(image, entry, data)) return false;
	fork = std::move(data);
	type = entry.fileType;
	creator = entry.creator;
	source = volume.imagePath;
	return true;
}

} // namespace zaccard
