#include "snd.h"

#include "mace.h"
#include "soundedit.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>

namespace zaccard {

bool decodeSndResource(const Bytes &data, DecodedSndResource &out) {
	out = {};
	auto be16 = [&](size_t at) -> int {
		if (at + 2 > data.size()) return -1;
		return int(data[at]) << 8 | int(data[at + 1]);
	};
	auto be32 = [&](size_t at) -> uint32_t {
		if (at + 4 > data.size()) return 0;
		return (uint32_t(data[at]) << 24) | (uint32_t(data[at + 1]) << 16)
			| (uint32_t(data[at + 2]) << 8) | uint32_t(data[at + 3]);
	};
	const int format = be16(0);
	if (format < 0) return false;
	size_t at = 2;
	if (format == 1) {
		const int synths = be16(at);
		if (synths < 0) return false;
		at += 2 + size_t(synths) * 6;
	} else if (format == 2) {
		at += 2; /* reference count */
	} else {
		return false;
	}
	const int commands = be16(at);
	if (commands < 0) return false;
	at += 2;
	for (int i = 0; i < commands; i++) {
		if (at + 8 > data.size()) return false;
		const int command = be16(at);
		const uint32_t param2 = be32(at + 4);
		at += 8;
		if ((command & 0x7FFF) != 80 && (command & 0x7FFF) != 81) continue;
		const size_t header = param2;
		if (header + 22 > data.size()) return false;
		const uint32_t length = be32(header + 4);
		const uint32_t rateFixed = be32(header + 8);
		const uint8_t encode = data[header + 20];
		out.rateHz = rateFixed >> 16;
		if (encode == 0x00) {
			const size_t start = header + 22;
			const size_t end = std::min(data.size(), start + size_t(length));
			if (start > data.size()) return false;
			out.samples.assign(data.begin() + ptrdiff_t(start), data.begin() + ptrdiff_t(end));
			return !out.samples.empty();
		}
		if (encode == 0xFE) {
			/* CmpSoundHeader: 64 bytes, then interleaved MACE packets. */
			if (header + 64 > data.size()) return false;
			const uint32_t channels = be32(header + 4);
			if (channels < 1 || channels > 2) return false;
			const uint32_t packetFrames = be32(header + 22);
			const uint32_t formatId = be32(header + 40);
			const int compressionId = int16_t(uint16_t(be16(header + 56)));
			const uint16_t packetSize = uint16_t(be16(header + 58));
			const uint16_t snthId = uint16_t(be16(header + 60));
			const uint16_t sampleSize = uint16_t(be16(header + 62));
			/* Farallon SoundEdit's 4:1 (512) and 8:1 (513) codecs predate
			 * MACE and are not Sound Manager codecs; FPlay/HyperSound's
			 * driver expands them itself. */
			if (compressionId == 512 || compressionId == 513) {
				if (channels != 1) return false;
				if (packetSize != 0 && packetSize != 8) return false;
				if (sampleSize != 0 && sampleSize != 8) return false;
				const size_t start = header + 64;
				if (start >= data.size()) return false;
				const size_t available = data.size() - start;
				const size_t bytes = packetFrames
					? std::min<size_t>(packetFrames, available) : available;
				return bytes > 0 && decodeSoundEdit(data.data() + start, bytes,
					compressionId, out.samples) && !out.samples.empty();
			}
			bool sixToOne = false;
			if (compressionId == 3) {
				sixToOne = false;
			} else if (compressionId == 4) {
				sixToOne = true;
			} else if (compressionId == -1) {
				if (formatId == fourCC("MAC3")) sixToOne = false;
				else if (formatId == fourCC("MAC6")) sixToOne = true;
				else return false;
			} else if (formatId == fourCC("MAC3")) {
				sixToOne = false;
			} else if (formatId == fourCC("MAC6")) {
				sixToOne = true;
			} else if (snthId == 11) {
				sixToOne = false;
			} else if (snthId == 13) {
				sixToOne = true;
			} else {
				return false;
			}
			const uint16_t expectedPacketSize = sixToOne ? 8 : 16;
			if (packetSize != 0 && packetSize != expectedPacketSize) return false;
			if (sampleSize != 0 && sampleSize != 8) return false;
			const size_t bytesPerChannel = sixToOne ? 1 : 2;
			const size_t bytesPerPacket = bytesPerChannel * size_t(channels);
			const size_t start = header + 64;
			const size_t availablePackets = (data.size() - start) / bytesPerPacket;
			size_t packets = packetFrames ? packetFrames : availablePackets;
			if (packets > availablePackets) packets = availablePackets;
			if (packets == 0) return false;
			return decodeMace(sixToOne, data.data() + start, data.size() - start,
				int(channels), packets, out.samples) && !out.samples.empty();
		}
		if (encode == 0xFF) {
			const uint32_t channels = std::max<uint32_t>(length, 1);
			const uint32_t frames = be32(header + 22);
			const int bits = be16(header + 48) > 0 ? be16(header + 48) : 8;
			const size_t bytesPerSample = size_t(std::max(bits / 8, 1));
			const size_t start = header + 64;
			if (start > data.size()) return false;
			out.samples.reserve(frames);
			for (uint32_t f = 0; f < frames; f++) {
				const size_t index = start + size_t(f) * channels * bytesPerSample;
				if (index >= data.size()) break;
				const uint8_t byte = data[index];
				out.samples.push_back(bytesPerSample >= 2 ? uint8_t(byte ^ 0x80) : byte);
			}
			return !out.samples.empty();
		}
		return false;
	}
	return false;
}

} // namespace zaccard
