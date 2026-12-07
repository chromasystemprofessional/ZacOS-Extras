#pragma once

/* The Resource Manager's file format (Inside Macintosh: More Macintosh
 * Toolbox, 1-121), read-only. Stacks keep their icons, sounds, cursors
 * and XCMDs here; ZacCard only ever reads data out of it. */

#include "bytes.h"

#include <string>
#include <vector>

namespace zaccard {

struct Resource {
	uint32_t type = 0;
	int16_t id = 0;
	std::string name; /* MacRoman */
	Bytes data;
};

class ResourceFork {
public:
	/* False for a damaged fork; whatever was readable is kept. */
	bool parse(const Bytes &fork, std::string &error);
	const Resource *find(uint32_t type, int id) const;
	const Resource *findNamed(uint32_t type, const std::string &name) const;
	const std::vector<Resource> &all() const { return m_resources; }
	int count(uint32_t type) const;
	/* Add or replace a resource; an empty name removes the name. */
	void set(uint32_t type, int id, const std::string &name, Bytes data);
	void remove(uint32_t type, int id);
	void removeAll(uint32_t type);
	/* A complete resource fork, for saving. */
	Bytes serialize(std::string &error) const;

private:
	std::vector<Resource> m_resources;
};

/* A 1-bit picture, one byte per pixel (1 = black). */
struct Bitmap {
	int width = 0;
	int height = 0;
	std::vector<uint8_t> pixels;
	uint8_t at(int x, int y) const { return pixels[size_t(y) * size_t(width) + size_t(x)]; }
};

/* An 'ICON' resource (32 x 32, 128 bytes), and the mask HyperCard used to
 * draw it: every pixel not reachable from the border through white ones. */
bool decodeIcon(const Bytes &data, Bitmap &image, Bitmap &mask);

} // namespace zaccard
