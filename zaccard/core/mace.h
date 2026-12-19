#pragma once

/* Macintosh Audio Compression and Expansion (MACE) 3:1 and 6:1. */

#include <cstddef>
#include <cstdint>
#include <vector>

namespace zaccard {

/* Expand `packetFrames` interleaved MACE packet frames into mono 8-bit
 * offset-binary PCM.  `size` is the number of compressed bytes available
 * from `data`; each packet frame has 1 byte per channel for 6:1 or 2 bytes
 * per channel for 3:1.  Output has packetFrames * 6 samples per channel,
 * averaged to mono for stereo input. */
bool decodeMace(bool sixToOne, const uint8_t *data, size_t size, int channels,
	size_t packetFrames, std::vector<uint8_t> &samples);

} // namespace zaccard
