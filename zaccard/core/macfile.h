#pragma once

/*
 * Getting a stack's two forks off a non-Macintosh disk: a raw data fork
 * (with the resource fork beside it, wherever this system keeps it), or a
 * MacBinary or AppleSingle/AppleDouble file holding both.
 */

#include "bytes.h"

#include <map>
#include <string>

namespace zaccard {

/* Files bigger than this are refused before reading (HyperCard 2.4's own
 * limit was 512 MB, but real stacks are a few megabytes). */
constexpr size_t kMaxStackFileSize = 128u * 1024 * 1024;

struct MacFile {
	Bytes dataFork;
	Bytes resourceFork;
	uint32_t type = 0;    /* 'STAK' for a stack, when the container says */
	uint32_t creator = 0; /* 'WILD' for HyperCard */
	std::string container = "data fork"; /* how it was stored, for Stack Info */
	std::string resourceForkSource;      /* where the resource fork came from */
};

/* Unwrap MacBinary I/II/III or AppleSingle; anything else is taken as a
 * raw data fork. False (and `error`) only for a container that is damaged. */
bool unwrapMacFile(Bytes file, MacFile &out, std::string &error);

/* Parse an AppleDouble header file (the "._name" beside a file) for its
 * resource fork and Finder type. */
bool parseAppleDouble(const Bytes &file, MacFile &out);

/* Read `path` and unwrap it, then look for a separate resource fork:
 * path/..namedfork/rsrc (macOS), path/rsrc (Linux's hfs and hfsplus),
 * ._name (AppleDouble), .AppleDouble/name (Netatalk), .rsrc/name
 * (SheepShaver's shared folders), name.rsrc. */
bool loadMacFile(const std::string &path, MacFile &out, std::string &error);

bool readFileLimited(const std::string &path, size_t limit, Bytes &out, std::string &error);

/* Wrap two forks the way MacBinary and AppleSingle do, so a stack saved
 * from one of those containers keeps its shape. */
Bytes wrapMacBinary(const Bytes &dataFork, const Bytes &resourceFork, const std::string &name,
	uint32_t type = fourCC("STAK"), uint32_t creator = fourCC("WILD"));
Bytes wrapAppleSingle(const Bytes &dataFork, const Bytes &resourceFork,
	uint32_t type = fourCC("STAK"), uint32_t creator = fourCC("WILD"));

} // namespace zaccard
