#pragma once

/*
 * The XCMD/XFCN resources a stack carries.
 *
 * HyperCard stacks are not self-contained interpreters: the interesting
 * ones call external commands and functions (XCMD and XFCN resources) written
 * in 68k code.  ZacCard must never execute those resources in-process, but it
 * does need to find and describe them.  This is the small, Qt-free inventory
 * the HyperTalk dispatch hook and the census tool share.
 *
 * Execution belongs in a separate host (see docs/xcmd-host.md).  Nothing here
 * loads code or calls anything.
 */

#include "resources.h"
#include "stack.h"

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace zaccard {

struct ExternalResource {
	uint32_t type = 0; /* 'XCMD' or 'XFCN' */
	int16_t id = 0;
	std::string name; /* MacRoman, as the resource map stores it */
	size_t codeSize = 0;

	bool isFunction() const { return type == fourCC("XFCN"); }
};

/* Every XCMD and XFCN in the stack, sorted by name (case-insensitive), with
 * unnamed resources last, then by type and ID.  This is stable enough for a
 * UI and for diffing census output. */
std::vector<ExternalResource> externalResources(const Stack &stack);

/* Find an external by its HyperTalk name.  Resource names are matched the
 * way the Resource Manager did: case-insensitively.  `function` selects
 * XFCN rather than XCMD, because a stack may carry both with the same name. */
const Resource *findExternal(const Stack &stack, const std::string &name, bool function);

/* Find an external by resource ID; the caller supplies whether it is an
 * XCMD or XFCN. */
const Resource *findExternal(const Stack &stack, int16_t id, bool function);

/* "XCMD" or "XFCN" for display. */
std::string externalKind(const ExternalResource &external);

} // namespace zaccard
