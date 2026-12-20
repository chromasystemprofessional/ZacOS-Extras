#include "soundedit.h"

#include <algorithm>
#include <cstdint>
#include <vector>

namespace zaccard {

/*
 * Farallon SoundEdit's proprietary 4:1 and 8:1 compression (the compression
 * IDs 512 and 513 used by HyperCard's FPlay/HyperSound driver).  The 4:1
 * decoder follows the driver's 16-entry state-table nibble expander; the 8:1
 * stream is a one-bit CVSD code with a 16-bit word bit order.  The lookup
 * table is the driver's table at SDData offset 0x660.
 */
static const int16_t kSoundEditTable[1024] = {
	8, -4, 25, -8, 42, -12, 60, -16,
	81, 108, 104, 232, 134, 356, 198, 480,
	-8, -36, -25, -40, -42, -44, -60, -48,
	-81, 76, -104, 200, -134, 324, -198, 448,
	9, -68, 28, -72, 47, -76, 68, -80,
	90, 108, 117, 232, 151, 356, 223, 480,
	-9, -100, -28, -104, -47, -108, -68, -112,
	-90, 76, -117, 200, -151, 324, -223, 448,
	10, -68, 31, -72, 53, -76, 76, -80,
	102, 108, 131, 232, 169, 356, 250, 480,
	-10, -100, -31, -104, -53, -108, -76, -112,
	-102, 76, -131, 200, -169, 324, -250, 448,
	12, -68, 35, -72, 59, -76, 85, -80,
	114, 108, 147, 232, 190, 356, 280, 480,
	-12, -100, -35, -104, -59, -108, -85, -112,
	-114, 76, -147, 200, -190, 324, -280, 448,
	13, -68, 39, -72, 66, -76, 96, -80,
	128, 108, 165, 232, 213, 356, 314, 480,
	-13, -100, -39, -104, -66, -108, -96, -112,
	-128, 76, -165, 200, -213, 324, -314, 448,
	15, -132, 44, -136, 75, -140, 107, -144,
	143, 44, 185, 168, 239, 292, 353, 416,
	-15, -164, -44, -168, -75, -172, -107, -176,
	-143, 12, -185, 136, -239, 260, -353, 384,
	16, -132, 49, -136, 84, -140, 120, -144,
	161, 44, 208, 168, 268, 292, 396, 416,
	-16, -164, -49, -168, -84, -172, -120, -176,
	-161, 12, -208, 136, -268, 260, -396, 384,
	18, -132, 56, -136, 94, -140, 135, -144,
	181, 44, 233, 168, 301, 292, 444, 416,
	-18, -164, -56, -168, -94, -172, -135, -176,
	-181, 12, -233, 136, -301, 260, -444, 384,
	20, -132, 62, -136, 105, -140, 152, -144,
	203, 44, 261, 168, 338, 292, 498, 416,
	-20, -164, -62, -168, -105, -172, -152, -176,
	-203, 12, -261, 136, -338, 260, -498, 384,
	23, -132, 70, -136, 118, -140, 170, -144,
	227, 44, 293, 168, 379, 292, 559, 416,
	-23, -164, -70, -168, -118, -172, -170, -176,
	-227, 12, -293, 136, -379, 260, -559, 384,
	26, -132, 78, -136, 133, -140, 191, -144,
	255, 44, 329, 168, 425, 292, 627, 416,
	-26, -164, -78, -168, -133, -172, -191, -176,
	-255, 12, -329, 136, -425, 260, -627, 384,
	29, -132, 88, -136, 149, -140, 214, -144,
	286, 44, 369, 168, 477, 292, 704, 416,
	-29, -164, -88, -168, -149, -172, -214, -176,
	-286, 12, -369, 136, -477, 260, -704, 384,
	32, -132, 99, -136, 167, -140, 240, -144,
	321, 44, 414, 168, 535, 292, 790, 416,
	-32, -164, -99, -168, -167, -172, -240, -176,
	-321, 12, -414, 136, -535, 260, -790, 384,
	36, -132, 111, -136, 187, -140, 269, -144,
	360, 44, 465, 168, 600, 292, 886, 416,
	-36, -164, -111, -168, -187, -172, -269, -176,
	-360, 12, -465, 136, -600, 260, -886, 384,
	41, -132, 124, -136, 210, -140, 302, -144,
	404, 44, 521, 168, 674, 292, 994, 416,
	-41, -164, -124, -168, -210, -172, -302, -176,
	-404, 12, -521, 136, -674, 260, -994, 384,
	46, -196, 139, -200, 236, -204, 339, -208,
	453, -20, 585, 104, 756, 228, 1116, 352,
	-46, -228, -139, -232, -236, -236, -339, -240,
	-453, -52, -585, 72, -756, 196, -1116, 320,
	51, -196, 156, -200, 264, -204, 381, -208,
	509, -20, 656, 104, 848, 228, 1252, 352,
	-51, -228, -156, -232, -264, -236, -381, -240,
	-509, -52, -656, 72, -848, 196, -1252, 320,
	58, -196, 176, -200, 297, -204, 427, -208,
	571, -20, 736, 104, 951, 228, 1405, 352,
	-58, -228, -176, -232, -297, -236, -427, -240,
	-571, -52, -736, 72, -951, 196, -1405, 320,
	65, -196, 197, -200, 333, -204, 479, -208,
	641, -20, 826, 104, 1068, 228, 1576, 352,
	-65, -228, -197, -232, -333, -236, -479, -240,
	-641, -52, -826, 72, -1068, 196, -1576, 320,
	73, -196, 221, -200, 374, -204, 538, -208,
	719, -20, 927, 104, 1198, 228, 1768, 352,
	-73, -228, -221, -232, -374, -236, -538, -240,
	-719, -52, -927, 72, -1198, 196, -1768, 320,
	82, -196, 248, -200, 419, -204, 603, -208,
	806, -20, 1040, 104, 1344, 228, 1984, 352,
	-82, -228, -248, -232, -419, -236, -603, -240,
	-806, -52, -1040, 72, -1344, 196, -1984, 320,
	92, -196, 278, -200, 470, -204, 677, -208,
	905, -20, 1167, 104, 1508, 228, 2226, 352,
	-92, -228, -278, -232, -470, -236, -677, -240,
	-905, -52, -1167, 72, -1508, 196, -2226, 320,
	103, -196, 312, -200, 528, -204, 759, -208,
	1015, -20, 1309, 104, 1692, 228, 2498, 352,
	-103, -228, -312, -232, -528, -236, -759, -240,
	-1015, -52, -1309, 72, -1692, 196, -2498, 320,
	115, -196, 350, -200, 592, -204, 852, -208,
	1139, -20, 1469, 104, 1898, 228, 2802, 352,
	-115, -228, -350, -232, -592, -236, -852, -240,
	-1139, -52, -1469, 72, -1898, 196, -2802, 320,
	129, -196, 393, -200, 664, -204, 956, -208,
	1278, -20, 1648, 104, 2130, 228, 3144, 352,
	-129, -228, -393, -232, -664, -236, -956, -240,
	-1278, -52, -1648, 72, -2130, 196, -3144, 320,
	145, -260, 441, -264, 745, -268, 1073, -272,
	1434, -84, 1849, 40, 2390, 164, 3528, 288,
	-145, -292, -441, -296, -745, -300, -1073, -304,
	-1434, -116, -1849, 8, -2390, 132, -3528, 256,
	163, -260, 495, -264, 836, -268, 1204, -272,
	1609, -84, 2075, 40, 2682, 164, 3959, 288,
	-163, -292, -495, -296, -836, -300, -1204, -304,
	-1609, -116, -2075, 8, -2682, 132, -3959, 256,
	183, -260, 555, -264, 938, -268, 1350, -272,
	1805, -84, 2328, 40, 3009, 164, 4442, 224,
	-183, -292, -555, -296, -938, -300, -1350, -304,
	-1805, -116, -2328, 8, -3009, 132, -4442, 192,
	205, -260, 623, -264, 1053, -268, 1515, -272,
	2026, -84, 2612, 40, 3376, 164, 4984, 160,
	-205, -292, -623, -296, -1053, -300, -1515, -304,
	-2026, -116, -2612, 8, -3376, 132, -4984, 128,
	230, -260, 699, -264, 1181, -268, 1700, -272,
	2273, -84, 2931, 40, 3788, 100, 5592, 96,
	-230, -292, -699, -296, -1181, -300, -1700, -304,
	-2273, -116, -2931, 8, -3788, 68, -5592, 64,
	258, -260, 784, -264, 1326, -268, 1907, -272,
	2550, -84, 3289, 40, 4250, 36, 6274, 32,
	-258, -292, -784, -296, -1326, -300, -1907, -304,
	-2550, -116, -3289, 8, -4250, 4, -6274, 0,
	290, -260, 880, -264, 1487, -268, 2140, -272,
	2861, -84, 3690, -24, 4769, -28, 7040, -32,
	-290, -292, -880, -296, -1487, -300, -2140, -304,
	-2861, -116, -3690, -56, -4769, -60, -7040, -64,
};

static inline int16_t wrap16(int32_t value) {
	return int16_t(value);
}

static inline uint8_t clampShift6(int16_t value) {
	const int v = int(value) >> 6;
	if (v < 0) return 0;
	if (v > 255) return 255;
	return uint8_t(v);
}

static bool decodeRatio4to1(const uint8_t *data, size_t length, std::vector<uint8_t> &out) {
	if (length == 0) return false;
	out.clear();
	out.reserve(length * 4);
	int pos = 0; /* byte offset into kSoundEditTable */
	uint16_t d1 = 0x80, d2 = 0x80, d3 = 0x80, d4 = 0x80;
	int16_t d5 = 0, d6 = 0;

	const auto lookup = [&](int entryOffset, int16_t &step) -> bool {
		const int at = pos + entryOffset;
		if (at < 0 || at + 4 > int(sizeof(kSoundEditTable))) return false;
		const int16_t delta = kSoundEditTable[at / 2];
		const int16_t offset = kSoundEditTable[at / 2 + 1];
		step = wrap16(int32_t(step) + int32_t(delta));
		pos = at + 4 + int(offset);
		return pos >= 0 && pos + 64 <= int(sizeof(kSoundEditTable));
	};

	for (size_t i = 0; i < length; i++) {
		const uint8_t byte = data[i];
		if ((i & 1) == 0) {
			/* Block A: high nibble updates the first predictor. */
			d5 = wrap16(-int32_t(d5) + int32_t(d6) * 2);
			d5 = wrap16(int32_t(d5) - (int32_t(d5) >> 3));
			if (!lookup(((byte >> 4) & 0x0F) * 4, d5)) return false;
			d3 = clampShift6(wrap16(int32_t(d5) + 0x2020));
			int mid = int(d2) * 3;
			d1 = uint16_t((int(d1) + mid + 2) >> 2);
			d4 = uint16_t((mid + int(d3) + 2) >> 2);
			out.push_back(uint8_t(d1));
			out.push_back(uint8_t(d4));

			/* Block B: low nibble updates the second predictor. */
			d6 = wrap16(-int32_t(d6) + int32_t(d5) * 2);
			d6 = wrap16(int32_t(d6) - (int32_t(d6) >> 3));
			if (!lookup((byte & 0x0F) * 4, d6)) return false;
			d1 = clampShift6(wrap16(int32_t(d6) + 0x2020));
			mid = int(d3) * 3;
			d2 = uint16_t((int(d2) + mid + 2) >> 2);
			d4 = uint16_t((mid + int(d1) + 2) >> 2);
			out.push_back(uint8_t(d2));
			out.push_back(uint8_t(d4));
		} else {
			/* Block C: high nibble updates the first predictor again. */
			d5 = wrap16(-int32_t(d5) + int32_t(d6) * 2);
			d5 = wrap16(int32_t(d5) - (int32_t(d5) >> 3));
			if (!lookup(((byte >> 4) & 0x0F) * 4, d5)) return false;
			d2 = clampShift6(wrap16(int32_t(d5) + 0x2020));
			int mid = int(d1) * 3;
			d3 = uint16_t((int(d3) + mid + 2) >> 2);
			d4 = uint16_t((mid + int(d2) + 2) >> 2);
			out.push_back(uint8_t(d3));
			out.push_back(uint8_t(d4));

			/* Block D: low nibble updates the second predictor. */
			d6 = wrap16(-int32_t(d6) + int32_t(d5) * 2);
			d6 = wrap16(int32_t(d6) - (int32_t(d6) >> 3));
			if (!lookup((byte & 0x0F) * 4, d6)) return false;
			d3 = clampShift6(wrap16(int32_t(d6) + 0x2020));
			mid = int(d2) * 3;
			d1 = uint16_t((int(d1) + mid + 2) >> 2);
			d4 = uint16_t((mid + int(d3) + 2) >> 2);
			out.push_back(uint8_t(d1));
			out.push_back(uint8_t(d4));
		}
	}
	return !out.empty();
}

static bool decodeRatio8to1(const uint8_t *data, size_t length, std::vector<uint8_t> &out) {
	if (length < 2) return false;
	const size_t words = length / 2;
	out.clear();
	out.reserve(words * 16);
	int32_t slope = 0x1F400;
	int32_t integrator = 0x800000;
	int32_t predictor = 0x800000;
	int32_t previous = 0x800000;

	const auto filter = [&]() -> uint8_t {
		const int32_t leak = integrator >> 8;
		integrator -= leak;
		integrator += 0x8000;
		if (integrator <= 0) integrator = 0;
		else if (integrator >= 0xFF0000) integrator = 0xFF0000;
		predictor += integrator;
		predictor >>= 1;
		predictor -= previous;
		predictor >>= 2;
		previous += predictor;
		predictor = integrator;
		return uint8_t((uint32_t(previous) >> 16) & 0xFF);
	};

	/* The driver emits its initial state sample, then decodes bits MSB first.
	 * Its first word yields 15 bits (the last slot is the initial sample),
	 * every later word yields all 16. */
	out.push_back(filter());
	int state = 0; /* last two decoded bits: 00, 01, 11, 10 */
	const auto bit = [&](int value) {
		const bool grow = (state == 0 && value == 0) || (state == 2 && value == 1);
		if (grow) slope += slope >> 6;
		else slope -= slope >> 8;
		slope += 500;
		integrator += value ? -slope : slope;
		out.push_back(filter());
		if (state == 0) state = value ? 1 : 0;
		else if (state == 1) state = value ? 2 : 3;
		else if (state == 2) state = value ? 2 : 3;
		else state = value ? 1 : 0;
	};

	uint16_t word = uint16_t(data[0]) << 8 | data[1];
	for (int bitpos = 15; bitpos >= 1; bitpos--) bit((word >> bitpos) & 1);
	for (size_t i = 1; i < words; i++) {
		word = uint16_t(data[i * 2]) << 8 | data[i * 2 + 1];
		for (int bitpos = 15; bitpos >= 0; bitpos--) bit((word >> bitpos) & 1);
	}
	return !out.empty();
}

bool decodeSoundEdit(const uint8_t *data, size_t length, int compressionId, std::vector<uint8_t> &samples) {
	if (!data) return false;
	if (compressionId == 512) return decodeRatio4to1(data, length, samples);
	if (compressionId == 513) return decodeRatio8to1(data, length, samples);
	return false;
}

} // namespace zaccard
