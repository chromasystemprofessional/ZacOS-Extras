#include "audiooutput.h"

#include <QGuiApplication>

#include <SDL.h>
#include <algorithm>

AudioOutput::AudioOutput() = default;

AudioOutput::~AudioOutput() {
	closeDevice();
}

void AudioOutput::ensure() {
	if (m_tried) return;
	m_tried = true;
	if (QGuiApplication::platformName() == QStringLiteral("offscreen")
			|| qEnvironmentVariableIsSet("ZACCARD_DISABLE_AUDIO")) {
		return;
	}
	if (SDL_InitSubSystem(SDL_INIT_AUDIO) != 0) {
		return;
	}
	m_audioInit = true;
	SDL_AudioSpec want{};
	want.freq = 44100;
	want.format = AUDIO_S16LSB;
	want.channels = 2;
	want.samples = 1024;
	want.callback = nullptr;
	want.userdata = nullptr;
	SDL_AudioSpec have{};
	SDL_AudioDeviceID device = SDL_OpenAudioDevice(nullptr, 0, &want, &have, 0);
	if (!device) {
		return;
	}
	m_device = device;
	SDL_PauseAudioDevice(device, 0);
}

void AudioOutput::push(const zaccard::Bytes &pcm) {
	if (pcm.empty()) return;
	ensure();
	if (!m_device) return;
	// Keep queued sound close to real time; a stalled UI must not build up
	// seconds of stale audio behind the movie.
	const Uint32 queued = SDL_GetQueuedAudioSize(m_device);
	const Uint32 maxQueue = 44100u * 4u / 2u; // 0.5 s in S16LE stereo bytes
	if (queued > maxQueue) SDL_ClearQueuedAudio(m_device);
	const size_t bytes = std::min<size_t>(pcm.size(), size_t(Uint32(-1)));
	if (bytes > 0) {
		SDL_QueueAudio(m_device, pcm.data(), Uint32(bytes));
	}
}

void AudioOutput::flush() {
	if (m_device) SDL_ClearQueuedAudio(m_device);
}

void AudioOutput::closeDevice() {
	if (m_device) {
		SDL_PauseAudioDevice(m_device, 1);
		SDL_CloseAudioDevice(m_device);
		m_device = 0;
	}
	if (m_audioInit) {
		SDL_QuitSubSystem(SDL_INIT_AUDIO);
		m_audioInit = false;
	}
}
