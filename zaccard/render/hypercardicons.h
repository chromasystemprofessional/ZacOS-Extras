#pragma once

/*
 * HyperCard 2.4.1's standard 32 x 32 icons. Apple's Home stack uses these
 * from HyperCard's application resources, so they are not in the stack's
 * own resource fork. The bitmaps come from the icon set in the
 * HyperCardPreview project (MIT), which is also the reference for Home.
 */
#include <cstdint>

namespace zaccard {

struct BuiltinIcon {
	int id;
	uint8_t image[128]; /* 32 rows, four bytes each, high bit first */
	uint8_t mask[128];
};

/* Null when the id isn't one of HyperCard's built-in icons. */
const BuiltinIcon *builtinIcon(int id);

} // namespace zaccard
