#include "resources.h"

#include <algorithm>
#include <cctype>

namespace zaccard {

/* Generous: the Resource Manager itself capped a map at 2727 resources. */
constexpr size_t kMaxResources = 32768;

bool ResourceFork::parse(const Bytes &fork, std::string &error) {
	m_resources.clear();
	const Reader r(fork);
	if (r.size() < 16) {
		error = "The resource fork is too short.";
		return false;
	}
	const uint32_t dataOffset = r.u32(0), mapOffset = r.u32(4);
	const uint32_t dataLength = r.u32(8), mapLength = r.u32(12);
	if (!r.has(dataOffset, dataLength) || !r.has(mapOffset, mapLength) || mapLength < 30) {
		error = "The resource fork header is damaged.";
		return false;
	}
	const Reader data = r.sub(dataOffset, dataLength);
	const Reader map = r.sub(mapOffset, mapLength);
	const uint16_t typeListOffset = map.u16(24), nameListOffset = map.u16(26);
	if (!map.has(typeListOffset, 2)) {
		error = "The resource map is damaged.";
		return false;
	}
	const Reader typeList = map.sub(typeListOffset, map.size() - typeListOffset);
	const int typeCount = (typeList.u16(0) + 1) & 0xFFFF;
	for (int t = 0; t < typeCount; t++) {
		const size_t entry = 2 + size_t(t) * 8;
		if (!typeList.has(entry, 8)) {
			error = "The resource type list is truncated.";
			return false;
		}
		const uint32_t type = typeList.u32(entry);
		const int count = (typeList.u16(entry + 4) + 1) & 0xFFFF;
		const uint16_t refOffset = typeList.u16(entry + 6);
		for (int i = 0; i < count; i++) {
			const size_t ref = refOffset + size_t(i) * 12;
			if (!typeList.has(ref, 12) || m_resources.size() >= kMaxResources) {
				error = "The resource reference list is damaged.";
				return false;
			}
			Resource res;
			res.type = type;
			res.id = typeList.s16(ref);
			const uint16_t nameOffset = typeList.u16(ref + 2);
			const uint32_t offset = typeList.u32(ref + 4) & 0xFFFFFF;
			if (nameOffset != 0xFFFF && map.has(size_t(nameListOffset) + nameOffset, 1)) {
				res.name = map.pString(size_t(nameListOffset) + nameOffset);
			}
			const uint32_t length = data.u32(offset);
			if (!data.has(size_t(offset) + 4, length)) {
				continue; /* a damaged resource: skip it, keep the rest */
			}
			res.data = data.bytes(size_t(offset) + 4, length);
			m_resources.push_back(std::move(res));
		}
	}
	return true;
}

const Resource *ResourceFork::find(uint32_t type, int id) const {
	for (const Resource &res : m_resources) {
		if (res.type == type && res.id == id) {
			return &res;
		}
	}
	return nullptr;
}

static bool equalNoCase(const std::string &a, const std::string &b) {
	return a.size() == b.size() && std::equal(a.begin(), a.end(), b.begin(), [](char x, char y) {
		return std::tolower(uint8_t(x)) == std::tolower(uint8_t(y));
	});
}

const Resource *ResourceFork::findNamed(uint32_t type, const std::string &name) const {
	for (const Resource &res : m_resources) {
		if (res.type == type && equalNoCase(res.name, name)) {
			return &res;
		}
	}
	return nullptr;
}

int ResourceFork::count(uint32_t type) const {
	return int(std::count_if(m_resources.begin(), m_resources.end(),
		[type](const Resource &r) { return r.type == type; }));
}

bool decodeIcon(const Bytes &data, Bitmap &image, Bitmap &mask) {
	if (data.size() < 128) {
		return false;
	}
	image.width = image.height = mask.width = mask.height = 32;
	image.pixels.assign(32 * 32, 0);
	for (int y = 0; y < 32; y++) {
		for (int x = 0; x < 32; x++) {
			image.pixels[size_t(y * 32 + x)] = (data[size_t(y * 4 + x / 8)] >> (7 - x % 8)) & 1;
		}
	}
	/* Flood the white pixels from the border; the rest is the icon. */
	std::vector<uint8_t> outside(32 * 32, 0);
	std::vector<int> todo;
	auto push = [&](int x, int y) {
		const int i = y * 32 + x;
		if (!outside[size_t(i)] && !image.pixels[size_t(i)]) {
			outside[size_t(i)] = 1;
			todo.push_back(i);
		}
	};
	for (int i = 0; i < 32; i++) {
		push(i, 0);
		push(i, 31);
		push(0, i);
		push(31, i);
	}
	while (!todo.empty()) {
		const int i = todo.back();
		todo.pop_back();
		const int x = i % 32, y = i / 32;
		if (x > 0) push(x - 1, y);
		if (x < 31) push(x + 1, y);
		if (y > 0) push(x, y - 1);
		if (y < 31) push(x, y + 1);
	}
	mask.pixels.resize(32 * 32);
	for (size_t i = 0; i < mask.pixels.size(); i++) {
		mask.pixels[i] = outside[i] ? 0 : 1;
	}
	return true;
}

} // namespace zaccard
