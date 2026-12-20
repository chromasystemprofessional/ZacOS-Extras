#include "resources.h"

#include <algorithm>
#include <cctype>
#include <cstring>
#include <map>

namespace zaccard {

/* Generous: the Resource Manager itself capped a map at 2727 resources. */
constexpr size_t kMaxResources = 32768;

bool ResourceFork::parse(const Bytes &fork, std::string &error) {
	m_resources.clear();
	/* Some copies of classic resource forks have a four-byte "\x01src"
	 * marker inserted after every 64K of the original stream. Remove those
	 * markers so resource data crossing a 64K boundary stays intact. */
	Bytes cleaned;
	const Bytes *source = &fork;
	if (fork.size() > 0x10004 && std::memcmp(fork.data() + 0x10000, "\x01src", 4) == 0) {
		cleaned.reserve(fork.size());
		size_t at = 0, original = 0;
		while (at < fork.size()) {
			if (original > 0 && original % 0x10000 == 0 && at + 4 <= fork.size()
					&& std::memcmp(fork.data() + at, "\x01src", 4) == 0) {
				at += 4;
			}
			if (at >= fork.size()) break;
			cleaned.push_back(fork[at++]);
			original++;
		}
		source = &cleaned;
	}
	const Reader r(*source);
	if (r.size() < 16) {
		error = "The resource fork is too short.";
		return false;
	}
	const uint32_t dataOffset = r.u32(0), mapOffset = r.u32(4);
	const uint32_t declaredDataLength = r.u32(8);
	uint32_t declaredMapLength = r.u32(12);
	if (mapOffset <= r.size() && declaredMapLength > r.size() - mapOffset) {
		const uint32_t available = uint32_t(r.size() - mapOffset);
		if (available >= 30) declaredMapLength = available;
	}
	const auto mapPlausible = [&](size_t start, size_t length) {
		if (start < 28 || length < 30 || start > r.size() || length > r.size() - start) return false;
		const Reader m = r.sub(start, length);
		const uint16_t typeOffset = m.u16(24), nameOffset = m.u16(26);
		if (typeOffset < 28 || size_t(typeOffset) + 2 > length || size_t(nameOffset) > length) return false;
		const int types = (m.u16(typeOffset) + 1) & 0xFFFF;
		return types > 0 && types <= 4096;
	};
	uint32_t dataLength = declaredDataLength, mapStart = mapOffset, mapLength = declaredMapLength;
	if (mapOffset > r.size() || !r.has(dataOffset, declaredDataLength)
			|| !mapPlausible(mapOffset, declaredMapLength)) {
		/* Some older resource forks have their data area longer than the
		 * header claims (extra bytes before the map) and the map shifted
		 * forward; the map itself still starts with a copy of the header. */
		bool recovered = false;
		if (r.has(0, 16) && mapOffset <= r.size()) {
			const size_t limit = std::min<size_t>(r.size() - 28, size_t(mapOffset) + (1u << 20));
			for (size_t candidate = mapOffset; candidate <= limit; candidate++) {
				if (std::memcmp(r.data() + candidate, r.data(), 16) != 0) continue;
				const size_t candidateLength = r.size() - candidate;
				if (!mapPlausible(candidate, candidateLength)) continue;
				mapStart = uint32_t(candidate);
				mapLength = uint32_t(candidateLength);
				if (candidate > dataOffset) dataLength = uint32_t(candidate - dataOffset);
				recovered = true;
				break;
			}
		}
		if (!recovered) {
			error = "The resource fork header is damaged.";
			return false;
		}
	}
	if (!r.has(dataOffset, dataLength)) {
		error = "The resource fork header is damaged.";
		return false;
	}
	const Reader data = r.sub(dataOffset, dataLength);
	const Reader map = r.sub(mapStart, mapLength);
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
			const uint32_t declaredOffset = typeList.u32(ref + 4) & 0xFFFFFF;
			if (nameOffset != 0xFFFF && map.has(size_t(nameListOffset) + nameOffset, 1)) {
				res.name = map.pString(size_t(nameListOffset) + nameOffset);
			}
			/* A few old forks have an extra few data bytes inserted between
			 * resources without updating every reference offset, so try a
			 * small window around the declared offset. */
			static const int shifts[] = { 0, 4, -4, 8, -8, 12, -12, 16, -16,
				20, -20, 24, -24, 32, -32, 48, -48, 60, -60 };
			bool found = false;
			uint32_t length = 0;
			size_t actualOffset = 0;
			for (int shift : shifts) {
				const long long candidate = (long long)declaredOffset + shift;
				if (candidate < 0 || !data.has(size_t(candidate), 4)) continue;
				const uint32_t candidateLength = data.u32(size_t(candidate));
				if (candidateLength > data.size() - size_t(candidate) - 4) continue;
				actualOffset = size_t(candidate);
				length = candidateLength;
				found = true;
				break;
			}
			if (!found) {
				continue; /* a damaged resource: skip it, keep the rest */
			}
			res.data = data.bytes(actualOffset + 4, length);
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

void ResourceFork::set(uint32_t type, int id, const std::string &name, Bytes data) {
	for (Resource &resource : m_resources) {
		if (resource.type == type && resource.id == id) {
			resource.name = name;
			resource.data = std::move(data);
			return;
		}
	}
	m_resources.push_back(Resource{ type, int16_t(id), name, std::move(data) });
}

void ResourceFork::remove(uint32_t type, int id) {
	m_resources.erase(std::remove_if(m_resources.begin(), m_resources.end(),
		[type, id](const Resource &resource) { return resource.type == type && resource.id == id; }),
		m_resources.end());
}

void ResourceFork::removeAll(uint32_t type) {
	m_resources.erase(std::remove_if(m_resources.begin(), m_resources.end(),
		[type](const Resource &resource) { return resource.type == type; }), m_resources.end());
}

namespace {

void put16(Bytes &out, uint32_t value) {
	out.push_back(uint8_t(value >> 8));
	out.push_back(uint8_t(value));
}

void put32(Bytes &out, uint32_t value) {
	out.push_back(uint8_t(value >> 24));
	out.push_back(uint8_t(value >> 16));
	out.push_back(uint8_t(value >> 8));
	out.push_back(uint8_t(value));
}

void put24(Bytes &out, uint32_t value) {
	out.push_back(uint8_t(value >> 16));
	out.push_back(uint8_t(value >> 8));
	out.push_back(uint8_t(value));
}

} // namespace

Bytes ResourceFork::serialize(std::string &error) const {
	error.clear();
	std::map<uint32_t, std::vector<const Resource *>> byType;
	for (const Resource &resource : m_resources) byType[resource.type].push_back(&resource);
	if (byType.size() > 0xFFFF) {
		error = "Too many resource types.";
		return {};
	}

	Bytes data;
	std::map<const Resource *, uint32_t> dataOffsets;
	for (const auto &[type, list] : byType) {
		for (const Resource *resource : list) {
			if (data.size() > 0xFFFFFF) {
				error = "The resource data is too large for one fork.";
				return {};
			}
			dataOffsets[resource] = uint32_t(data.size());
			put32(data, uint32_t(resource->data.size()));
			data.insert(data.end(), resource->data.begin(), resource->data.end());
			while (data.size() % 4) data.push_back(0);
		}
	}

	Bytes names;
	std::map<const Resource *, uint16_t> nameOffsets;
	for (const auto &[type, list] : byType) {
		for (const Resource *resource : list) {
			if (resource->name.empty()) continue;
			if (names.size() > 0xFFFF) {
				error = "The resource names are too large.";
				return {};
			}
			nameOffsets[resource] = uint16_t(names.size());
			names.push_back(uint8_t(std::min<size_t>(resource->name.size(), 255)));
			names.insert(names.end(), resource->name.begin(),
				resource->name.begin() + std::min<size_t>(resource->name.size(), 255));
		}
	}

	Bytes refs;
	std::map<uint32_t, uint16_t> refOffsets;
	const size_t refBase = 2 + byType.size() * 8;
	for (const auto &[type, list] : byType) {
		if (refBase + refs.size() > 0xFFFF) {
			error = "The resource references are too large.";
			return {};
		}
		refOffsets[type] = uint16_t(refBase + refs.size());
		for (const Resource *resource : list) {
			put16(refs, uint32_t(uint16_t(resource->id)));
			const auto name = nameOffsets.find(resource);
			put16(refs, name == nameOffsets.end() ? 0xFFFF : name->second);
			refs.push_back(0); /* attributes */
			put24(refs, dataOffsets[resource]);
			put32(refs, 0); /* handle */
		}
	}

	Bytes typeList;
	put16(typeList, uint32_t(byType.size() - 1));
	for (const auto &[type, list] : byType) {
		put32(typeList, type);
		put16(typeList, uint32_t(list.size() - 1));
		put16(typeList, refOffsets[type]);
	}

	const uint32_t typeListOffset = 28;
	const uint32_t refsOffset = typeListOffset + uint32_t(typeList.size());
	const uint32_t namesOffset = refsOffset + uint32_t(refs.size());
	Bytes map;
	map.resize(16, 0);      /* reserved for the Resource Manager */
	put32(map, 0);          /* next resource map */
	put16(map, 0);          /* file reference */
	put16(map, 0);          /* attributes */
	put16(map, typeListOffset);
	put16(map, namesOffset);
	map.insert(map.end(), typeList.begin(), typeList.end());
	map.insert(map.end(), refs.begin(), refs.end());
	map.insert(map.end(), names.begin(), names.end());
	while (map.size() % 4) map.push_back(0);

	Bytes out;
	put32(out, 0x100);
	put32(out, uint32_t(0x100 + data.size()));
	put32(out, uint32_t(data.size()));
	put32(out, uint32_t(map.size()));
	out.resize(0x100, 0);
	out.insert(out.end(), data.begin(), data.end());
	out.insert(out.end(), map.begin(), map.end());
	return out;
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
