#include "xcmdclient.h"

#include <algorithm>
#include <cerrno>
#include <chrono>
#include <cstdlib>
#include <cstring>
#include <cstddef>
#include <fcntl.h>
#include <signal.h>
#include <poll.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>

namespace zaccard {

namespace {

constexpr uint8_t kLoadFork = 1;
constexpr uint8_t kInvoke = 2;
constexpr uint8_t kFlush = 3;
constexpr uint8_t kGetScreen = 4;
constexpr uint8_t kShutdown = 5;
constexpr uint8_t kPostEvent = 6;
constexpr uint8_t kPostEventLive = 7;
constexpr uint8_t kWindowList = 8;
constexpr uint8_t kWindowShow = 9;
constexpr uint8_t kWindowClose = 10;
constexpr uint8_t kWindowSend = 11;
constexpr uint8_t kWindowProp = 12;
constexpr uint8_t kWindowEvent = 13;
constexpr uint8_t kWindowSnapshot = 14;

std::string errnoText(const char *what) {
	return std::string(what) + ": " + std::strerror(errno);
}

bool executable(const std::string &path) {
	struct stat st;
	return stat(path.c_str(), &st) == 0 && S_ISREG(st.st_mode) && access(path.c_str(), X_OK) == 0;
}

void putU16(Bytes &out, uint16_t v) {
	out.push_back(uint8_t(v >> 8));
	out.push_back(uint8_t(v));
}

void putU32(Bytes &out, uint32_t v) {
	out.push_back(uint8_t(v >> 24));
	out.push_back(uint8_t(v >> 16));
	out.push_back(uint8_t(v >> 8));
	out.push_back(uint8_t(v));
}

void putBlob(Bytes &out, const std::string &value) {
	putU32(out, uint32_t(value.size()));
	out.insert(out.end(), value.begin(), value.end());
}

void putBytes(Bytes &out, const Bytes &value) {
	putU32(out, uint32_t(value.size()));
	out.insert(out.end(), value.begin(), value.end());
}

struct Cursor {
	const Bytes &bytes;
	size_t at = 0;

