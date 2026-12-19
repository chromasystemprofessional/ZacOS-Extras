#pragma once

/*
 * Client for the sandboxed 68k XCMD/XFCN helper (`zacos9-zaccard-xcmd`).
 *
 * The helper is a separate process speaking a small length-prefixed binary
 * protocol over stdin/stdout.  It keeps one emulated Macintosh alive across
 * calls, so XCMDs that install trap patches or GWorlds (ColorizeHC) keep their
 * state between commands.  Nothing here executes 68k code in-process.
 */

#include "bytes.h"

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace zaccard {

class XcmdClient {
public:
	struct InvokeResult {
		bool ok = false;
		bool pass = false;
		bool flushNeeded = false;
		std::string value;
		std::string error;
	};

	XcmdClient() = default;
	~XcmdClient();
	XcmdClient(const XcmdClient &) = delete;
	XcmdClient &operator=(const XcmdClient &) = delete;

	/* Start the helper for one Mac volume.  Idempotent once running. */
	bool start(const std::string &volumeRoot, const std::string &volumeName,
		const std::string &workingDir, std::string &error);
	void stop();
	bool running() const { return m_pid > 0; }

	/* Replace the helper's loaded resource fork when `id` changes. */
	bool loadFork(const std::string &id, const Bytes &fork, std::string &error);
	bool invoke(const std::string &name, bool function,
		const std::vector<std::string> &args, InvokeResult &result, std::string &error,
		const std::string &itValue = {}, int cardWidth = 0, int cardHeight = 0);
	/* Let an installed CopyBits patch composite its colour overlay over the
	 * live 1-bit card bitmap (QuickDraw bit order, one bit per pixel). */
	bool flush(int width, int height, int rowBytes, const Bytes &bits, std::string &error);
	/* Read the helper's current 640x480 screen as RGB888 plus any movie
	 * audio generated since the last call (S16LE stereo 44.1 kHz) and
	 * whether queued audio should be flushed. */
	bool screen(int &width, int &height, Bytes &rgb, bool &audioClear,
		Bytes &audio, std::string &error);
	/* Windows created by XCMDs through HyperCard's NewXWindow callback. */
	struct WindowInfo {
		uint32_t port = 0;
		bool visible = false;
		std::string title;
	};
	bool windows(std::vector<WindowInfo> &out, std::string &error);
	/* Copy an XCMD window's content pixmap as RGB888 for native printing. */
	bool windowSnapshot(const std::string &title, int &width, int &height, Bytes &rgb,
		bool &found, std::string &error);
	bool showWindow(const std::string &title, bool show, std::string &error);
	bool closeWindow(const std::string &title, std::string &error);
	bool sendWindowMessage(const std::string &title, const std::string &message,
		std::string &value, std::string &error);
	bool setWindowProperty(const std::string &title, const std::string &property,
		const std::string &value, bool &found, std::string &error);
	bool getWindowProperty(const std::string &title, const std::string &property,
		std::string &value, bool &found, std::string &error);
	/* Deliver a classic EventRecord to an XCMD-owned window.  An empty
	 * `title` hit-tests the topmost visible XCMD window at (h,v); otherwise
	 * `title` names it.  `captured` reports whether a window received it;
	 * `messages` are HyperTalk messages the XCMD requested via callback. */
	bool sendWindowEvent(const std::string &title, int16_t what, uint32_t message,
		uint32_t when, int16_t h, int16_t v, uint16_t modifiers, bool &captured,
		std::string &hitTitle, std::vector<std::string> &messages, std::string &error);
	/* Queue a classic Mac EventRecord event in the helper. */
	bool postEvent(int16_t what, uint32_t message, int16_t h, int16_t v,
		uint16_t modifiers, std::string &error, uint32_t delayTicks = 0);
	/* Queue an event without waiting for a reply.  Safe to call from an
	 * idle pump while invoke() is waiting for an XCMD that is running. */
	bool postEventLive(int16_t what, uint32_t message, int16_t h, int16_t v,
		uint16_t modifiers, std::string &error);
	/* Called from receive() while waiting for a long-running invoke reply. */
	using IdlePump = std::function<void()>;
	void setIdlePump(IdlePump pump);

	/* The helper binary, from ZACCARD_XCMD_HELPER or PATH. */
	static std::string helperPath(std::string &error);

private:
	bool exchange(const Bytes &payload, Bytes &response, std::string &error);
	bool sendAll(const Bytes &bytes, std::string &error);
	bool receive(Bytes &bytes, std::string &error);

	int m_pid = -1;
	int m_toChild = -1;
	int m_fromChild = -1;
	std::string m_loadedFork;
	IdlePump m_idlePump;
};

} // namespace zaccard
