#pragma once

/* PCM audio output for QuickTime movies. The XCMD helper renders movie audio
 * as signed 16-bit little-endian stereo at 44.1 kHz; this sends it to the
 * desktop audio server through SDL. Headless/offscreen runs stay silent. */

#include "bytes.h"

#include <cstdint>

class AudioOutput {
public:
	AudioOutput();
	~AudioOutput();
	AudioOutput(const AudioOutput &) = delete;
	AudioOutput &operator=(const AudioOutput &) = delete;

	void push(const zaccard::Bytes &pcm);
	void flush();

private:
	void ensure();
	void closeDevice();

	uint32_t m_device = 0;
	bool m_audioInit = false;
	bool m_tried = false;
};