	bool u8(uint8_t &out) {
		if (at + 1 > bytes.size()) return false;
		out = bytes[at++];
		return true;
	}
	bool u16(uint16_t &out) {
		if (at + 2 > bytes.size()) return false;
		out = uint16_t((bytes[at] << 8) | bytes[at + 1]);
		at += 2;
		return true;
	}
	bool u32(uint32_t &out) {
		if (at + 4 > bytes.size()) return false;
		out = (uint32_t(bytes[at]) << 24) | (uint32_t(bytes[at + 1]) << 16)
			| (uint32_t(bytes[at + 2]) << 8) | uint32_t(bytes[at + 3]);
		at += 4;
		return true;
	}
	bool blob(std::string &out) {
		uint32_t length = 0;
		if (!u32(length) || at + length > bytes.size()) return false;
		out.assign(reinterpret_cast<const char *>(bytes.data() + at), length);
		at += length;
		return true;
	}
	bool blob(Bytes &out) {
		uint32_t length = 0;
		if (!u32(length) || at + length > bytes.size()) return false;
		out.assign(bytes.begin() + ptrdiff_t(at), bytes.begin() + ptrdiff_t(at + length));
		at += length;
		return true;
	}
};

std::string responseError(const Bytes &response) {
	if (response.empty() || response[0] != 1) return {};
	Cursor c{ response, 1 };
	std::string message;
	if (!c.blob(message)) return "malformed helper error";
	return message;
}

} // namespace

XcmdClient::~XcmdClient() {
	stop();
}

std::string XcmdClient::helperPath(std::string &error) {
	if (const char *explicitPath = std::getenv("ZACCARD_XCMD_HELPER")) {
		if (*explicitPath) {
			std::string path(explicitPath);
			if (executable(path)) return path;
			error = "ZACCARD_XCMD_HELPER is not executable: " + path;
			return {};
		}
	}
	const char *pathEnv = std::getenv("PATH");
	const std::string fallback = "/usr/bin:/usr/local/bin";
	std::string paths = pathEnv ? std::string(pathEnv) + ":" + fallback : fallback;
	size_t start = 0;
	while (start <= paths.size()) {
		size_t end = paths.find(':', start);
		if (end == std::string::npos) end = paths.size();
		if (end > start) {
			const std::string candidate = paths.substr(start, end - start) + "/zacos9-zaccard-xcmd";
			if (executable(candidate)) return candidate;
		}
		start = end + 1;
	}
	error = "zacos9-zaccard-xcmd was not found (install it or set ZACCARD_XCMD_HELPER)";
	return {};
}

bool XcmdClient::start(const std::string &volumeRoot, const std::string &volumeName,
		const std::string &workingDir, std::string &error) {
	if (m_pid > 0) return true;
	/* A helper crash must become a script error, not kill ZacCard with
	 * SIGPIPE on the next protocol write. */
	static bool sigpipeHandled = false;
	if (!sigpipeHandled) {
		signal(SIGPIPE, SIG_IGN);
		sigpipeHandled = true;
	}
	const std::string helper = helperPath(error);
	if (helper.empty()) return false;

	int toChild[2];
	int fromChild[2];
	if (pipe(toChild) != 0) {
		error = errnoText("pipe");
		return false;
	}
	if (pipe(fromChild) != 0) {
		error = errnoText("pipe");
		close(toChild[0]);
		close(toChild[1]);
		return false;
	}
	const pid_t pid = fork();
	if (pid < 0) {
		error = errnoText("fork");
		close(toChild[0]);
		close(toChild[1]);
		close(fromChild[0]);
		close(fromChild[1]);
		return false;
	}
	if (pid == 0) {
		dup2(toChild[0], STDIN_FILENO);
		dup2(fromChild[1], STDOUT_FILENO);
		close(toChild[0]);
		close(toChild[1]);
		close(fromChild[0]);
		close(fromChild[1]);
		std::vector<std::string> args = { helper, "--serve" };
		if (!volumeRoot.empty()) {
			args.push_back("--volume-root");
			args.push_back(volumeRoot);
		}
		if (!volumeName.empty()) {
			args.push_back("--volume-name");
			args.push_back(volumeName);
		}
		if (!workingDir.empty()) {
			args.push_back("--working-dir");
			args.push_back(workingDir);
		}
		std::vector<char *> argv;
		argv.reserve(args.size() + 1);
		for (std::string &arg : args) argv.push_back(arg.data());
		argv.push_back(nullptr);
		execv(helper.c_str(), argv.data());
		_exit(127);
	}
	close(toChild[0]);
	close(fromChild[1]);
	m_pid = int(pid);
	m_toChild = toChild[1];
	m_fromChild = fromChild[0];
	m_loadedFork.clear();
	/* Catch an exec failure before the first request. */
	struct pollfd pfd{ m_fromChild, POLLIN | POLLHUP, 0 };
	if (poll(&pfd, 1, 150) > 0 && (pfd.revents & POLLHUP) && !(pfd.revents & POLLIN)) {
		stop();
		error = "the XCMD helper exited immediately";
		return false;
	}
	return true;
}

void XcmdClient::stop() {
	m_idlePump = {};
	if (m_toChild >= 0 && m_pid > 0) {
		Bytes request;
		request.push_back(kShutdown);
		Bytes response;
		std::string ignored;
		(void)exchange(request, response, ignored);
	}
	if (m_toChild >= 0) close(m_toChild);
	if (m_fromChild >= 0) close(m_fromChild);
	m_toChild = -1;
	m_fromChild = -1;
	if (m_pid > 0) {
		int status = 0;
		for (int i = 0; i < 20; i++) {
			const pid_t done = waitpid(m_pid, &status, WNOHANG);
			if (done == m_pid || done < 0) {
				m_pid = -1;
				break;
			}
			usleep(10000);
		}
		if (m_pid > 0) {
			kill(m_pid, SIGTERM);
			waitpid(m_pid, &status, 0);
			m_pid = -1;
		}
	}
	m_loadedFork.clear();
}

bool XcmdClient::sendAll(const Bytes &bytes, std::string &error) {
	size_t sent = 0;
	while (sent < bytes.size()) {
		struct pollfd pfd{ m_toChild, POLLOUT, 0 };
		const int ready = poll(&pfd, 1, 30000);
		if (ready < 0 && errno == EINTR) continue;
		if (ready <= 0) {
			error = ready == 0 ? "XCMD helper timed out" : errnoText("poll");
			return false;
		}
		const ssize_t n = write(m_toChild, bytes.data() + sent, bytes.size() - sent);
		if (n < 0 && errno == EINTR) continue;
		if (n <= 0) {
			error = errnoText("write");
			return false;
		}
		sent += size_t(n);
	}
	return true;
}

bool XcmdClient::receive(Bytes &bytes, std::string &error) {
	bytes.clear();
	const auto started = std::chrono::steady_clock::now();
	auto readExact = [&](uint8_t *dst, size_t length) -> bool {
		size_t got = 0;
		while (got < length) {
			struct pollfd pfd{ m_fromChild, POLLIN, 0 };
			const int ready = poll(&pfd, 1, m_idlePump ? 10 : 30000);
			if (ready < 0 && errno == EINTR) continue;
			if (ready == 0 && m_idlePump) {
				m_idlePump();
				const auto elapsed = std::chrono::duration_cast<std::chrono::seconds>(
					std::chrono::steady_clock::now() - started).count();
				if (elapsed >= 300) {
					error = "XCMD helper timed out";
					return false;
				}
				continue;
			}
			if (ready <= 0) {
				error = ready == 0 ? "XCMD helper timed out" : errnoText("poll");
				return false;
			}
			const ssize_t n = read(m_fromChild, dst + got, length - got);
			if (n < 0 && errno == EINTR) continue;
			if (n <= 0) {
				error = "the XCMD helper closed its output";
				return false;
			}
			got += size_t(n);
		}
		return true;
	};
	uint8_t header[4];
	if (!readExact(header, sizeof header)) return false;
	const uint32_t length = (uint32_t(header[0]) << 24) | (uint32_t(header[1]) << 16)
		| (uint32_t(header[2]) << 8) | uint32_t(header[3]);
	if (length > 32u * 1024u * 1024u) {
		error = "the XCMD helper sent an oversized response";
		return false;
	}
	bytes.resize(length);
	if (length && !readExact(bytes.data(), length)) return false;
	return true;
}

bool XcmdClient::exchange(const Bytes &payload, Bytes &response, std::string &error) {
	if (m_pid <= 0 || m_toChild < 0 || m_fromChild < 0) {
		error = "the XCMD helper is not running";
		return false;
	}
	Bytes framed;
	putU32(framed, uint32_t(payload.size()));
	framed.insert(framed.end(), payload.begin(), payload.end());
	if (!sendAll(framed, error)) return false;
	return receive(response, error);
}

bool XcmdClient::loadFork(const std::string &id, const Bytes &fork, std::string &error) {
	if (id == m_loadedFork && !id.empty()) return true;
	Bytes request;
	request.push_back(kLoadFork);
	putBlob(request, id);
	putBytes(request, fork);
	Bytes response;
	if (!exchange(request, response, error)) {
		stop();
		return false;
	}
	if (response.empty()) {
		error = "the XCMD helper sent an empty response";
		return false;
	}
	if (response[0] != 0) {
		error = responseError(response);
		return false;
	}
	m_loadedFork = id;
	return true;
}

bool XcmdClient::invoke(const std::string &name, bool function,
		const std::vector<std::string> &args, InvokeResult &result, std::string &error,
		const std::string &itValue, int cardWidth, int cardHeight) {
	result = {};
	Bytes request;
	request.push_back(kInvoke);
	request.push_back(function ? 1 : 0);
	putU16(request, uint16_t(args.size()));
	for (const std::string &arg : args) putBlob(request, arg);
	putBlob(request, name);
	putBlob(request, itValue);
	putU16(request, uint16_t(std::clamp(cardWidth, 0, 65535)));
	putU16(request, uint16_t(std::clamp(cardHeight, 0, 65535)));
	Bytes response;
	if (!exchange(request, response, error)) {
		stop();
		return false;
	}
	if (response.empty()) {
		error = "the XCMD helper sent an empty response";
		return false;
	}
	if (response[0] != 0) {
		result.error = responseError(response);
		return true;
	}
	Cursor cursor{ response, 1 };
	if (!cursor.blob(result.value)) {
		error = "malformed invoke response from XCMD helper";
		return false;
	}
	uint8_t pass = 0;
	if (!cursor.u8(pass)) {
		error = "malformed invoke response from XCMD helper";
		return false;
	}
	result.ok = true;
	result.pass = pass != 0;
	uint8_t flushNeeded = 0;
	if (cursor.u8(flushNeeded)) result.flushNeeded = flushNeeded != 0;
	return true;
}

bool XcmdClient::flush(int width, int height, int rowBytes, const Bytes &bits, std::string &error) {
	Bytes request{ kFlush };
	putU16(request, uint16_t(std::max(width, 0)));
	putU16(request, uint16_t(std::max(height, 0)));
	putU16(request, uint16_t(std::max(rowBytes, 0)));
	putBytes(request, bits);
	Bytes response;
	if (!exchange(request, response, error)) {
		stop();
		return false;
	}
	if (response.empty() || response[0] != 0) {
		error = responseError(response);
		return false;
	}
	return true;
}

bool XcmdClient::postEvent(int16_t what, uint32_t message, int16_t h, int16_t v,
		uint16_t modifiers, std::string &error, uint32_t delayTicks) {
	Bytes request{ kPostEvent };
	putU16(request, uint16_t(what));
	putU32(request, message);
	putU16(request, uint16_t(h));
	putU16(request, uint16_t(v));
	putU16(request, modifiers);
	putU32(request, delayTicks);
	Bytes response;
	if (!exchange(request, response, error)) {
		stop();
		return false;
	}
	if (response.empty() || response[0] != 0) {
		error = responseError(response);
		return false;
	}
	return true;
}

void XcmdClient::setIdlePump(IdlePump pump) {
	m_idlePump = std::move(pump);
}

bool XcmdClient::postEventLive(int16_t what, uint32_t message, int16_t h, int16_t v,
		uint16_t modifiers, std::string &error) {
	Bytes request{ kPostEventLive };
	putU16(request, uint16_t(what));
	putU32(request, message);
	putU16(request, uint16_t(h));
	putU16(request, uint16_t(v));
	putU16(request, modifiers);
	Bytes framed;
	putU32(framed, uint32_t(request.size()));
	framed.insert(framed.end(), request.begin(), request.end());
	return sendAll(framed, error);
}

bool XcmdClient::windows(std::vector<WindowInfo> &out, std::string &error) {
	out.clear();
	Bytes request{ kWindowList };
	Bytes response;
	if (!exchange(request, response, error)) {
		stop();
		return false;
	}
	if (response.empty() || response[0] != 0) {
		error = responseError(response);
		return false;
	}
	Cursor cursor{ response, 1 };
	uint16_t count = 0;
	if (!cursor.u16(count)) {
		error = "malformed window list from XCMD helper";
		return false;
	}
	out.reserve(count);
	for (uint16_t i = 0; i < count; i++) {
		WindowInfo info;
		uint8_t visible = 0;
		if (!cursor.u32(info.port) || !cursor.u8(visible) || !cursor.blob(info.title)) {
			out.clear();
			error = "malformed window list from XCMD helper";
			return false;
		}
		info.visible = visible != 0;
		out.push_back(std::move(info));
	}
	return true;
}

bool XcmdClient::windowSnapshot(const std::string &title, int &width, int &height,
		Bytes &rgb, bool &found, std::string &error) {
	width = 0;
	height = 0;
	rgb.clear();
	found = false;
	Bytes request{ kWindowSnapshot };
	putBlob(request, title);
	Bytes response;
	if (!exchange(request, response, error)) {
		stop();
		return false;
	}
	if (response.empty() || response[0] != 0) {
		error = responseError(response);
		return false;
	}
	Cursor cursor{ response, 1 };
	uint8_t available = 0;
	if (!cursor.u8(available)) {
		error = "malformed window snapshot from XCMD helper";
		return false;
	}
	if (!available) return true;
	uint16_t w = 0, h = 0;
	if (!cursor.u16(w) || !cursor.u16(h) || !cursor.blob(rgb)) {
		error = "malformed window snapshot from XCMD helper";
		rgb.clear();
		return false;
	}
	width = int(w);
	height = int(h);
	found = true;
	return true;
}

bool XcmdClient::showWindow(const std::string &title, bool show, std::string &error) {
	Bytes request{ kWindowShow };
	request.push_back(show ? 1 : 0);
	putBlob(request, title);
	Bytes response;
	if (!exchange(request, response, error)) {
		stop();
		return false;
	}
	if (response.empty() || response[0] != 0) {
		error = responseError(response);
		return false;
	}
	return true;
}

bool XcmdClient::closeWindow(const std::string &title, std::string &error) {
	Bytes request{ kWindowClose };
	putBlob(request, title);
	Bytes response;
	if (!exchange(request, response, error)) {
		stop();
		return false;
	}
	if (response.empty() || response[0] != 0) {
		error = responseError(response);
		return false;
	}
	return true;
}

bool XcmdClient::sendWindowMessage(const std::string &title, const std::string &message,
		std::string &value, std::string &error) {
	Bytes request{ kWindowSend };
	putBlob(request, title);
	putBlob(request, message);
	Bytes response;
	if (!exchange(request, response, error)) {
		stop();
		return false;
	}
	if (response.empty() || response[0] != 0) {
		error = responseError(response);
		return false;
	}
	Cursor cursor{ response, 1 };
	if (!cursor.blob(value)) {
		error = "malformed window send response from XCMD helper";
		return false;
	}
	return true;
}

bool XcmdClient::setWindowProperty(const std::string &title, const std::string &property,
		const std::string &value, bool &found, std::string &error) {
	found = false;
	Bytes request{ kWindowProp };
	request.push_back(1);
	putBlob(request, title);
	putBlob(request, property);
	putBlob(request, value);
	Bytes response;
	if (!exchange(request, response, error)) {
		stop();
		return false;
	}
	if (response.empty() || response[0] != 0) {
		error = responseError(response);
		return false;
	}
	Cursor cursor{ response, 1 };
	std::string result;
	if (!cursor.blob(result)) {
		error = "malformed window property response from XCMD helper";
		return false;
	}
	found = result == "true";
	return true;
}

bool XcmdClient::getWindowProperty(const std::string &title, const std::string &property,
		std::string &value, bool &found, std::string &error) {
	found = false;
	value.clear();
	Bytes request{ kWindowProp };
	request.push_back(0);
	putBlob(request, title);
	putBlob(request, property);
	putBlob(request, std::string());
	Bytes response;
	if (!exchange(request, response, error)) {
		stop();
		return false;
	}
	if (response.empty() || response[0] != 0) {
		error = responseError(response);
		return false;
	}
	Cursor cursor{ response, 1 };
	if (!cursor.blob(value)) {
		error = "malformed window property response from XCMD helper";
		return false;
	}
	found = true;
	return true;
}

bool XcmdClient::sendWindowEvent(const std::string &title, int16_t what, uint32_t message,
		uint32_t when, int16_t h, int16_t v, uint16_t modifiers, bool &captured,
		std::string &hitTitle, std::vector<std::string> &messages, std::string &error) {
	captured = false;
	hitTitle.clear();
	messages.clear();
	Bytes request{ kWindowEvent };
	putBlob(request, title);
	putU16(request, uint16_t(what));
	putU32(request, message);
	putU32(request, when);
	putU16(request, uint16_t(h));
	putU16(request, uint16_t(v));
	putU16(request, modifiers);
	Bytes response;
	if (!exchange(request, response, error)) {
		stop();
		return false;
	}
	if (response.empty() || response[0] != 0) {
		error = responseError(response);
		return false;
	}
	Cursor cursor{ response, 1 };
	uint8_t flag = 0;
	uint16_t count = 0;
	if (!cursor.u8(flag) || !cursor.blob(hitTitle) || !cursor.u16(count)) {
		error = "malformed window event response from XCMD helper";
		return false;
	}
	captured = flag != 0;
	for (uint16_t i = 0; i < count; i++) {
		std::string text;
		if (!cursor.blob(text)) {
			error = "malformed window event messages from XCMD helper";
			messages.clear();
			return false;
		}
		messages.push_back(std::move(text));
	}
	return true;
}

bool XcmdClient::screen(int &width, int &height, Bytes &rgb, bool &audioClear,
		Bytes &audio, std::string &error) {
	audioClear = false;
	audio.clear();
	Bytes request{ kGetScreen };
	Bytes response;
	if (!exchange(request, response, error)) {
		stop();
		return false;
	}
	if (response.empty() || response[0] != 0) {
		error = responseError(response);
		return false;
	}
	Cursor cursor{ response, 1 };
	uint16_t w = 0, h = 0;
	if (!cursor.u16(w) || !cursor.u16(h) || !cursor.blob(rgb)) {
		error = "malformed screen response from XCMD helper";
		return false;
	}
	if (cursor.at < response.size()) {
		uint8_t clear = 0;
		if (!cursor.u8(clear) || !cursor.blob(audio)) {
			error = "malformed audio response from XCMD helper";
			return false;
		}
		audioClear = clear != 0;
	}
	width = w;
	height = h;
	return true;
}

} // namespace zaccard
