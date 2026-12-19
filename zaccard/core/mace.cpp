/* Macintosh Audio Compression and Expansion (MACE) 3:1 and 6:1 decoder.
 *
 * MACE is the Sound Manager's fixed-ratio codec for 8-bit sampled sound.
 * The quantization and adaptation tables and predictor are those from
 * Apple's MACE specification (also used by the FFmpeg and ScummVM decoders).
 * Input packets are interleaved by channel; output is 8-bit offset-binary
 * unsigned PCM (0x80 is silence). */

#include "mace.h"

#include <algorithm>
#include <cstdint>
#include <limits>

namespace zaccard {

namespace {

constexpr int16_t kMaceAdapt3[8] = { -13, 8, 76, 222, 222, 76, 8, -13 };

constexpr int16_t kMaceAdapt2[4] = { -18, 140, 140, -18 };

constexpr int16_t kMaceQuant3[128][4] = {
	{ 37, 116, 206, 330 },
	{ 39, 121, 216, 346 },
	{ 41, 127, 225, 361 },
	{ 42, 132, 235, 377 },
	{ 44, 137, 245, 392 },
	{ 46, 144, 256, 410 },
	{ 48, 150, 267, 428 },
	{ 51, 157, 280, 449 },
	{ 53, 165, 293, 470 },
	{ 55, 172, 306, 490 },
	{ 58, 179, 319, 511 },
	{ 60, 187, 333, 534 },
	{ 63, 195, 348, 557 },
	{ 66, 205, 364, 583 },
	{ 69, 214, 380, 609 },
	{ 72, 223, 396, 635 },
	{ 75, 233, 414, 663 },
	{ 79, 244, 433, 694 },
	{ 82, 254, 453, 725 },
	{ 86, 265, 472, 756 },
	{ 90, 278, 495, 792 },
	{ 94, 290, 516, 826 },
	{ 98, 303, 538, 862 },
	{ 102, 316, 562, 901 },
	{ 107, 331, 588, 942 },
	{ 112, 345, 614, 983 },
	{ 117, 361, 641, 1027 },
	{ 122, 377, 670, 1074 },
	{ 127, 394, 701, 1123 },
	{ 133, 411, 732, 1172 },
	{ 139, 430, 764, 1224 },
	{ 145, 449, 799, 1280 },
	{ 152, 469, 835, 1337 },
	{ 159, 490, 872, 1397 },
	{ 166, 512, 911, 1459 },
	{ 173, 535, 951, 1523 },
	{ 181, 558, 993, 1590 },
	{ 189, 584, 1038, 1663 },
	{ 197, 610, 1085, 1738 },
	{ 206, 637, 1133, 1815 },
	{ 215, 665, 1183, 1895 },
	{ 225, 695, 1237, 1980 },
	{ 235, 726, 1291, 2068 },
	{ 246, 759, 1349, 2161 },
	{ 257, 792, 1409, 2257 },
	{ 268, 828, 1472, 2357 },
	{ 280, 865, 1538, 2463 },
	{ 293, 903, 1606, 2572 },
	{ 306, 944, 1678, 2688 },
	{ 319, 986, 1753, 2807 },
	{ 334, 1030, 1832, 2933 },
	{ 349, 1076, 1914, 3065 },
	{ 364, 1124, 1999, 3202 },
	{ 380, 1174, 2088, 3344 },
	{ 398, 1227, 2182, 3494 },
	{ 415, 1281, 2278, 3649 },
	{ 434, 1339, 2380, 3811 },
	{ 453, 1398, 2486, 3982 },
	{ 473, 1461, 2598, 4160 },
	{ 495, 1526, 2714, 4346 },
	{ 517, 1594, 2835, 4540 },
	{ 540, 1665, 2961, 4741 },
	{ 564, 1740, 3093, 4953 },
	{ 589, 1818, 3232, 5175 },
	{ 615, 1898, 3375, 5405 },
	{ 643, 1984, 3527, 5647 },
	{ 671, 2072, 3683, 5898 },
	{ 701, 2164, 3848, 6161 },
	{ 733, 2261, 4020, 6438 },
	{ 766, 2362, 4199, 6724 },
	{ 800, 2467, 4386, 7024 },
	{ 836, 2578, 4583, 7339 },
	{ 873, 2692, 4786, 7664 },
	{ 912, 2813, 5001, 8008 },
	{ 952, 2938, 5223, 8364 },
	{ 995, 3070, 5457, 8739 },
	{ 1039, 3207, 5701, 9129 },
	{ 1086, 3350, 5956, 9537 },
	{ 1134, 3499, 6220, 9960 },
	{ 1185, 3655, 6497, 10404 },
	{ 1238, 3818, 6788, 10869 },
	{ 1293, 3989, 7091, 11355 },
	{ 1351, 4166, 7407, 11861 },
	{ 1411, 4352, 7738, 12390 },
	{ 1474, 4547, 8084, 12946 },
	{ 1540, 4750, 8444, 13522 },
	{ 1609, 4962, 8821, 14126 },
	{ 1680, 5183, 9215, 14756 },
	{ 1756, 5415, 9626, 15415 },
	{ 1834, 5657, 10057, 16104 },
	{ 1916, 5909, 10505, 16822 },
	{ 2001, 6173, 10975, 17574 },
	{ 2091, 6448, 11463, 18356 },
	{ 2184, 6736, 11974, 19175 },
	{ 2282, 7037, 12510, 20032 },
	{ 2383, 7351, 13068, 20926 },
	{ 2490, 7679, 13652, 21861 },
	{ 2601, 8021, 14260, 22834 },
	{ 2717, 8380, 14897, 23854 },
	{ 2838, 8753, 15561, 24918 },
	{ 2965, 9144, 16256, 26031 },
	{ 3097, 9553, 16982, 27193 },
	{ 3236, 9979, 17740, 28407 },
	{ 3380, 10424, 18532, 29675 },
	{ 3531, 10890, 19359, 31000 },
	{ 3688, 11375, 20222, 32382 },
	{ 3853, 11883, 21125, 32767 },
	{ 4025, 12414, 22069, 32767 },
	{ 4205, 12967, 23053, 32767 },
	{ 4392, 13546, 24082, 32767 },
	{ 4589, 14151, 25157, 32767 },
	{ 4793, 14783, 26280, 32767 },
	{ 5007, 15442, 27452, 32767 },
	{ 5231, 16132, 28678, 32767 },
	{ 5464, 16851, 29957, 32767 },
	{ 5708, 17603, 31294, 32767 },
	{ 5963, 18389, 32691, 32767 },
	{ 6229, 19210, 32767, 32767 },
	{ 6507, 20067, 32767, 32767 },
	{ 6797, 20963, 32767, 32767 },
	{ 7101, 21899, 32767, 32767 },
	{ 7418, 22876, 32767, 32767 },
	{ 7749, 23897, 32767, 32767 },
	{ 8095, 24964, 32767, 32767 },
	{ 8456, 26078, 32767, 32767 },
	{ 8833, 27242, 32767, 32767 },
	{ 9228, 28457, 32767, 32767 },
	{ 9639, 29727, 32767, 32767 },
};

constexpr int16_t kMaceQuant2[128][2] = {
	{ 64, 216 },
	{ 67, 226 },
	{ 70, 236 },
	{ 74, 246 },
	{ 77, 257 },
	{ 80, 268 },
	{ 84, 280 },
	{ 88, 294 },
	{ 92, 307 },
	{ 96, 321 },
	{ 100, 334 },
	{ 104, 350 },
	{ 109, 365 },
	{ 114, 382 },
	{ 119, 399 },
	{ 124, 416 },
	{ 130, 434 },
	{ 136, 454 },
	{ 142, 475 },
	{ 148, 495 },
	{ 155, 519 },
	{ 162, 541 },
	{ 169, 564 },
	{ 176, 590 },
	{ 185, 617 },
	{ 193, 644 },
	{ 201, 673 },
	{ 210, 703 },
	{ 220, 735 },
	{ 230, 767 },
	{ 240, 801 },
	{ 251, 838 },
	{ 262, 876 },
	{ 274, 914 },
	{ 286, 955 },
	{ 299, 997 },
	{ 312, 1041 },
	{ 326, 1089 },
	{ 341, 1138 },
	{ 356, 1188 },
	{ 372, 1241 },
	{ 388, 1297 },
	{ 406, 1354 },
	{ 424, 1415 },
	{ 443, 1478 },
	{ 462, 1544 },
	{ 483, 1613 },
	{ 505, 1684 },
	{ 527, 1760 },
	{ 551, 1838 },
	{ 576, 1921 },
	{ 601, 2007 },
	{ 628, 2097 },
	{ 656, 2190 },
	{ 686, 2288 },
	{ 716, 2389 },
	{ 748, 2496 },
	{ 781, 2607 },
	{ 816, 2724 },
	{ 853, 2846 },
	{ 891, 2973 },
	{ 930, 3104 },
	{ 972, 3243 },
	{ 1016, 3389 },
	{ 1061, 3539 },
	{ 1108, 3698 },
	{ 1158, 3862 },
	{ 1209, 4035 },
	{ 1264, 4216 },
	{ 1320, 4403 },
	{ 1379, 4599 },
	{ 1441, 4806 },
	{ 1505, 5019 },
	{ 1572, 5244 },
	{ 1642, 5477 },
	{ 1715, 5722 },
	{ 1792, 5978 },
	{ 1872, 6245 },
	{ 1955, 6522 },
	{ 2043, 6813 },
	{ 2134, 7118 },
	{ 2229, 7436 },
	{ 2329, 7767 },
	{ 2432, 8114 },
	{ 2541, 8477 },
	{ 2655, 8854 },
	{ 2773, 9250 },
	{ 2897, 9663 },
	{ 3026, 10094 },
	{ 3162, 10546 },
	{ 3303, 11016 },
	{ 3450, 11508 },
	{ 3604, 12020 },
	{ 3765, 12556 },
	{ 3933, 13118 },
	{ 4108, 13703 },
	{ 4292, 14315 },
	{ 4483, 14953 },
	{ 4683, 15621 },
	{ 4892, 16318 },
	{ 5111, 17046 },
	{ 5339, 17807 },
	{ 5577, 18602 },
	{ 5826, 19433 },
	{ 6086, 20300 },
	{ 6358, 21205 },
	{ 6642, 22152 },
	{ 6938, 23141 },
	{ 7248, 24173 },
	{ 7571, 25252 },
	{ 7909, 26380 },
	{ 8262, 27557 },
	{ 8631, 28786 },
	{ 9016, 30072 },
	{ 9419, 31413 },
	{ 9839, 32767 },
	{ 10278, 32767 },
	{ 10737, 32767 },
	{ 11216, 32767 },
	{ 11717, 32767 },
	{ 12240, 32767 },
	{ 12786, 32767 },
	{ 13356, 32767 },
	{ 13953, 32767 },
	{ 14576, 32767 },
	{ 15226, 32767 },
	{ 15906, 32767 },
	{ 16615, 32767 },
};

struct ChannelState {
	int16_t index = 0;
	int16_t factor = 0;
	int16_t previous2 = 0;
	int16_t previous = 0;
	int16_t level = 0;
};

int16_t clipSample(int32_t sample) {
	if (sample > 32767) return 32767;
	if (sample < -32768) return -32767;
	return int16_t(sample);
}

int16_t readQuantizer(ChannelState &state, uint8_t value, bool twoBit) {
	const int stride = twoBit ? 2 : 4;
	const int row = (state.index & 0x7f0) >> 4;
	const int16_t sample = value < stride
		? (twoBit ? kMaceQuant2[row][value] : kMaceQuant3[row][value])
		: int16_t(-1 - (twoBit ? kMaceQuant2[row][2 * stride - value - 1]
			: kMaceQuant3[row][2 * stride - value - 1]));
	const int next = int(state.index)
		+ int(twoBit ? kMaceAdapt2[value] : kMaceAdapt3[value])
		- (int(state.index) >> 5);
	state.index = int16_t(next < 0 ? 0 : next);
	return sample;
}

uint8_t outputByte(int32_t sample) {
	return uint8_t((uint16_t(sample) >> 8) ^ 0x80);
}

uint8_t decodeMace3Code(ChannelState &state, uint8_t value, bool twoBit) {
	int16_t sample = clipSample(int32_t(readQuantizer(state, value, twoBit)) + state.level);
	state.level = int16_t(sample - (sample >> 3));
	return outputByte(sample);
}

void decodeMace6Code(ChannelState &state, uint8_t value, bool twoBit, uint8_t *output) {
	int16_t sample = readQuantizer(state, value, twoBit);
	if ((state.previous ^ sample) >= 0) {
		state.factor = int16_t(std::min(int(state.factor) + 506, 32767));
	} else if (int(state.factor) - 314 < -32768) {
		state.factor = -32767;
	} else {
		state.factor = int16_t(int(state.factor) - 314);
	}
	sample = clipSample(int32_t(sample) + state.level);
	state.level = int16_t((int32_t(sample) * state.factor) >> 15);
	sample = int16_t(sample >> 1);
	const int32_t previous = state.previous;
	const int32_t previous2 = state.previous2;
	const int32_t current = sample;
	output[0] = outputByte(previous + previous2 - ((previous2 - current) >> 2));
	output[1] = outputByte(previous + current + ((previous2 - current) >> 2));
	state.previous2 = state.previous;
	state.previous = sample;
}

void decodeMace3Packet(ChannelState &state, const uint8_t *input, uint8_t *output) {
	for (int byteIndex = 0; byteIndex < 2; byteIndex++) {
		const uint8_t value = input[byteIndex];
		output[byteIndex * 3] = decodeMace3Code(state, value & 7, false);
		output[byteIndex * 3 + 1] = decodeMace3Code(state, (value >> 3) & 3, true);
		output[byteIndex * 3 + 2] = decodeMace3Code(state, value >> 5, false);
	}
}

void decodeMace6Packet(ChannelState &state, uint8_t value, uint8_t *output) {
	decodeMace6Code(state, value >> 5, false, output);
	decodeMace6Code(state, (value >> 3) & 3, true, output + 2);
	decodeMace6Code(state, value & 7, false, output + 4);
}

} // namespace

bool decodeMace(bool sixToOne, const uint8_t *data, size_t size, int channels,
		size_t packetFrames, std::vector<uint8_t> &samples) {
	samples.clear();
	if (!data || channels < 1 || channels > 2 || packetFrames == 0) return false;
	const size_t bytesPerChannel = sixToOne ? 1 : 2;
	const size_t packetBytes = bytesPerChannel * size_t(channels);
	if (packetFrames > size / packetBytes) return false;
	if (packetFrames > std::numeric_limits<size_t>::max() / 6) return false;
	const size_t frameCount = packetFrames * 6;
	std::vector<uint32_t> mix;
	if (channels > 1) mix.assign(frameCount, 0);
	std::vector<uint8_t> channelOutput(frameCount);
	for (int channel = 0; channel < channels; channel++) {
		ChannelState state;
		for (size_t frame = 0; frame < packetFrames; frame++) {
			const uint8_t *input = data + frame * packetBytes
				+ size_t(channel) * bytesPerChannel;
			if (sixToOne) decodeMace6Packet(state, *input, channelOutput.data() + frame * 6);
			else decodeMace3Packet(state, input, channelOutput.data() + frame * 6);
		}
		if (channels == 1) {
			samples.swap(channelOutput);
			return true;
		}
		for (size_t i = 0; i < frameCount; i++) mix[i] += channelOutput[i];
	}
	samples.resize(frameCount);
	for (size_t i = 0; i < frameCount; i++) {
		samples[i] = uint8_t(mix[i] / uint32_t(channels));
	}
	return true;
}

} // namespace zaccard
