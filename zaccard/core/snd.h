#pragma once

/* Decoding Macintosh 'snd ' resources into 8-bit unsigned mono samples. */

#include "bytes.h"

#include <cstdint>
#include <vector>

namespace zaccard {

struct DecodedSndResource {
	std::vector<uint8_t> samples; /* 8-bit unsigned mono, 0x80 is silence */
	uint32_t rateHz = 0;
};

/* Decode standard, extended, and MACE 3:1/6:1 compressed sampled sounds. */
bool decodeSndResource(const Bytes &data, DecodedSndResource &out);

} // namespace zaccard
