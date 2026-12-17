/* XCMD/XFCN inventory: finding, naming and ordering the externals in a stack's
 * resource fork.  This is the data the HyperTalk dispatch hook and the census
 * tool use; execution is deliberately out of scope. */

#include "xcmd.h"

#include <cstdio>

using namespace zaccard;

static int failures = 0;
#define CHECK(cond) \
	do { \
		if (!(cond)) { \
			fprintf(stderr, "%s:%d: CHECK(%s) failed\n", __FILE__, __LINE__, #cond); \
			failures++; \
		} \
	} while (0)

static ResourceFork forkWith(const std::vector<Resource> &resources) {
	ResourceFork fork;
	for (const Resource &resource : resources) {
		fork.set(resource.type, resource.id, resource.name, resource.data);
	}
	return fork;
}

int main() {
	Stack stack;
	stack.resources = forkWith({
		{ fourCC("XCMD"), 128, "ColorizeHC", Bytes(11702, 0x11) },
		{ fourCC("XFCN"), 5000, "TextWindow", Bytes(11030, 0x22) },
		{ fourCC("PICT"), 128, "PrevButton", Bytes(2420, 0x33) },
		{ fourCC("XCMD"), 2000, "DrawPictRes", Bytes(342, 0x44) },
		{ fourCC("XFCN"), 13030, "movieInfo", Bytes(4096, 0x55) },
		{ fourCC("XCMD"), 256, "movie", Bytes(21296, 0x66) },
	});

	const auto externals = externalResources(stack);
	CHECK(externals.size() == 5);
	if (externals.size() == 5) {
		/* Case-insensitive by name; the XFCN sorts before an XCMD of the
		 * same name. */
		CHECK(externals[0].name == "ColorizeHC");
		CHECK(externals[1].name == "DrawPictRes");
		CHECK(externals[2].name == "movie");
		CHECK(externals[2].type == fourCC("XCMD"));
		CHECK(externals[2].codeSize == 21296);
		CHECK(externals[3].name == "movieInfo");
		CHECK(externals[3].isFunction());
		CHECK(externals[4].name == "TextWindow");
		CHECK(externalKind(externals[3]) == "XFCN");
	}

	const Resource *colorize = findExternal(stack, "colorizeHC", false);
	CHECK(colorize != nullptr && colorize->id == 128);
	CHECK(findExternal(stack, "COLORIZEHC", false) == colorize);
	CHECK(findExternal(stack, "ColorizeHC", true) == nullptr);
	CHECK(findExternal(stack, "TextWindow", true) != nullptr);
	CHECK(findExternal(stack, "TextWindow", false) == nullptr);
	CHECK(findExternal(stack, int16_t(2000), false) != nullptr);
	CHECK(findExternal(stack, int16_t(2000), true) == nullptr);
	CHECK(findExternal(stack, "", false) == nullptr);

	Stack empty;
	CHECK(externalResources(empty).empty());

	if (failures) {
		fprintf(stderr, "%d failure(s)\n", failures);
		return 1;
	}
	printf("xcmd: all tests passed\n");
	return 0;
}
