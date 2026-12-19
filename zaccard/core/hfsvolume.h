#pragma once

/*
 * Resource forks from a Linux-mounted HFS/HFS+ volume.  The kernel's HFS
 * driver exposes only data forks, so a stack opened straight from a mounted
 * CD loses its STAK resources, XCMDs and PICTs.  The mounted volume's backing
 * loop image still has them; these helpers read that image read-only.
 */

#include "bytes.h"

#include <cstdint>
#include <string>

namespace zaccard {

/* Resolve `hostPath` on a mounted HFS/HFS+ volume (via /proc/self/mountinfo
 * and the loop device's backing image) and return the file's resource fork.
 * Returns false if the path is not on such a volume or the file is missing;
 * `fork` may be empty when the file has no resource fork. */
bool mountedHfsResourceFork(const std::string &hostPath, Bytes &fork, uint32_t &type,
		uint32_t &creator, std::string &source);

} // namespace zaccard
