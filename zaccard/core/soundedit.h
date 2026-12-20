#pragma once

/* Farallon SoundEdit's proprietary 4:1 and 8:1 `snd ` compression (IDs 512
 * and 513), decoded into 8-bit unsigned mono samples like the other codecs. */

#include <cstddef>
#include <cstdint>
#include <vector>

namespace zaccard {

bool decodeSoundEdit(const uint8_t *data, size_t length, int compressionId,
	std::vector<uint8_t> &samples);

} // namespace zaccard
