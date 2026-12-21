#include "hypertalk.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <ctime>
#include <random>

namespace zaccard::hypertalk {

namespace {

/* MacRoman: ¬ (line continuation), ≠, ≤, ≥. */
constexpr uint8_t kContinuation = 0xC2, kNotEqual = 0xAD, kLessEqual = 0xB2, kGreaterEqual = 0xB3;
constexpr int kMaxDepth = 64;

std::string lower(std::string s) {
	for (char &c : s) {
		if (c >= 'A' && c <= 'Z') {
			c = char(c - 'A' + 'a');
		}
	}
	return s;
}

bool equalNoCase(const std::string &a, const std::string &b) {
	return lower(a) == lower(b);
}

bool isWordChar(uint8_t c) {
	return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_'
		|| (c >= 0x80 && c != kContinuation && c != kNotEqual && c != kLessEqual
			&& c != kGreaterEqual);
}

struct ScriptError {
	ScriptError(std::string m, int l = 0, std::string o = {})
		: message(std::move(m)), line(l), object(std::move(o)) {}
	std::string message;
	int line = 0;
	std::string object;
};

/* `exit to HyperCard`: unwinds every pending handler. */
struct ExitAll {};

[[noreturn]] void fail(const std::string &message) {
	throw ScriptError{ message };
}

std::string quoted(const std::string &s) {
	return "\"" + s + "\"";
}

} // namespace

/* ---- tokens --------------------------------------------------------- */

std::vector<Token> tokenize(const std::string &s) {
	std::vector<Token> out;
	int line = 1;
	auto push = [&](Token::Kind kind, std::string text) {
		Token t;
		t.kind = kind;
		t.lower = lower(text);
		t.text = std::move(text);
		t.line = line;
		out.push_back(std::move(t));
	};
	size_t i = 0;
	while (i < s.size()) {
		const uint8_t c = uint8_t(s[i]);
		if (c == ' ' || c == '\t') {
			i++;
		} else if (c == '\r' || c == '\n') {
			push(Token::Newline, "\r");
			i += (c == '\r' && i + 1 < s.size() && s[i + 1] == '\n') ? 2 : 1;
			line++;
		} else if (c == '-' && i + 1 < s.size() && s[i + 1] == '-') {
			while (i < s.size() && s[i] != '\r' && s[i] != '\n') {
				i++;
			}
		} else if (c == kContinuation) {
			/* ¬ joins this line to the next.  Apple's stacks often put a
			 * comment after it ("¬ -- Æ"), which HyperCard ignored. */
			i++;
			while (i < s.size() && (s[i] == ' ' || s[i] == '\t')) {
				i++;
			}
			if (i + 1 < s.size() && s[i] == '-' && s[i + 1] == '-') {
				while (i < s.size() && s[i] != '\r' && s[i] != '\n') i++;
			}
			if (i < s.size() && (s[i] == '\r' || s[i] == '\n')) {
				i += (s[i] == '\r' && i + 1 < s.size() && s[i + 1] == '\n') ? 2 : 1;
				line++;
			}
		} else if (c == '"') {
			size_t j = i + 1;
			while (j < s.size() && s[j] != '"' && s[j] != '\r' && s[j] != '\n') {
				j++;
			}
			push(Token::String, s.substr(i + 1, j - i - 1));
			i = (j < s.size() && s[j] == '"') ? j + 1 : j;
		} else if ((c >= '0' && c <= '9')
				|| (c == '.' && i + 1 < s.size() && s[i + 1] >= '0' && s[i + 1] <= '9')) {
			size_t j = i;
			while (j < s.size() && s[j] >= '0' && s[j] <= '9') {
				j++;
			}
			if (j < s.size() && s[j] == '.') {
				j++;
				while (j < s.size() && s[j] >= '0' && s[j] <= '9') {
					j++;
				}
			}
			if (j < s.size() && isWordChar(uint8_t(s[j]))) {
				/* "3D", "2nd": a word that starts with digits */
				while (j < s.size() && isWordChar(uint8_t(s[j]))) {
					j++;
				}
				push(Token::Word, s.substr(i, j - i));
			} else {
				push(Token::Number, s.substr(i, j - i));
			}
			i = j;
		} else if (isWordChar(c)) {
			size_t j = i;
			while (j < s.size() && isWordChar(uint8_t(s[j]))) {
				j++;
			}
			push(Token::Word, s.substr(i, j - i));
			i = j;
		} else {
			static const char *pairs[] = { "<=", ">=", "<>", "&&" };
			bool matched = false;
			for (const char *p : pairs) {
				if (s.compare(i, 2, p) == 0) {
					push(Token::Op, p);
					i += 2;
					matched = true;
					break;
				}
			}
			if (!matched) {
				std::string op(1, char(c));
				if (c == kNotEqual) op = "<>";
				if (c == kLessEqual) op = "<=";
				if (c == kGreaterEqual) op = ">=";
				push(Token::Op, op);
				i++;
			}
		}
	}
	return out;
}

/* ---- compiling: handlers and block structure ------------------------- */

const Handler *Script::find(const std::string &name, bool function) const {
	for (const Handler &h : handlers) {
		if (h.function == function && h.name == name) {
			return &h;
		}
	}
	return nullptr;
}

namespace {

struct Line {
	int number = 0;
	std::vector<Token> tokens;
	bool starts(const char *a, const char *b = nullptr) const {
		if (tokens.empty() || tokens[0].lower != a) {
			return false;
		}
		return !b || (tokens.size() > 1 && tokens[1].lower == b);
	}
};

struct BlockParser {
	std::vector<Line> lines;
	size_t next = 0;

	[[noreturn]] void error(const std::string &message, int line) {
		throw ScriptError{ message, line };
	}

	std::vector<Token> rest(const std::vector<Token> &tokens, size_t from) {
		return std::vector<Token>(tokens.begin() + long(std::min(from, tokens.size())), tokens.end());
	}

	/* Statements up to (not including) a line starting with "end" or "else". */
	std::vector<Stmt> block() {
		std::vector<Stmt> out;
		while (next < lines.size()) {
			const Line &line = lines[next];
			if (line.starts("end") || line.starts("else")) {
				break;
			}
			next++;
			out.push_back(statement(line.tokens, line.number));
		}
		return out;
	}

	void expectEnd(const char *what, int line) {
		if (next >= lines.size() || !lines[next].starts("end", what)) {
			error(std::string("Expected \"end ") + what + "\".", line);
		}
		next++;
	}

	Stmt statement(const std::vector<Token> &tokens, int lineNumber) {
		Stmt stmt;
		stmt.line = lineNumber;
		if (tokens.empty()) {
			return stmt;
		}
		if (tokens[0].lower == "if") {
			return ifStatement(tokens, lineNumber);
		}
		if (tokens[0].lower == "repeat") {
			stmt.kind = Stmt::Repeat;
			stmt.tokens = rest(tokens, 1);
			stmt.body = block();
			expectEnd("repeat", lineNumber);
			return stmt;
		}
		stmt.tokens = tokens;
		return stmt;
	}

	Stmt ifStatement(const std::vector<Token> &tokens, int lineNumber) {
		Stmt stmt;
		stmt.kind = Stmt::If;
		stmt.line = lineNumber;
		size_t then = 1;
		while (then < tokens.size() && tokens[then].lower != "then") {
			then++;
		}
		stmt.tokens = std::vector<Token>(tokens.begin() + 1, tokens.begin() + long(then));
		std::vector<Token> thenRest;
		if (then < tokens.size()) {
			thenRest = rest(tokens, then + 1);
		} else if (next < lines.size() && lines[next].starts("then")) {
			thenRest = rest(lines[next].tokens, 1);
			next++;
		} else {
			error("Expected \"then\".", lineNumber);
		}
		if (!thenRest.empty()) {
			stmt.body.push_back(statement(thenRest, lineNumber));
			if (next < lines.size() && lines[next].starts("else")) {
				const Line &line = lines[next++];
				elseClause(stmt, rest(line.tokens, 1), line.number);
			}
			return stmt;
		}
		stmt.body = block();
		if (next < lines.size() && lines[next].starts("end", "if")) {
			next++;
			return stmt;
		}
		if (next < lines.size() && lines[next].starts("else")) {
			const Line &line = lines[next++];
			elseClause(stmt, rest(line.tokens, 1), line.number);
			return stmt;
		}
		error("Expected \"end if\".", lineNumber);
	}

	void elseClause(Stmt &stmt, const std::vector<Token> &tokens, int lineNumber) {
		if (!tokens.empty()) {
			stmt.elseBody.push_back(statement(tokens, lineNumber));
			return;
		}
		stmt.elseBody = block();
		expectEnd("if", lineNumber);
	}
};

} // namespace

Script compile(const std::string &text) {
	Script script;
	script.source = text;
	BlockParser bp;
	Line current;
	for (Token &t : tokenize(text)) {
		if (t.kind == Token::Newline) {
			if (!current.tokens.empty()) {
				bp.lines.push_back(std::move(current));
			}
			current = Line();
			continue;
		}
		if (current.tokens.empty()) {
			current.number = t.line;
		}
		current.tokens.push_back(std::move(t));
	}
	if (!current.tokens.empty()) {
		bp.lines.push_back(std::move(current));
	}
	try {
		while (bp.next < bp.lines.size()) {
			const Line &line = bp.lines[bp.next++];
			const bool function = line.starts("function");
			if (!line.starts("on") && !function) {
				continue; /* HyperCard ignored text between handlers */
			}
			if (line.tokens.size() < 2 || line.tokens[1].kind != Token::Word) {
				bp.error("Expected a handler name after \"" + line.tokens[0].text + "\".", line.number);
			}
			Handler handler;
			handler.function = function;
			handler.name = line.tokens[1].lower;
			handler.line = line.number;
			for (size_t i = 2; i < line.tokens.size(); i++) {
				if (line.tokens[i].kind == Token::Word) {
					handler.params.push_back(line.tokens[i].lower);
				}
			}
			handler.body = bp.block();
			if (bp.next >= bp.lines.size() || !bp.lines[bp.next].starts("end")) {
				bp.error("Expected \"end " + line.tokens[1].text + "\".", line.number);
			}
			const Line &end = bp.lines[bp.next];
			if (end.tokens.size() < 2 || end.tokens[1].lower != handler.name) {
				bp.error("Expected \"end " + line.tokens[1].text + "\".", end.number);
			}
			bp.next++;
			script.handlers.push_back(std::move(handler));
		}
	} catch (const ScriptError &e) {
		script.error = e.message;
		script.errorLine = e.line;
	}
	return script;
}

/* ---- values ------------------------------------------------------------ */

std::string formatNumber(double v) {
	if (std::isnan(v)) {
		return "NAN";
	}
	if (std::isinf(v)) {
		return v < 0 ? "-INF" : "INF";
	}
	char buf[64];
	if (v == std::floor(v) && std::fabs(v) < 1e15) {
		snprintf(buf, sizeof buf, "%.0f", v == 0 ? 0.0 : v);
		return buf;
	}
	snprintf(buf, sizeof buf, "%.6f", v);
	std::string s = buf;
	while (!s.empty() && s.back() == '0') {
		s.pop_back();
	}
	if (!s.empty() && s.back() == '.') {
		s.pop_back();
	}
	return s;
}

bool toNumber(const std::string &text, double &value) {
	size_t i = 0, end = text.size();
	while (i < end && (text[i] == ' ' || text[i] == '\t')) i++;
	while (end > i && (text[end - 1] == ' ' || text[end - 1] == '\t')) end--;
	if (i == end) {
		return false;
	}
	size_t j = i;
	if (text[j] == '-' || text[j] == '+') j++;
	bool digits = false;
	while (j < end && text[j] >= '0' && text[j] <= '9') { j++; digits = true; }
	if (j < end && text[j] == '.') {
		j++;
		while (j < end && text[j] >= '0' && text[j] <= '9') { j++; digits = true; }
	}
	if (!digits || j != end) {
		return false;
	}
	value = std::strtod(text.substr(i, end - i).c_str(), nullptr);
	return true;
}

/* ---- chunks ------------------------------------------------------------ */

namespace {

bool isWordSpace(char c) {
	return c == ' ' || c == '\t' || c == '\r' || c == '\n';
}

/* [start, end) of every chunk. */
std::vector<std::pair<size_t, size_t>> chunkRanges(const std::string &text, ChunkType type, char delimiter) {
	std::vector<std::pair<size_t, size_t>> ranges;
	switch (type) {
	case ChunkType::Char:
		for (size_t i = 0; i < text.size(); i++) {
			ranges.push_back({ i, i + 1 });
		}
		break;
	case ChunkType::Word: {
		size_t i = 0;
		while (i < text.size()) {
			while (i < text.size() && isWordSpace(text[i])) i++;
			if (i >= text.size()) break;
			const size_t start = i;
			if (text[i] == '"') {
				/* A quoted name is one word even when it contains
				 * spaces: word 2 of stack "…:More Stacks:…". */
				i++;
				while (i < text.size() && text[i] != '"') i++;
				if (i < text.size()) i++;
			} else {
				while (i < text.size() && !isWordSpace(text[i])) i++;
			}
			ranges.push_back({ start, i });
		}
		break;
	}
	case ChunkType::Item:
	case ChunkType::Line: {
		const char d = type == ChunkType::Line ? '\r' : delimiter;
		if (text.empty()) break;
		size_t start = 0;
		for (size_t i = 0; i <= text.size(); i++) {
			if (i == text.size() || text[i] == d) {
				if (i == text.size() && start == text.size() && !ranges.empty()) {
					break; /* a trailing delimiter doesn't make an empty last chunk */
				}
				ranges.push_back({ start, i });
				start = i + 1;
			}
		}
		break;
	}
	}
	return ranges;
}

} // namespace

int chunkCount(const std::string &text, ChunkType type, char delimiter) {
	return int(chunkRanges(text, type, delimiter).size());
}

std::string chunkGet(const std::string &text, ChunkType type, int from, int to, char delimiter) {
	const auto ranges = chunkRanges(text, type, delimiter);
	const int count = int(ranges.size());
	if (to < from) to = from;
	if (from < 1) from = 1;
	if (to > count) to = count;
	if (from > count || to < 1) {
		return {};
	}
	const size_t start = ranges[size_t(from - 1)].first, end = ranges[size_t(to - 1)].second;
	return text.substr(start, end - start);
}

std::string chunkPut(const std::string &text, ChunkType type, int from, int to,
		const std::string &value, int mode, char delimiter) {
	auto ranges = chunkRanges(text, type, delimiter);
	int count = int(ranges.size());
	if (to < from) to = from;
	if (from < 1) from = to = 1;
	std::string base = text;
	if (from > count) {
		if (type == ChunkType::Item || type == ChunkType::Line) {
			const char d = type == ChunkType::Line ? '\r' : delimiter;
			/* "a," still has one item: its trailing delimiter is reused. */
			const bool trailing = !base.empty() && base.back() == d;
			const int pad = from - std::max(count, 1) - (trailing ? 1 : 0);
			base.append(size_t(std::max(pad, 0)), d);
			if (base.empty() && from == 1) {
				return value;
			}
			return base + value;
		}
		return mode == 2 ? base + value : base + value;
	}
	if (to > count) to = count;
	const size_t start = ranges[size_t(from - 1)].first, end = ranges[size_t(to - 1)].second;
	if (mode == 1) {
		return base.substr(0, end) + value + base.substr(end);
	}
	if (mode == 2) {
		return base.substr(0, start) + value + base.substr(start);
	}
	return base.substr(0, start) + value + base.substr(end);
}

std::string chunkDelete(const std::string &text, ChunkType type, int from, int to,
		char delimiter) {
	const auto ranges = chunkRanges(text, type, delimiter);
	const int count = int(ranges.size());
	if (count <= 0 || from < 1 || from > count) {
		return text;
	}
	if (to < from) to = from;
	if (to > count) to = count;
	size_t start = ranges[size_t(from - 1)].first;
	size_t end = ranges[size_t(to - 1)].second;
	if (type == ChunkType::Char) {
		return text.substr(0, start) + text.substr(end);
	}
	const auto separator = [&](char c) {
		if (type == ChunkType::Item) return c == delimiter;
		if (type == ChunkType::Line) return c == '\r' || c == '\n';
		return isWordSpace(c);
	};
	/* Removing a chunk also removes the delimiter that joined it to its
	 * neighbour, so getStackPath's delete word/delete last item leaves the
	 * path without a stray leading quote or trailing colon. */
	if (end < text.size() && separator(text[end])) {
		end++;
	} else if (start > 0 && separator(text[start - 1])) {
		start--;
	}
	return text.substr(0, start) + text.substr(end);
}

std::string ObjectRef::key() const {
	return std::to_string(stackWindow) + ":" + std::to_string(int(kind))
		+ (backgroundPart ? "b" : "c") + std::to_string(layerId) + ":"
		+ std::to_string(partId);
}

/* HyperCard globals belong to the application, not to one stack window. */
static std::map<std::string, std::string> &sharedGlobals() {
	static std::map<std::string, std::string> globals;
	return globals;
}

/* `push card` / `pop card` are also application-wide, so Help opened from
 * Wonder can pop back to the card that was pushed before the stack changed. */
static std::vector<ObjectRef> &sharedPushedCards() {
	static std::vector<ObjectRef> cards;
	return cards;
}

/* ---- the interpreter --------------------------------------------------- */

namespace {

enum class Flow { Normal, ExitRepeat, NextRepeat, ExitHandler, Pass, Return };

struct Frame {
	ObjectRef me, target;
	std::map<std::string, std::string> locals;
	std::set<std::string> globals;
	std::vector<std::string> params;
	std::string handler;
	std::string scriptText;
	std::string returnValue;
	int line = 0;
	/* "the mouseClick" is true once for a click that happened while this
	 * handler was running; a click before the handler doesn't count. */
	unsigned long clickSeen = 0;
	std::vector<VisualEffect> visualEffects;
};

struct Cursor {
	const std::vector<Token> &t;
	size_t pos = 0;
	bool atEnd() const { return pos >= t.size(); }
	const Token *peek(size_t ahead = 0) const { return pos + ahead < t.size() ? &t[pos + ahead] : nullptr; }
	bool is(const char *word, size_t ahead = 0) const {
		const Token *k = peek(ahead);
		return k && (k->kind == Token::Word || k->kind == Token::Op) && k->lower == word;
	}
	bool isAny(std::initializer_list<const char *> words, size_t ahead = 0) const {
		for (const char *w : words) {
			if (is(w, ahead)) return true;
		}
		return false;
	}
	bool accept(const char *word) {
		if (is(word)) {
			pos++;
			return true;
		}
		return false;
	}
	const Token &take() {
		if (atEnd()) fail("Expected more here.");
		return t[pos++];
	}
	void expect(const char *word, const std::string &message) {
		if (!accept(word)) fail(message);
	}
};

/* A chunk as written: numbers, or last/middle/any (resolved per text). */
struct ChunkSpec {
	ChunkType type = ChunkType::Char;
	enum { Number, Last, Middle, Any } from = Number;
	int fromN = 1, toN = 0; /* toN 0: same as from */
};

struct Container {
	enum Kind { Variable, Part, Msg, Menu } kind = Variable;
	std::string var;
	ObjectRef part;
	std::string menu;
	std::string menuMessages;
	std::vector<ChunkSpec> chunks; /* outermost last */
};

uint32_t askPasswordHash(const std::string &password) {
	const std::string data = lower(password);
	if (data.empty()) return 0x42696C6Cu; /* 'Bill' */
	uint32_t hash = 0;
	uint32_t seed = uint32_t(uint8_t(data[0]) + data.size());
	for (char raw : data) {
		const uint8_t byte = uint8_t(raw);
		for (int mask = 0x80; mask != 0; mask >>= 1) {
			uint64_t next = uint64_t(seed) * 0x41A7u;
			while (next >= 0x80000000u) {
				next = (next & 0x7FFFFFFFu) + (next >> 31);
			}
			seed = next == 0x7FFFFFFFu ? 0u : uint32_t(next);
			if (byte & mask) hash += seed;
		}
	}
	return hash;
}

std::mt19937 &rng() {
	static std::mt19937 r(unsigned(time(nullptr)));
	return r;
}

const char *const kOrdinals[] = { "first", "second", "third", "fourth", "fifth", "sixth",
	"seventh", "eighth", "ninth", "tenth" };

int ordinalNumber(const std::string &w) {
	for (int i = 0; i < 10; i++) {
		if (w == kOrdinals[i]) return i + 1;
	}
	return 0;
}

bool chunkTypeWord(const std::string &w, ChunkType &type, bool plural) {
	if (plural) {
		if (w == "chars" || w == "characters") { type = ChunkType::Char; return true; }
		if (w == "words") { type = ChunkType::Word; return true; }
		if (w == "items") { type = ChunkType::Item; return true; }
		if (w == "lines") { type = ChunkType::Line; return true; }
		return false;
	}
	if (w == "char" || w == "character") { type = ChunkType::Char; return true; }
	if (w == "word") { type = ChunkType::Word; return true; }
	if (w == "item") { type = ChunkType::Item; return true; }
	if (w == "line") { type = ChunkType::Line; return true; }
	return false;
}

/* ---- dates and times for convert ---- */

enum class DateStyle { Auto, Short, Long, Abbr };
enum class TimeStyle { Auto, Short, Long };

struct DateTimeValue {
	int year = 1904, month = 1, day = 1;
	int hour = 0, minute = 0, second = 0;
};

struct FormatSpec {
	bool hasDate = false, hasTime = false;
	bool seconds = false, dateItems = false;
	DateStyle dateStyle = DateStyle::Short;
	TimeStyle timeStyle = TimeStyle::Short;
	/* Bare `from date` accepts any of HyperCard's textual date forms. */
	bool dateAutoInput = false;
};

constexpr double kMacEpochOffset = 2082844800.0; /* Jan 1 1904 to Jan 1 1970 */

bool isLeapYear(int year) {
	return (year % 4 == 0 && year % 100 != 0) || year % 400 == 0;
}

int daysInMonth(int year, int month) {
	static const int days[] = { 31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31 };
	if (month < 1 || month > 12) return 0;
	return month == 2 && isLeapYear(year) ? 29 : days[month - 1];
}

/* 0 = Sunday ... 6 = Saturday; works for every Gregorian year. */
int weekdayOf(const DateTimeValue &v) {
	static const int shift[] = { 0, 3, 2, 5, 0, 3, 5, 1, 4, 6, 2, 4 };
	int y = v.year;
	if (v.month < 3) y--;
	const int w = (y + y / 4 - y / 100 + y / 400 + shift[v.month - 1] + v.day) % 7;
	return w < 0 ? w + 7 : w;
}

bool validDateTime(const DateTimeValue &v, bool textFormat) {
	if (v.year < (textFormat ? 1000 : 1) || v.year > 9999) return false;
	if (v.month < 1 || v.month > 12) return false;
	if (v.day < 1 || v.day > daysInMonth(v.year, v.month)) return false;
	if (v.hour < 0 || v.hour > 23) return false;
	if (v.minute < 0 || v.minute > 59) return false;
	if (v.second < 0 || v.second > 59) return false;
	return true;
}

std::string trimWhitespace(std::string s) {
	size_t a = 0, b = s.size();
	while (a < b && (s[a] == ' ' || s[a] == '\t' || s[a] == '\r' || s[a] == '\n')) a++;
	while (b > a && (s[b - 1] == ' ' || s[b - 1] == '\t' || s[b - 1] == '\r'
			|| s[b - 1] == '\n')) b--;
	return s.substr(a, b - a);
}

bool parseDigits(const std::string &s, int &out) {
	if (s.empty() || s.size() > 9) return false;
	long value = 0;
	for (char c : s) {
		if (c < '0' || c > '9') return false;
		value = value * 10 + (c - '0');
	}
	out = int(value);
	return true;
}

int expandTwoDigitYear(int year) {
	/* Macintosh dates run 1904-2040, so 00-40 are 2000-2040 and 41-99
	 * stay in the 1900s. */
	return year <= 40 ? 2000 + year : 1900 + year;
}

const char *const kMonthNames[] = { "January", "February", "March", "April", "May", "June",
	"July", "August", "September", "October", "November", "December" };
const char *const kMonthAbbr[] = { "Jan", "Feb", "Mar", "Apr", "May", "Jun",
	"Jul", "Aug", "Sep", "Oct", "Nov", "Dec" };
const char *const kWeekdayNames[] = { "Sunday", "Monday", "Tuesday", "Wednesday", "Thursday",
	"Friday", "Saturday" };
const char *const kWeekdayAbbr[] = { "Sun", "Mon", "Tue", "Wed", "Thu", "Fri", "Sat" };

int monthFromName(const std::string &word) {
	const std::string w = lower(word);
	for (int i = 0; i < 12; i++) {
		if (w == lower(kMonthNames[i]) || w == lower(kMonthAbbr[i]))
			return i + 1;
	}
	if (w == "sept") return 9;
	return 0;
}

int weekdayFromName(const std::string &word) {
	const std::string w = lower(word);
	for (int i = 0; i < 7; i++) {
		if (w == lower(kWeekdayNames[i]) || w == lower(kWeekdayAbbr[i]))
			return i;
	}
	if (w == "tues") return 2;
	if (w == "thur" || w == "thurs") return 4;
	return -1;
}

/* [weekday,] monthName day[,] year, with abbreviations accepted. */
bool parseNamedDate(const std::string &raw, DateTimeValue &out) {
	std::string spaced;
	for (char c : raw) {
		if (c == ',' || c == ' ' || c == '\t') {
			if (!spaced.empty() && spaced.back() != ' ') spaced += ' ';
		} else {
			spaced += c;
		}
	}
	spaced = trimWhitespace(spaced);
	std::vector<std::string> tokens;
	size_t start = 0;
	for (size_t i = 0; i <= spaced.size(); i++) {
		if (i == spaced.size() || spaced[i] == ' ') {
			if (i > start) tokens.push_back(spaced.substr(start, i - start));
			start = i + 1;
		}
	}
	if (tokens.size() < 3 || tokens.size() > 4) return false;
	size_t at = 0;
	int expectedWeekday = -1;
	if (tokens.size() == 4) {
		expectedWeekday = weekdayFromName(tokens[0]);
		if (expectedWeekday < 0) return false;
		at = 1;
	}
	const int month = monthFromName(tokens[at]);
	if (!month) return false;
	int day = 0, yearNumber = 0;
	if (!parseDigits(tokens[at + 1], day)) return false;
	if (!parseDigits(tokens[at + 2], yearNumber)) return false;
	const size_t yearDigits = tokens[at + 2].size();
	if (yearDigits != 2 && yearDigits != 4) return false;
	const int year = yearDigits == 2 ? expandTwoDigitYear(yearNumber) : yearNumber;
	DateTimeValue v;
	v.year = year;
	v.month = month;
	v.day = day;
	if (!validDateTime(v, true)) return false;
	if (expectedWeekday >= 0 && weekdayOf(v) != expectedWeekday) return false;
	out = v;
	return true;
}

/* month/day/year or month-day-year. */
bool parseNumericDate(const std::string &raw, DateTimeValue &out) {
	const std::string s = trimWhitespace(raw);
	char sep = 0;
	if (s.find('/') != std::string::npos) sep = '/';
	else if (s.find('-') != std::string::npos) sep = '-';
	else return false;
	std::vector<std::string> parts;
	size_t start = 0;
	for (size_t i = 0; i <= s.size(); i++) {
		if (i == s.size() || s[i] == sep) {
			parts.push_back(trimWhitespace(s.substr(start, i - start)));
			start = i + 1;
		}
	}
	if (parts.size() != 3) return false;
	int month = 0, day = 0, yearNumber = 0;
	if (!parseDigits(parts[0], month) || !parseDigits(parts[1], day)
			|| !parseDigits(parts[2], yearNumber)) return false;
	if (parts[0].size() > 2 || parts[1].size() > 2) return false;
	const size_t yearDigits = parts[2].size();
	if (yearDigits != 2 && yearDigits != 4) return false;
	DateTimeValue v;
	v.year = yearDigits == 2 ? expandTwoDigitYear(yearNumber) : yearNumber;
	v.month = month;
	v.day = day;
	if (!validDateTime(v, true)) return false;
	out = v;
	return true;
}

/* hour:minute[:second] [am|pm] (a.m./p.m. accepted too). */
bool parseTimeText(const std::string &raw, DateTimeValue &out) {
	std::string s = trimWhitespace(raw);
	std::string l = lower(s);
	int ampm = -1;
	auto stripSuffix = [&](const char *suffix) {
		const size_t n = std::strlen(suffix);
		if (l.size() < n || l.compare(l.size() - n, n, suffix) != 0) return false;
		s.resize(s.size() - n);
		return true;
	};
	if (stripSuffix("a.m.")) ampm = 0;
	else if (stripSuffix("p.m.")) ampm = 1;
	else if (stripSuffix("am")) ampm = 0;
	else if (stripSuffix("pm")) ampm = 1;
	s = trimWhitespace(s);
	if (s.empty()) return false;
	std::vector<std::string> parts;
	size_t start = 0;
	for (size_t i = 0; i <= s.size(); i++) {
		if (i == s.size() || s[i] == ':') {
			parts.push_back(trimWhitespace(s.substr(start, i - start)));
			start = i + 1;
		}
	}
	if (parts.size() != 2 && parts.size() != 3) return false;
	int hour = 0, minute = 0, second = 0;
	if (!parseDigits(parts[0], hour) || !parseDigits(parts[1], minute)) return false;
	if (parts.size() == 3 && !parseDigits(parts[2], second)) return false;
	if (minute > 59 || second > 59) return false;
	if (ampm >= 0) {
		if (hour < 1 || hour > 12) return false;
		if (ampm == 0) hour = hour == 12 ? 0 : hour;
		else hour = hour == 12 ? 12 : hour + 12;
	} else if (hour < 0 || hour > 23) {
		return false;
	}
	DateTimeValue v; /* time alone belongs to Jan 1, 1904 */
	v.hour = hour;
	v.minute = minute;
	v.second = second;
	out = v;
	return true;
}

/* year,month,day[,hour,minute,second[,dayOfWeek]]; 1 = Sunday. */
bool parseDateItems(const std::string &raw, DateTimeValue &out) {
	std::vector<std::string> parts;
	size_t start = 0;
	for (size_t i = 0; i <= raw.size(); i++) {
		if (i == raw.size() || raw[i] == ',') {
			parts.push_back(trimWhitespace(raw.substr(start, i - start)));
			start = i + 1;
		}
	}
	if (parts.size() < 3 || parts.size() > 7) return false;
	std::vector<int> values;
	for (const std::string &part : parts) {
		double number = 0;
		if (!toNumber(part, number) || !std::isfinite(number) || number != std::floor(number)
				|| number < 0 || number > 100000) return false;
		values.push_back(int(number));
	}
	DateTimeValue v;
	v.year = values[0];
	v.month = values[1];
	v.day = values[2];
	if (values.size() > 3) v.hour = values[3];
	if (values.size() > 4) v.minute = values[4];
	if (values.size() > 5) v.second = values[5];
	if (!validDateTime(v, false)) return false;
	if (values.size() == 7) {
		if (values[6] < 1 || values[6] > 7) return false;
		if (values[6] != weekdayOf(v) + 1) return false;
	}
	out = v;
	return true;
}

bool fromUnixSeconds(long long seconds, DateTimeValue &out) {
	time_t t = time_t(seconds);
	struct tm tm;
	if (!localtime_r(&t, &tm)) return false;
	DateTimeValue v;
	v.year = tm.tm_year + 1900;
	v.month = tm.tm_mon + 1;
	v.day = tm.tm_mday;
	v.hour = tm.tm_hour;
	v.minute = tm.tm_min;
	v.second = tm.tm_sec;
	if (!validDateTime(v, false)) return false;
	out = v;
	return true;
}

bool toUnixSeconds(const DateTimeValue &v, long long &out) {
	struct tm tm = {};
	tm.tm_year = v.year - 1900;
	tm.tm_mon = v.month - 1;
	tm.tm_mday = v.day;
	tm.tm_hour = v.hour;
	tm.tm_min = v.minute;
	tm.tm_sec = v.second;
	tm.tm_isdst = -1;
	const time_t t = mktime(&tm);
	struct tm checkTM = {};
	if (!localtime_r(&t, &checkTM)) return false;
	if (checkTM.tm_year != v.year - 1900 || checkTM.tm_mon != v.month - 1
			|| checkTM.tm_mday != v.day || checkTM.tm_hour != v.hour
			|| checkTM.tm_min != v.minute || checkTM.tm_sec != v.second) return false;
	out = (long long)t;
	return true;
}

bool parseSeconds(const std::string &raw, DateTimeValue &out) {
	double n = 0;
	if (!toNumber(raw, n) || !std::isfinite(n) || n < -1e12 || n > 1e12) return false;
	const double unixSeconds = std::floor(n) - kMacEpochOffset;
	if (unixSeconds < -6.3e10 || unixSeconds > 2.6e11) return false;
	return fromUnixSeconds((long long)unixSeconds, out);
}

bool parseDateByStyle(const std::string &text, const FormatSpec &spec, DateTimeValue &out) {
	if (spec.dateAutoInput) return parseNamedDate(text, out) || parseNumericDate(text, out);
	if (spec.dateStyle == DateStyle::Short) return parseNumericDate(text, out);
	return parseNamedDate(text, out);
}

bool parseCombinedText(const std::string &raw, const FormatSpec &spec, DateTimeValue &out) {
	for (size_t i = 0; i < raw.size(); i++) {
		if (raw[i] != ' ' && raw[i] != '\t') continue;
		const std::string left = trimWhitespace(raw.substr(0, i));
		std::string right = trimWhitespace(raw.substr(i + 1));
		if (left.empty() || right.empty()) continue;
		if (right[0] == ',') right = trimWhitespace(right.substr(1));
		DateTimeValue date, time;
		if (!parseDateByStyle(left, spec, date)) continue;
		if (!parseTimeText(right, time)) continue;
		date.hour = time.hour;
		date.minute = time.minute;
		date.second = time.second;
		out = date;
		return true;
	}
	return false;
}

bool parseAutoDateTime(const std::string &raw, DateTimeValue &out) {
	const std::string s = trimWhitespace(raw);
	if (s.empty()) return false;
	if (s.find(',') != std::string::npos && parseDateItems(s, out)) return true;
	FormatSpec combined;
	combined.hasDate = combined.hasTime = true;
	combined.dateAutoInput = true;
	if (parseCombinedText(s, combined, out)) return true;
	if (parseNamedDate(s, out) || parseNumericDate(s, out)) return true;
	if (parseTimeText(s, out)) return true;
	return parseSeconds(s, out);
}

bool parseSourceDateTime(const std::string &text, const FormatSpec &fmt, DateTimeValue &out) {
	if (fmt.seconds) return parseSeconds(text, out);
	if (fmt.dateItems) return parseDateItems(text, out);
	if (fmt.hasDate && fmt.hasTime) return parseCombinedText(text, fmt, out);
	if (fmt.hasDate) return parseDateByStyle(text, fmt, out);
	if (fmt.hasTime) return parseTimeText(text, out);
	return false;
}

std::string formatShortDateValue(const DateTimeValue &v) {
	char buf[32];
	snprintf(buf, sizeof buf, "%d/%d/%02d", v.month, v.day, v.year % 100);
	return buf;
}

std::string formatDateValue(const DateTimeValue &v, DateStyle style) {
	const int wd = weekdayOf(v);
	if (style == DateStyle::Long) {
		return std::string(kWeekdayNames[wd]) + ", " + kMonthNames[v.month - 1] + " "
			+ std::to_string(v.day) + ", " + std::to_string(v.year);
	}
	if (style == DateStyle::Abbr) {
		return std::string(kWeekdayAbbr[wd]) + ", " + kMonthAbbr[v.month - 1] + " "
			+ std::to_string(v.day) + ", " + std::to_string(v.year);
	}
	return formatShortDateValue(v);
}

std::string formatTimeValue(const DateTimeValue &v, TimeStyle style) {
	const int hour = v.hour % 12 == 0 ? 12 : v.hour % 12;
	char buf[32];
	if (style == TimeStyle::Long) {
		snprintf(buf, sizeof buf, "%d:%02d:%02d %s", hour, v.minute, v.second,
			v.hour < 12 ? "AM" : "PM");
	} else {
		snprintf(buf, sizeof buf, "%d:%02d %s", hour, v.minute, v.hour < 12 ? "AM" : "PM");
	}
	return buf;
}

std::string formatDateItemsValue(const DateTimeValue &v) {
	return std::to_string(v.year) + "," + std::to_string(v.month) + ","
		+ std::to_string(v.day) + "," + std::to_string(v.hour) + ","
		+ std::to_string(v.minute) + "," + std::to_string(v.second) + ","
		+ std::to_string(weekdayOf(v) + 1);
}

bool formatDateTime(const DateTimeValue &v, const FormatSpec &fmt, std::string &out) {
	if (fmt.seconds) {
		long long unixSeconds = 0;
		if (!toUnixSeconds(v, unixSeconds)) return false;
		out = formatNumber(double(unixSeconds) + kMacEpochOffset);
		return true;
	}
	if (fmt.dateItems) {
		out = formatDateItemsValue(v);
		return true;
	}
	if (!fmt.hasDate && !fmt.hasTime) return false;
	out.clear();
	if (fmt.hasDate) out += formatDateValue(v, fmt.dateStyle);
	if (fmt.hasTime) {
		if (!out.empty()) out += " ";
		out += formatTimeValue(v, fmt.timeStyle);
	}
	return true;
}

/* Commands HyperCard had that ZacCard doesn't do yet: an honest error,
 * not "Can't understand". */
const std::set<std::string> kUnsupportedCommands = {
	"create", "delete",
	"select", "play",
	"start",
	"stop",
};

const std::set<std::string> kBuiltinCommands = {
	"put", "get", "go", "answer", "ask", "beep", "add", "subtract", "multiply", "divide",
	"visual", "wait", "show", "hide", "set", "send", "push", "pop", "lock", "unlock", "do",
	"global", "exit", "pass", "return", "next", "save", "mark", "unmark", "edit", "debug",
	"help", "reset", "close", "sort", "find", "choose", "create", "delete", "domenu",
	"enable", "disable", "click", "drag", "type", "flash", "dial", "picture", "open", "read", "write", "convert",
	"keydown", "commandkeydown", "controlkey", "functionkey", "arrowkey",
	"enterinfield", "returninfield", "enterkey", "returnkey", "tabkey",
	"export", "import", "palette",
	"print", "copy", "run", "request", "reply",
	"addcolor", "addcolorpalette", "addcolormode", "addcolorclose",
	"opencolortools",
};

const std::set<std::string> kOneArgFunctions = {
	"length", "abs", "sqrt", "round", "trunc", "random", "chartonum", "numtochar", "value",
	"sin", "cos", "tan", "atan", "exp", "exp1", "exp2", "ln", "ln1", "log2", "param",
};

const std::set<std::string> kQuietGlobals = {
	"lockscreen", "lockrecent", "cursor", "userlevel", "dragspeed", "editbkgnd", "powerkeys",
	"textarrows", "blindtyping", "usermodify", "language", "numberformat", "tracedelay",
	"lockerrordialogs", "messagewatcher", "variablewatcher", "scripttextfont", "scripttextsize",
};

/* HyperTalk's word constants.  Bare words in handler arguments stay literal
 * ("newLink stack"), but these must still evaluate to their values so calls
 * like Pyramids' `DrawPictRes empty,"PrevDepressed",475,345` work. */
const std::map<std::string, std::string> &wordConstants() {
	static const std::map<std::string, std::string> constants = {
		{ "empty", "" }, { "return", "\r" }, { "space", " " }, { "tab", "\t" },
		{ "quote", "\"" }, { "comma", "," }, { "colon", ":" }, { "formfeed", "\f" },
		{ "linefeed", "\n" }, { "true", "true" }, { "false", "false" }, { "up", "up" },
		{ "down", "down" }, { "pi", "3.14159265358979323846" }, { "zero", "0" }, { "one", "1" },
		{ "two", "2" }, { "three", "3" }, { "four", "4" }, { "five", "5" }, { "six", "6" },
		{ "seven", "7" }, { "eight", "8" }, { "nine", "9" }, { "ten", "10" },
	};
	return constants;
}

} // namespace

struct Engine::Impl {
	Engine &e;
	Host &host;
	std::set<std::string> intercepting;

	explicit Impl(Engine &engine) : e(engine), host(engine.m_host) {}

	char delimiter() const { return e.m_itemDelimiter.empty() ? ',' : e.m_itemDelimiter[0]; }

	std::shared_ptr<Script> scriptFor(const ObjectRef &object) {
		const std::string text = host.script(object);
		if (text.empty()) {
			return nullptr;
		}
		auto &slot = e.m_scripts[object.key()];
		if (!slot.second || slot.first != text) {
			slot.first = text;
			slot.second = std::make_shared<Script>(compile(text));
		}
		return slot.second;
	}

	std::string objectName(const ObjectRef &object) {
		std::string name;
		if (!object.valid() || !host.property(object, "name", name)) {
			return {};
		}
		return name;
	}

	/* ---- message passing ---- */

	bool dispatch(ObjectRef object, const std::string &message, const std::vector<std::string> &args,
			bool function, const ObjectRef &target, std::string &value) {
		/* Old Apple Home stacks carry the MerryXmas virus, whose handler
		 * rewrites stack scripts. Never run it, and accept the message
		 * so the caller doesn't report an unknown command. */
		if (message == "merryxmas") {
			value.clear();
			return true;
		}
		int guard = 0;
		ObjectRef lastStack;
		ObjectRef first = object;
		const bool trace = host.tracingMessages();
		auto finish = [&](bool handled) {
			if (trace) host.traceMessage(first, message, args, function, handled);
			return handled;
		};
		while (object.valid() && guard++ < 16) {
			if (object.kind == ObjectRef::Kind::Stack) lastStack = object;
			if (auto script = scriptFor(object)) {
				const Handler *handler = script->find(message, function);
				if (!script->error.empty() && !handler) {
					throw ScriptError{ script->error, script->errorLine, objectName(object) };
				}
				if (handler) {
					Frame frame;
					frame.me = object;
					frame.target = target;
					frame.params = args;
					frame.handler = message;
					frame.scriptText = script->source;
					const Flow flow = run(*handler, frame);
					if (flow != Flow::Pass) {
						value = frame.returnValue;
						return finish(true);
					}
				}
			}
			object = host.parent(object);
		}
		/* Library stacks started with "start using" sit between the
		 * current stack and Home.  `usedStacks` is already in the
		 * stacksInUse order: the stack inserted most recently first. */
		for (const ObjectRef &library : host.usedStacks()) {
			if (!library.valid() || library.kind != ObjectRef::Kind::Stack) continue;
			if (first.kind == ObjectRef::Kind::Stack && first.stackWindow != 0
					&& first.stackWindow == library.stackWindow) {
				continue;
			}
			if (auto script = scriptFor(library)) {
				const Handler *handler = script->find(message, function);
				if (!script->error.empty() && !handler) {
					throw ScriptError{ script->error, script->errorLine, objectName(library) };
				}
				if (handler) {
					Frame frame;
					frame.me = library;
					frame.target = target;
					frame.params = args;
					frame.handler = message;
					frame.scriptText = script->source;
					const Flow flow = run(*handler, frame);
					if (flow != Flow::Pass) {
						value = frame.returnValue;
						return finish(true);
					}
				}
			}
		}
		/* HyperCard puts the Home stack at the bottom of every message
		 * path.  Pyramids keeps showPict, showText, show1Map and the
		 * slideshow helpers in its custom Home stack, invoked from cards
		 * in Wonder and other stacks. */
		const bool alreadyHome = first.kind == ObjectRef::Kind::Stack
			&& host.script(first) == host.stackScript("Home");
		if (!alreadyHome) {
			const std::string text = host.stackScript("Home");
			if (!text.empty()) {
				auto &slot = e.m_scripts["@home"];
				if (!slot.second || slot.first != text) {
					slot.first = text;
					slot.second = std::make_shared<Script>(compile(text));
				}
				if (slot.second) {
					const Handler *handler = slot.second->find(message, function);
					if (handler) {
						Frame frame;
						frame.me = lastStack.valid() ? lastStack : first;
						frame.target = target;
						frame.params = args;
						frame.handler = message;
						frame.scriptText = slot.second->source;
						const Flow flow = run(*handler, frame);
						if (flow != Flow::Pass) {
							value = frame.returnValue;
							return finish(true);
						}
					}
				}
			}
		}
		return finish(false);
	}

	void applyDebugAction(DebugAction action, int depth) {
		switch (action) {
		case DebugAction::Continue:
			e.m_debugStepping = false;
			e.m_debugTrace = false;
			break;
		case DebugAction::Step:
			e.m_debugStepping = true;
			e.m_debugTrace = false;
			e.m_debugStepDepth = depth;
			break;
		case DebugAction::Trace:
			e.m_debugStepping = true;
			e.m_debugTrace = true;
			e.m_debugStepDepth = depth;
			break;
		case DebugAction::Stop:
			e.m_debugStepping = false;
			e.m_debugTrace = false;
			fail("The script was stopped.");
		}
	}

	void debugPause(Frame &frame, const std::string &reason) {
		if (e.m_userLevel < 5) return;
		const DebugAction action = host.debugBreak(frame.me, frame.handler,
			frame.line, frame.scriptText, reason);
		applyDebugAction(action, e.m_depth);
	}

	Flow run(const Handler &handler, Frame &frame) {
		if (++e.m_depth > kMaxDepth) {
			e.m_depth--;
			throw ScriptError{ "Too much recursion.", handler.line, objectName(frame.me) };
		}
		frame.clickSeen = host.mouseClickCount();
		for (size_t i = 0; i < handler.params.size(); i++) {
			const std::string &param = handler.params[i];
			const std::string value = i < frame.params.size() ? frame.params[i] : std::string();
			frame.locals[param] = value;
			if (host.tracingVariables()) host.traceVariable(param, value, false);
		}
		Flow flow = Flow::Normal;
		try {
			flow = block(handler.body, frame);
		} catch (ScriptError &err) {
			e.m_depth--;
			if (err.object.empty()) {
				err.object = objectName(frame.me);
				err.line = frame.line;
			}
			throw;
		} catch (...) {
			e.m_depth--;
			throw;
		}
		e.m_depth--;
		return flow == Flow::Pass ? Flow::Pass : Flow::Normal;
	}

	Flow block(const std::vector<Stmt> &stmts, Frame &frame) {
		for (const Stmt &stmt : stmts) {
			const Flow flow = statement(stmt, frame);
			if (flow != Flow::Normal) {
				return flow;
			}
		}
		return Flow::Normal;
	}

	void step() {
		if (++e.m_steps > e.m_stepLimit) {
			fail("The script was stopped: it ran too long.");
		}
	}

	Flow statement(const Stmt &stmt, Frame &frame) {
		frame.line = stmt.line;
		if (e.m_debugStepping && e.m_userLevel >= 5
				&& (e.m_debugTrace || e.m_depth <= e.m_debugStepDepth)) {
			debugPause(frame, "step");
		}
		step();
		if (stmt.kind == Stmt::If) {
			Cursor c{ stmt.tokens };
			const bool cond = truth(expression(c, frame));
			if (!c.atEnd()) fail("Can't understand " + quoted(c.peek()->text) + " in the condition.");
			return block(cond ? stmt.body : stmt.elseBody, frame);
		}
		if (stmt.kind == Stmt::Repeat) {
			return repeat(stmt, frame);
		}
		if (stmt.tokens.empty()) {
			return Flow::Normal;
		}
		Cursor c{ stmt.tokens };
		return command(c, frame);
	}

	Flow repeat(const Stmt &stmt, Frame &frame) {
		Cursor c{ stmt.tokens };
		auto body = [&](Flow &out) {
			const Flow flow = block(stmt.body, frame);
			frame.line = stmt.line;
			if (flow == Flow::ExitRepeat) { out = Flow::Normal; return false; }
			if (flow == Flow::NextRepeat || flow == Flow::Normal) return true;
			out = flow;
			return false;
		};
		Flow out = Flow::Normal;
		if (c.atEnd() || c.accept("forever")) {
			while (true) {
				step();
				host.pumpEvents();
				if (!body(out)) return out;
			}
		}
		if (c.is("while") || c.is("until")) {
			const bool until = c.take().lower == "until";
			const size_t start = c.pos;
			while (true) {
				step();
				host.pumpEvents();
				c.pos = start;
				const bool cond = truth(expression(c, frame));
				if (cond == until) return Flow::Normal;
				if (!body(out)) return out;
			}
		}
		if (c.accept("with")) {
			const Token &var = c.take();
			if (var.kind != Token::Word) fail("Expected a variable name after \"repeat with\".");
			c.expect("=", "Expected \"=\" after \"repeat with " + var.text + "\".");
			const double from = number(expression(c, frame));
			const bool down = c.accept("down");
			c.expect("to", "Expected \"to\" here.");
			const double to = number(expression(c, frame));
			for (double i = from; down ? i >= to : i <= to; i += down ? -1 : 1) {
				step();
				host.pumpEvents();
				setVariable(frame, var.lower, formatNumber(i));
				if (!body(out)) return out;
			}
			return Flow::Normal;
		}
		c.accept("for");
		const double times = number(expression(c, frame));
		c.accept("times");
		for (long i = 0; i < long(times); i++) {
			step();
			host.pumpEvents();
			if (!body(out)) return out;
		}
		return Flow::Normal;
	}

	/* ---- variables and containers ---- */

	std::string *variable(Frame &frame, const std::string &name, bool create) {
		if (frame.globals.count(name)) {
			auto it = sharedGlobals().find(name);
			if (it == sharedGlobals().end()) {
				if (!create) return nullptr;
				it = sharedGlobals().emplace(name, "").first;
			}
			return &it->second;
		}
		auto it = frame.locals.find(name);
		if (it == frame.locals.end()) {
			if (!create) return nullptr;
			it = frame.locals.emplace(name, "").first;
		}
		return &it->second;
	}

	void setVariable(Frame &frame, const std::string &name, const std::string &value) {
		const bool global = frame.globals.count(name) != 0;
		*variable(frame, name, true) = value;
		if (host.tracingVariables()) host.traceVariable(name, value, global);
	}

	bool isMessageBox(Cursor &c) {
		if (c.isAny({ "msg", "message" })
				&& !(c.is("message") && c.is("watcher", 1))) {
			c.pos++;
			c.accept("box") || c.accept("window");
			return true;
		}
		if (c.is("the") && c.isAny({ "msg", "message" }, 1)
				&& !(c.is("message", 1) && c.is("watcher", 2))) {
			c.pos += 2;
			c.accept("box") || c.accept("window");
			return true;
		}
		return false;
	}

	bool chunkSpec(Cursor &c, Frame &frame, ChunkSpec &spec) {
		const size_t start = c.pos;
		c.accept("the");
		if (c.peek() && c.peek()->kind == Token::Word) {
			const std::string w = c.peek()->lower;
			const int ordinal = ordinalNumber(w);
			if ((ordinal || w == "last" || w == "middle" || w == "mid" || w == "any") && c.peek(1)
					&& chunkTypeWord(c.peek(1)->lower, spec.type, false)) {
				c.pos += 2;
				spec.from = ordinal ? ChunkSpec::Number : w == "last" ? ChunkSpec::Last
					: w == "any" ? ChunkSpec::Any : ChunkSpec::Middle;
				spec.fromN = ordinal;
				c.expect("of", "Expected \"of\" here.");
				return true;
			}
			if (chunkTypeWord(w, spec.type, false)) {
				c.pos++;
				spec.from = ChunkSpec::Number;
				spec.fromN = int(number(additive(c, frame)));
				if (c.accept("to")) {
					spec.toN = int(number(additive(c, frame)));
				}
				c.expect("of", "Expected \"of\" here.");
				return true;
			}
		}
		c.pos = start;
		return false;
	}

	void resolveChunk(const ChunkSpec &spec, const std::string &text, int &from, int &to) {
		const int count = chunkCount(text, spec.type, delimiter());
		switch (spec.from) {
		case ChunkSpec::Number: from = spec.fromN; break;
		case ChunkSpec::Last: from = count; break;
		case ChunkSpec::Middle: from = count / 2 + 1; break;
		case ChunkSpec::Any: from = count > 0 ? int(rng()() % unsigned(count)) + 1 : 1; break;
		}
		to = spec.toN ? spec.toN : from;
	}

	std::string applyChunk(const ChunkSpec &spec, const std::string &text) {
		int from = 1, to = 1;
		resolveChunk(spec, text, from, to);
		return chunkGet(text, spec.type, from, to, delimiter());
	}

	struct TextChunkTarget {
		ObjectRef field;
		int start = 0;
		int end = 0;
	};
	static bool isChunkStyleProperty(const std::string &name) {
		return name == "textstyle" || name == "textfont" || name == "textsize";
	}
	/* Parse the "line 2 of bg field ..." part after "property of". */
	bool textChunkTarget(Cursor &c, Frame &f, TextChunkTarget &out) {
		const size_t start = c.pos;
		if (!c.isAny({ "line", "lines", "char", "chars", "character", "characters",
				"word", "words", "item", "items" })) {
			return false;
		}
		try {
			ChunkSpec spec;
			if (!chunkSpec(c, f, spec)) {
				c.pos = start;
				return false;
			}
			ObjectRef ref;
			if (!objectReference(c, f, ref, true, false)) {
				c.pos = start;
				return false;
			}
			if (ref.kind != ObjectRef::Kind::Field && ref.kind != ObjectRef::Kind::Button) {
				c.pos = start;
				return false;
			}
			const std::string text = host.text(ref);
			const auto ranges = chunkRanges(text, spec.type, delimiter());
			int from = 1, to = 1;
			resolveChunk(spec, text, from, to);
			if (ranges.empty() || from > int(ranges.size())) {
				out.field = ref;
				out.start = out.end = int(text.size());
				return true;
			}
			from = std::max(from, 1);
			to = std::clamp(to, from, int(ranges.size()));
			out.field = ref;
			out.start = int(ranges[size_t(from - 1)].first);
			out.end = int(ranges[size_t(to - 1)].second);
			return true;
		} catch (const ScriptError &) {
			c.pos = start;
			return false;
		}
	}

	Container container(Cursor &c, Frame &frame) {
		Container out;
		ChunkSpec spec;
		std::vector<ChunkSpec> chunks;
		while (chunkSpec(c, frame, spec)) {
			chunks.push_back(spec);
			spec = ChunkSpec();
		}
		std::reverse(chunks.begin(), chunks.end());
		out.chunks = chunks;
		if (c.accept("menu")) {
			out.kind = Container::Menu;
			if (!c.atEnd()) out.menu = expression(c, frame);
			if (c.accept("with")) {
				/* "with menuMsgs messages": the compact form Home uses. */
				c.accept("menumsgs") || c.accept("menumessages")
					|| c.accept("menumsg") || c.accept("menumessage");
				if (!c.atEnd()) out.menuMessages = expression(c, frame);
				while (!c.atEnd()) c.take();
			}
			return out;
		}
		if (isMessageBox(c)) {
			out.kind = Container::Msg;
			return out;
		}
		ObjectRef part;
		if (objectReference(c, frame, part, false)) {
			if (part.kind != ObjectRef::Kind::Button && part.kind != ObjectRef::Kind::Field) {
				fail("Only fields, buttons and variables can hold text.");
			}
			out.kind = Container::Part;
			out.part = part;
			return out;
		}
		const Token *t = c.peek();
		if (!t || t->kind != Token::Word) {
			fail("Expected a container here.");
		}
		c.pos++;
		out.kind = Container::Variable;
		out.var = t->lower;
		return out;
	}

	std::string containerBase(const Container &k, Frame &frame) {
		switch (k.kind) {
		case Container::Msg: return host.messageBox();
		case Container::Part: return host.text(k.part);
		case Container::Menu: return {}; /* no dynamic menu bar */
		case Container::Variable: {
			const std::string *v = variable(frame, k.var, false);
			return v ? *v : std::string();
		}
		}
		return {};
	}

	std::string containerValue(const Container &k, Frame &frame) {
		std::string text = containerBase(k, frame);
		for (const ChunkSpec &spec : k.chunks) {
			text = applyChunk(spec, text);
		}
		return text;
	}

	std::string replaced(const std::string &text, const std::vector<ChunkSpec> &chunks, size_t index,
			const std::string &value, int mode) {
		if (index >= chunks.size()) {
			return mode == 1 ? text + value : mode == 2 ? value + text : value;
		}
		int from = 1, to = 1;
		resolveChunk(chunks[index], text, from, to);
		if (index + 1 == chunks.size()) {
			return chunkPut(text, chunks[index].type, from, to, value, mode, delimiter());
		}
		const std::string inner = chunkGet(text, chunks[index].type, from, to, delimiter());
		return chunkPut(text, chunks[index].type, from, to,
			replaced(inner, chunks, index + 1, value, mode), 0, delimiter());
	}

	void store(const Container &k, Frame &frame, const std::string &value, int mode) {
		const std::string text = replaced(containerBase(k, frame), k.chunks, 0, value, mode);
		switch (k.kind) {
		case Container::Msg:
			host.setMessageBox(text);
			host.showMessageBox(true);
			break;
		case Container::Part: host.setText(k.part, text); break;
		case Container::Menu:
			if (mode == 0) host.setMenu(k.menu, text, k.menuMessages);
			else host.putMenu(k.menu, text, mode, k.menuMessages);
			break;
		case Container::Variable: setVariable(frame, k.var, text); break;
		}
	}

	/* ---- objects ---- */

	/* One object as a script names it, with its "of <owner>" chain.  The
	 * handbook's form on page 400 is
	 *     card field ID 203 of card "Jane"
	 * and the Home stack uses longer chains such as
	 *     bg fld "Paths" of cd "Stacks" of bg "Paths". */
	bool parseObjectSpec(Cursor &c, Frame &frame, ObjectSpec &spec, bool required, bool concatNames = true) {
		const size_t start = c.pos;
		const auto ordinal = [&](const std::string &w, ObjectSpec::By &by) {
			if (w == "this") { by = ObjectSpec::By::This; return true; }
			if (w == "next") { by = ObjectSpec::By::Next; return true; }
			if (w == "prev" || w == "previous") { by = ObjectSpec::By::Prev; return true; }
			if (w == "first") { by = ObjectSpec::By::First; return true; }
			if (w == "last") { by = ObjectSpec::By::Last; return true; }
			if (w == "middle" || w == "mid") { by = ObjectSpec::By::Middle; return true; }
			if (w == "any") { by = ObjectSpec::By::Any; return true; }
			return false;
		};
		const auto typeWord = [](const std::string &w, ObjectSpec::Type &type) {
			if (w == "card" || w == "cd") { type = ObjectSpec::Type::Card; return true; }
			if (w == "background" || w == "bkgnd" || w == "bg") { type = ObjectSpec::Type::Background; return true; }
			if (w == "button" || w == "btn") { type = ObjectSpec::Type::Button; return true; }
			if (w == "field" || w == "fld") { type = ObjectSpec::Type::Field; return true; }
			if (w == "stack") { type = ObjectSpec::Type::Stack; return true; }
			if (w == "family") { type = ObjectSpec::Type::Family; return true; }
			return false;
		};
		c.accept("the");
		ObjectSpec::By by;
		bool hasOrdinal = false;
		if (c.peek() && ordinal(c.peek()->lower, by) && c.peek(1) && typeWord(c.peek(1)->lower, spec.type)) {
			c.pos++;
			spec.by = by;
			hasOrdinal = true;
		}
		if (!c.peek() || !typeWord(c.peek()->lower, spec.type)) {
			c.pos = start;
			if (required) fail("Expected an object here.");
			return false;
		}
		c.pos++;
		if (spec.type == ObjectSpec::Type::Card || spec.type == ObjectSpec::Type::Background) {
			ObjectSpec::Type partType;
			if (c.peek() && typeWord(c.peek()->lower, partType)
					&& (partType == ObjectSpec::Type::Button || partType == ObjectSpec::Type::Field
						|| partType == ObjectSpec::Type::Family)) {
				spec.layer = spec.type == ObjectSpec::Type::Card ? ObjectSpec::Layer::Card
					: ObjectSpec::Layer::Background;
				spec.type = partType;
				c.pos++;
			}
		}
		if (!hasOrdinal) {
			if (c.accept("id")) {
				spec.by = ObjectSpec::By::Id;
				spec.value = concatNames ? concatenation(c, frame) : additive(c, frame);
			} else if (spec.type == ObjectSpec::Type::Stack && (c.atEnd() || !startsFactor(c))) {
				spec.by = ObjectSpec::By::This;
			} else if (startsFactor(c)) {
				/* Object names can be concatenations: Pyramids writes
				 * "go cd whichCard of stack VolumName&\"Wonder\"". A
				 * quoted name ends at its closing quote, though, so
				 * "first line of field "FileName" & ".PICT"" doesn't
				 * look for a field called "FileName.PICT".  An unquoted
				 * name is one value joined with &, not an arithmetic
				 * expression: "the scroll of bg fld 1 + 26" means the
				 * scroll of field 1 plus 26, not field 27. */
				if (c.peek()->kind == Token::String) {
					spec.value = factor(c, frame);
				} else {
					spec.value = factor(c, frame);
					/* Inside a property value, "&" joins the property's
					 * result: "script of card btn i & return".  Only a
					 * destination such as go's lets "&" build an object
					 * name ("stack VolumName&\"Wonder\""). */
					while (concatNames) {
						if (c.accept("&")) spec.value += factor(c, frame);
						else if (c.accept("&&")) spec.value += " " + factor(c, frame);
						else break;
					}
				}
				double n;
				spec.by = toNumber(spec.value, n) ? ObjectSpec::By::Number : ObjectSpec::By::Name;
			} else if (spec.type == ObjectSpec::Type::Card || spec.type == ObjectSpec::Type::Background) {
				spec.by = ObjectSpec::By::This; /* "go to card" alone stays put */
			} else {
				fail("Expected a number, a name or an ID after " + quoted(c.t[c.pos - 1].text) + ".");
			}
		}
		/* An owner may be a card, background or stack ("this" and "the"
		 * included); the host checks that the combination is sensible.
		 * HyperCard also writes "go cd id t in stack BName". */
		if ((c.is("of") || c.is("in")) && c.peek(1)) {
			const std::string w = c.peek(1)->lower;
			ObjectSpec::Type ownerType;
			bool startsOwner = w == "this" || w == "the" || w == "me" || w == "target"
				|| typeWord(w, ownerType);
			if (!startsOwner && c.peek(2)) {
				ObjectSpec::By by;
				startsOwner = ordinal(w, by) && typeWord(c.peek(2)->lower, ownerType);
			}
			if (startsOwner) {
				c.pos++;
				auto owner = std::make_shared<ObjectSpec>();
				if (!parseObjectSpec(c, frame, *owner, true, concatNames)) {
					c.pos = start;
					return false;
				}
				spec.owner = owner;
			}
		}
		return true;
	}

	bool objectReference(Cursor &c, Frame &frame, ObjectRef &out, bool required, bool concatNames = true) {
		const size_t start = c.pos;
		if (c.accept("me")) {
			out = frame.me;
			return true;
		}
		if (c.is("the") && c.is("target", 1)) {
			c.pos += 2;
			out = frame.target;
			return true;
		}
		if (c.accept("target")) {
			out = frame.target;
			return true;
		}
		/* A variable can hold an object reference: Home's drag handler
		 * keeps "cd btn id 12" in btnID and then says "set loc of
		 * theButton". */
		if (required && c.peek() && c.peek()->kind == Token::Word) {
			const std::string *held = variable(frame, c.peek()->lower, false);
			if (held && !held->empty()) {
				Cursor inner{ tokenize(*held) };
				ObjectSpec spec;
				if (parseObjectSpec(inner, frame, spec, false) && inner.atEnd()
						&& spec.by != ObjectSpec::By::This && host.resolve(spec, out)) {
					c.pos++;
					return true;
				}
			}
		}
		ObjectSpec spec;
		if (!parseObjectSpec(c, frame, spec, required, concatNames)) {
			c.pos = start;
			return false;
		}
		if (!host.resolve(spec, out)) {
			static const char *names[] = { "button", "field", "card", "background", "stack", "family" };
			fail(std::string("No such ") + names[int(spec.type)] + ".");
		}
		return true;
	}

	/* HyperCard also names an object with an expression that evaluates to
	 * its descriptor, as in "the textHeight of item 1 of fieldList" or
	 * "set scroll of (item count of fieldList) to 5". */
	bool objectTarget(Cursor &c, Frame &frame, ObjectRef &out, bool required) {
		const size_t start = c.pos;
		try {
			if (objectReference(c, frame, out, false, false)) return true;
		} catch (const ScriptError &err) {
			if (err.message == "No such field.") {
				c.pos = start;
				ObjectSpec spec;
				if (parseObjectSpec(c, frame, spec, false, false)
						&& spec.type == ObjectSpec::Type::Field
						&& spec.layer == ObjectSpec::Layer::Card) {
					spec.layer = ObjectSpec::Layer::Background;
					if (host.resolve(spec, out)) return true;
				}
			}
			if (err.message.rfind("No such", 0) == 0) {
				c.pos = start;
				throw;
			}
		}
		c.pos = start;
		if (startsFactor(c)) {
			try {
				const std::string value = factor(c, frame);
				Cursor inner{ tokenize(value) };
				ObjectSpec spec;
				if (parseObjectSpec(inner, frame, spec, false) && inner.atEnd()
						&& host.resolve(spec, out)) {
					return true;
				}
			} catch (const ScriptError &) {
			}
		}
		c.pos = start;
		if (required) fail("Expected an object here.");
		return false;
	}

	bool startsFactor(Cursor &c) {
		const Token *t = c.peek();
		if (!t) return false;
		if (t->kind == Token::Number || t->kind == Token::String) return true;
		if (t->kind == Token::Op) return t->text == "(" || t->text == "-";
		static const std::set<std::string> stops = { "of", "to", "into", "after", "before", "with",
			"then", "else", "and", "or", "is", "contains", "div", "mod", "in", "from", "by", "at" };
		return !stops.count(t->lower);
	}

	/* ---- expressions ---- */

	double number(const std::string &v) {
		double n;
		if (!toNumber(v, n)) {
			if (v.empty()) return 0; /* HyperCard treated empty as zero */
			fail("Expected a number here, but found " + quoted(v) + ".");
		}
		return n;
	}

	bool truth(const std::string &v) {
		if (v.empty()) return false; /* an unset flag is off */
		if (equalNoCase(v, "true")) return true;
		if (equalNoCase(v, "false")) return false;
		fail("Expected true or false here, but found " + quoted(v) + ".");
	}

	static std::string boolean(bool b) { return b ? "true" : "false"; }

	int compare(const std::string &a, const std::string &b) {
		double x, y;
		if (toNumber(a, x) && toNumber(b, y)) {
			return x < y ? -1 : x > y ? 1 : 0;
		}
		const std::string la = lower(a), lb = lower(b);
		return la < lb ? -1 : la > lb ? 1 : 0;
	}

	std::string expression(Cursor &c, Frame &f) {
		std::string l = conjunction(c, f);
		while (c.accept("or")) {
			const std::string r = conjunction(c, f);
			l = boolean(truth(l) || truth(r));
		}
		return l;
	}

	std::string conjunction(Cursor &c, Frame &f) {
		std::string l = equality(c, f);
		while (c.accept("and")) {
			const std::string r = equality(c, f);
			l = boolean(truth(l) && truth(r));
		}
		return l;
	}

	std::string equality(Cursor &c, Frame &f) {
		std::string l = comparison(c, f);
		while (true) {
			if (c.accept("=")) {
				l = boolean(compare(l, comparison(c, f)) == 0);
			} else if (c.accept("<>")) {
				l = boolean(compare(l, comparison(c, f)) != 0);
			} else if (c.is("is") && !c.isAny({ "in", "a", "an", "within" }, 1)
					&& !(c.is("not", 1) && c.isAny({ "in", "a", "an", "within" }, 2))) {
				c.pos++;
				const bool negate = c.accept("not");
				l = boolean((compare(l, comparison(c, f)) == 0) != negate);
			} else {
				return l;
			}
		}
	}

	std::string comparison(Cursor &c, Frame &f) {
		std::string l = concatenation(c, f);
		while (true) {
			if (c.accept("<")) {
				l = boolean(compare(l, concatenation(c, f)) < 0);
			} else if (c.accept(">")) {
				l = boolean(compare(l, concatenation(c, f)) > 0);
			} else if (c.accept("<=")) {
				l = boolean(compare(l, concatenation(c, f)) <= 0);
			} else if (c.accept(">=")) {
				l = boolean(compare(l, concatenation(c, f)) >= 0);
			} else if (c.accept("contains")) {
				l = boolean(lower(l).find(lower(concatenation(c, f))) != std::string::npos);
			} else if (c.is("is") && (c.is("within", 1) || (c.is("not", 1) && c.is("within", 2)))) {
				/* "the mouseLoc is within the rect of target": a point
				 * inside a rectangle, as ReadyMade Buttons tests while
				 * tracking the mouse. */
				c.pos++;
				const bool negate = c.accept("not");
				c.pos++;
				const std::string r = concatenation(c, f);
				std::vector<double> p, box;
				const auto numbers = [](const std::string &s, std::vector<double> &out) {
					size_t start = 0;
					for (size_t i = 0; i <= s.size(); i++) {
						if (i == s.size() || s[i] == ',') {
							double n = 0;
							if (!toNumber(s.substr(start, i - start), n)) return false;
							out.push_back(n);
							start = i + 1;
						}
					}
					return out.size() >= 2;
				};
				const bool inside = numbers(l, p) && numbers(r, box) && box.size() >= 4
					&& p[0] >= box[0] && p[0] <= box[2] && p[1] >= box[1] && p[1] <= box[3];
				l = boolean(inside != negate);
			} else if (c.is("is") && (c.is("in", 1) || (c.is("not", 1) && c.is("in", 2)))) {
				c.pos++;
				const bool negate = c.accept("not");
				c.pos++;
				const std::string r = concatenation(c, f);
				l = boolean((lower(r).find(lower(l)) != std::string::npos) != negate);
			} else if (c.is("is") && (c.isAny({ "a", "an" }, 1) || (c.is("not", 1) && c.isAny({ "a", "an" }, 2)))) {
				c.pos++;
				const bool negate = c.accept("not");
				c.pos++;
				const std::string type = c.take().lower;
				double n;
				bool result;
				if (type == "number") result = toNumber(l, n);
				else if (type == "integer") result = toNumber(l, n) && n == std::floor(n);
				else if (type == "logical") result = equalNoCase(l, "true") || equalNoCase(l, "false");
				else fail("ZacCard can't check for " + quoted(type) + " yet.");
				l = boolean(result != negate);
			} else {
				return l;
			}
		}
	}

	std::string concatenation(Cursor &c, Frame &f) {
		std::string l = additive(c, f);
		while (true) {
			if (c.accept("&")) {
				l += additive(c, f);
			} else if (c.accept("&&")) {
				l += " " + additive(c, f);
			} else {
				return l;
			}
		}
	}

	std::string additive(Cursor &c, Frame &f) {
		std::string l = multiplicative(c, f);
		while (true) {
			if (c.accept("+")) {
				l = formatNumber(number(l) + number(multiplicative(c, f)));
			} else if (c.accept("-")) {
				l = formatNumber(number(l) - number(multiplicative(c, f)));
			} else {
				return l;
			}
		}
	}

	std::string multiplicative(Cursor &c, Frame &f) {
		std::string l = power(c, f);
		while (true) {
			if (c.accept("*")) {
				l = formatNumber(number(l) * number(power(c, f)));
			} else if (c.accept("/")) {
				const double d = number(power(c, f));
				l = formatNumber(number(l) / d);
			} else if (c.accept("div")) {
				const double d = number(power(c, f));
				if (d == 0) fail("Can't divide by zero.");
				l = formatNumber(std::trunc(number(l) / d));
			} else if (c.accept("mod")) {
				const double d = number(power(c, f));
				if (d == 0) fail("Can't divide by zero.");
				l = formatNumber(std::fmod(number(l), d));
			} else {
				return l;
			}
		}
	}

	std::string power(Cursor &c, Frame &f) {
		std::string l = unary(c, f);
		while (c.accept("^")) {
			l = formatNumber(std::pow(number(l), number(unary(c, f))));
		}
		return l;
	}

	std::string unary(Cursor &c, Frame &f) {
		if (c.accept("not")) {
			return boolean(!truth(unary(c, f)));
		}
		if (c.accept("-")) {
			return formatNumber(-number(unary(c, f)));
		}
		if (c.is("there") && c.is("is", 1)) {
			c.pos += 2;
			bool negate = false;
			if (c.accept("no")) negate = true;
			else if (c.accept("not")) { negate = true; c.accept("a") || c.accept("an"); }
			else c.accept("a") || c.accept("an");
			if (c.accept("menu")) {
				const std::string name = c.atEnd() ? std::string() : expression(c, f);
				return boolean(host.hasMenu(name) != negate);
			}
			if (c.accept("menuitem")) {
				const std::string item = expression(c, f);
				c.expect("of", "Expected \"of\" after menuItem.");
				c.accept("the");
				c.accept("menu");
				const std::string menu = expression(c, f);
				return boolean(host.hasMenuItem(menu, item) != negate);
			}
			if (c.accept("window")) {
				const std::string name = c.atEnd() ? std::string() : expression(c, f);
				return boolean(host.hasWindow(name) != negate);
			}
			ObjectRef ref;
			bool exists;
			try {
				exists = objectReference(c, f, ref, true);
			} catch (const ScriptError &err) {
				if (err.message.rfind("No such", 0) != 0) throw;
				exists = false;
			}
			return boolean(exists != negate);
		}
		return factor(c, f);
	}

	bool callExternal(Frame &f, const std::string &name, const std::vector<std::string> &args,
			bool function, std::string &value, std::string &error) {
		const std::string *it = variable(f, "it", false);
		e.m_externalIt = it ? *it : std::string();
		return host.external(name, args, function, value, error);
	}

	std::string factor(Cursor &c, Frame &f) {
		const Token *t = c.peek();
		if (!t) fail("Expected an expression here.");
		if (t->kind == Token::Number || t->kind == Token::String) {
			c.pos++;
			return t->text;
		}
		if (t->kind == Token::Op) {
			if (t->text == "(") {
				c.pos++;
				std::string v = expression(c, f);
				c.expect(")", "Expected \")\" here.");
				return v;
			}
			fail("Can't understand " + quoted(t->text) + ".");
		}
		const std::string &w = t->lower;
		ChunkSpec spec;
		if (chunkSpec(c, f, spec)) {
			return applyChunk(spec, factor(c, f));
		}
		if (isMessageBox(c)) {
			return host.messageBox();
		}
		if (w == "the" && c.peek(1)) {
			return theExpression(c, f);
		}
		/* "put menu \"Books\" into hadBooks": the menu's items, one per line. */
		if (w == "menu" && c.peek(1) && (c.peek(1)->kind == Token::String
				|| c.peek(1)->kind == Token::Word)) {
			c.pos++;
			const std::string menu = expression(c, f);
			return host.menuItems(menu);
		}
		/* "textStyle of line 2 of bg field ...": style properties can
		 * address a text chunk inside a field as well as the part itself. */
		if (isChunkStyleProperty(w) && c.is("of", 1)) {
			const size_t start = c.pos;
			c.pos += 2;
			TextChunkTarget target;
			if (textChunkTarget(c, f, target)) {
				std::string value;
				if (host.chunkProperty(target.field, target.start, target.end, w, value)) {
					return value;
				}
			}
			c.pos = start;
		}
		/* HyperCard allows one-argument functions as "function of value"
		 * as well as "the function of value": "charToNum of last char". */
		if (kOneArgFunctions.count(w) && c.is("of", 1)) {
			c.pos += 2;
			return callFunction(w, { factor(c, f) }, f);
		}
		/* HyperCard lets a script drop "the": "short name of this cd",
		 * "visible of bg fld ...". */
		if ((w == "short" || w == "long" || w == "abbr" || w == "abbreviated")
				&& (c.is("name", 1) || c.is("id", 1)) && c.is("of", 2)) {
			const std::string modifier = w == "abbreviated" ? "abbr" : w;
			const std::string prop = modifier + " " + c.peek(1)->lower;
			c.pos += 3;
			ObjectRef ref;
			objectReference(c, f, ref, true, false);
			std::string value;
			if (!host.property(ref, prop, value)) {
				fail("ZacCard can't get the " + prop + " of that object yet.");
			}
			return value;
		}
		/* "return checkmark of menuitem what of menu \"books\"": HyperCard
		 * lets menu item properties drop the leading "the". */
		if (c.isAny({ "checkmark", "enabled", "menumsg", "menumessage", "commandchar",
				"cmdchar", "name" }) && c.is("of", 1)) {
			const size_t start = c.pos;
			const std::string prop = w;
			c.pos += 2;
			std::string item, menu, value;
			if (menuItemBody(c, f, item, menu)
					&& host.menuItemProperty(menu, item, prop, value)) {
				return value;
			}
			c.pos = start;
		}
		/* "width of cd window": Home's drag handler keeps the new button
		 * inside the card window. */
		if ((w == "width" || w == "height" || w == "loc" || w == "location"
				|| w == "left" || w == "top" || w == "right" || w == "bottom")
				&& c.is("of", 1)) {
			size_t at = 2;
			if (c.is("the", at)) at++;
			if (c.isAny({ "cd", "card" }, int(at)) && c.is("window", int(at) + 1)) {
				c.pos += at + 2;
				if (w == "loc" || w == "location") return host.windowLocation();
				ObjectRef stack;
				ObjectSpec spec;
				spec.type = ObjectSpec::Type::Stack;
				if (!host.resolve(spec, stack)) fail("No such stack.");
				if (w == "width" || w == "height") {
					std::string value;
					if (!host.property(stack, w, value)) fail("ZacCard can't get the " + w + " of the window.");
					return value;
				}
				const std::string location = host.windowLocation();
				const size_t comma = location.find(',');
				double px = 0, py = 0;
				if (comma == std::string::npos || !toNumber(location.substr(0, comma), px)
						|| !toNumber(location.substr(comma + 1), py)) {
					fail("ZacCard can't get the " + w + " of the window.");
				}
				std::string widthText, heightText;
				double width = 0, height = 0;
				host.property(stack, "width", widthText);
				host.property(stack, "height", heightText);
				toNumber(widthText, width);
				toNumber(heightText, height);
				if (w == "left") return std::to_string(int(px));
				if (w == "top") return std::to_string(int(py));
				if (w == "right") return std::to_string(int(px) + int(width));
				return std::to_string(int(py) + int(height));
			}
		}
		if (c.is("of", 1) && c.is("window", 2)
				&& (w == "rect" || w == "rectangle" || w == "loc" || w == "location"
					|| w == "visible" || w == "scroll" || w == "scale" || w == "zoom"
					|| w == "dithering" || w == "globalrect" || w == "globalloc")) {
			c.pos += 3;
			const std::string window = concatenation(c, f);
			if (w == "visible") return boolean(host.windowVisible(window));
			std::string value;
			if (host.windowProperty(window, w, value)) return value;
			fail("ZacCard can't get the " + w + " of that window yet.");
		}
		if (w == "visible" && c.is("of", 1) && c.is("window", 2)) {
			c.pos += 3;
			const std::string name = concatenation(c, f);
			return boolean(host.windowVisible(name));
		}
		/* "visible of msg box": Home's New Link saves and restores it. */
		if (w == "visible" && c.is("of", 1) && c.isAny({ "msg", "message" }, 2)) {
			c.pos += 3;
			c.accept("box");
			return boolean(host.messageBoxVisible());
		}
		/* "number of cards" is a count, while "number of card 2" is a
		 * property; the handbook lists both on pages 553-554. */
		const auto countTarget = [&](int at) {
			if (!c.peek(at)) return false;
			const std::string &word = c.peek(at)->lower;
			if (word == "cards" || word == "cds" || word == "buttons" || word == "btns"
					|| word == "fields" || word == "flds" || word == "backgrounds"
					|| word == "bkgnds" || word == "bgs" || word == "this"
					|| word == "menus" || word == "menuitems" || word == "chars"
					|| word == "characters" || word == "words" || word == "items"
					|| word == "lines") {
				return true;
			}
			if ((word == "card" || word == "cd" || word == "background"
					|| word == "bkgnd" || word == "bg") && c.peek(at + 1)) {
				const std::string &next = c.peek(at + 1)->lower;
				if (next == "buttons" || next == "btns" || next == "fields"
						|| next == "flds" || next == "cards" || next == "cds") {
					return true;
				}
			}
			return c.peek(at)->kind == Token::Word && variable(f, word, false);
		};
		if (w == "number" && c.is("of", 1) && countTarget(2)) {
			c.pos += 2;
			return numberOf(c, f);
		}
		static const std::set<std::string> kBareProperties = {
			"visible", "enabled", "hilite", "highlight", "hilight", "highlite",
			"showname", "autohilite", "locktext", "dontwrap", "showlines",
			"icon", "text", "contents", "name", "id", "number", "script", "style",
			"rect", "rectangle", "loc", "location", "left", "top", "right", "bottom",
			"width", "height", "textalign", "textheight", "textsize", "textfont",
			"textstyle", "cantdelete",
			"cantmodify", "cantabort", "dontsearch", "showpict", "marked",
			"size", "freesize", "version",
		};
		if (kBareProperties.count(w) && c.is("of", 1)) {
			c.pos += 2;
			ObjectRef ref;
			objectTarget(c, f, ref, true);
			std::string value;
			if (!host.property(ref, w, value)) {
				fail("ZacCard can't get the " + w + " of that object yet.");
			}
			return value;
		}
		{
			const size_t start = c.pos;
			ObjectRef ref;
			if (objectReference(c, f, ref, false, false)) {
				if (ref.kind == ObjectRef::Kind::Button || ref.kind == ObjectRef::Kind::Field) {
					return host.text(ref);
				}
				c.pos = start;
				fail("Can't use " + quoted(t->text) + " as a value.");
			}
		}
		if (c.peek(1) && c.peek(1)->kind == Token::Op && c.peek(1)->text == "(") {
			if (w == "selectedline" || w == "selectedlines" || w == "selectedtext"
					|| w == "selectedchunk" || w == "selectedfield") {
				const size_t start = c.pos;
				c.pos += 2;
				const std::string prop = w == "selectedlines" ? "selectedline" : w;
				if (c.accept(")")) return globalProperty(prop, "", f);
				ObjectRef ref;
				if (objectReference(c, f, ref, false) && c.accept(")")) {
					std::string value;
					if (host.property(ref, prop, value)) return value;
				}
				c.pos = start;
			}
			if (w == "selectedbutton") {
				/* selectedButton(card family 1) / (background family 2)
				 * names a family object; the numeric form defaults to a
				 * card family. */
				const size_t start = c.pos;
				c.pos += 2;
				if (!c.accept(")")) {
					ObjectRef family;
					if (objectReference(c, f, family, false)
							&& family.kind == ObjectRef::Kind::Family && c.accept(")")) {
						std::string value;
						if (!host.property(family, "selectedButton", value)) {
							fail("ZacCard can't get the selectedButton of that family yet.");
						}
						return value;
					}
				}
				c.pos = start;
			}
			c.pos += 2;
			std::vector<std::string> args;
			if (!c.accept(")")) {
				do {
					args.push_back(expression(c, f));
				} while (c.accept(","));
				c.expect(")", "Expected \")\" here.");
			}
			return callFunction(w, args, f);
		}
		c.pos++;
		const auto &constants = wordConstants();
		auto constant = constants.find(w);
		if (constant != constants.end()) {
			return constant->second;
		}
		if (const std::string *v = variable(f, w, false)) {
			return *v;
		}
		/* A declared global that was never assigned is empty, not its
		 * own name; otherwise "if Stacks <> empty" is always true. */
		if (f.globals.count(w)) {
			return {};
		}
		/* An unassigned variable is its own name: HyperTalk's unquoted literal. */
		return t->text;
	}

	std::string theExpression(Cursor &c, Frame &f) {
		c.pos++; /* the */
		if (c.is("number") && c.is("of", 1)) {
			c.pos += 2;
			return numberOf(c, f);
		}
		std::string modifier;
		if (c.isAny({ "long", "short", "abbr", "abbrev", "abbreviated", "english" })) {
			modifier = c.take().lower;
			if (modifier == "abbrev" || modifier == "abbreviated") modifier = "abbr";
		}
		const Token &name = c.take();
		if (name.kind != Token::Word) fail("Expected a property after \"the\".");
		const std::string prop = name.lower;
		if (c.accept("of")) {
			if (isChunkStyleProperty(prop)) {
				const size_t start = c.pos;
				TextChunkTarget target;
				if (textChunkTarget(c, f, target)) {
					std::string value;
					if (host.chunkProperty(target.field, target.start, target.end, prop, value)) {
						return value;
					}
				}
				c.pos = start;
			}
			if (kOneArgFunctions.count(prop)) {
				return callFunction(prop, { factor(c, f) }, f);
			}
			/* QuickTime Tools asks this before offering its features. */
			if (prop == "version" && c.accept("hypercard")) {
				return "2.41";
			}
			if (prop == "version" && c.isAny({ "quicktime", "quicktimeplayer" })) {
				c.pos++;
				return "0.0";
			}
			if (c.is("window")) {
				c.pos++;
				/* A window name is an operand, not a full expression:
				 * "the visible of window winName is true" must leave
				 * `is true` for the enclosing comparison. */
				const std::string window = concatenation(c, f);
				if (prop == "visible") return boolean(host.windowVisible(window));
				if (prop == "rect" || prop == "rectangle") {
					/* XCMD movie windows report their rect through the XCMD;
					 * fall back to the generic property hook below. */
				}
				std::string value;
				if (host.windowProperty(window, prop, value)) return value;
				if (prop == "visible") return boolean(host.windowVisible(window));
				fail("ZacCard can't get the " + prop + " of that window yet.");
			}
			/* Color Tools inspects Home's script from its own window. */
			if (prop == "script" && c.is("stack")) {
				c.pos++;
				const std::string name = factor(c, f);
				return host.stackScript(name);
			}
			{
				const size_t start = c.pos;
				std::string item, menu, value;
				if (menuItemBody(c, f, item, menu)) {
					if (!host.menuItemProperty(menu, item, prop, value)) {
						fail("No such menuItem " + quoted(item) + " of menu " + quoted(menu) + ".");
					}
					return value;
				}
				c.pos = start;
			}
			ObjectRef ref;
			objectTarget(c, f, ref, true);
			std::string value;
			const std::string full = modifier.empty() ? prop : modifier + " " + prop;
			if (!host.property(ref, full, value)) {
				fail("ZacCard can't get the " + full + " of that object yet.");
			}
			return value;
		}
		return globalProperty(prop, modifier, f);
	}

	std::string numberOf(Cursor &c, Frame &f, int depth = 0) {
		ChunkType type;
		if (c.peek() && chunkTypeWord(c.peek()->lower, type, true)) {
			c.pos++;
			if (!c.accept("in")) c.expect("of", "Expected \"in\" or \"of\" here.");
			return std::to_string(chunkCount(factor(c, f), type, delimiter()));
		}
		/* Power Tools keeps \"cd btns\"/\"bg flds\" in a variable and
		 * asks for \"number of theObjs\". */
		if (depth < 2 && c.peek() && c.peek()->kind == Token::Word) {
			const std::string *held = variable(f, c.peek()->lower, false);
			if (held && !held->empty()) {
				Cursor inner{ tokenize(*held) };
				const size_t save = c.pos;
				try {
					c.pos++;
					std::string value = numberOf(inner, f, depth + 1);
					if (inner.atEnd()) return value;
					c.pos = save;
				} catch (const ScriptError &) {
					c.pos = save;
				}
			}
		}
		/* "number of this card" is the card's position, not a count of
		 * one: the handbook uses it on pages 553-554, and Practice's
		 * card-number field relies on it. */
		if (c.accept("this")) {
			ObjectRef ref;
			if (c.accept("card") || c.accept("cd")) ref = host.thisCard();
			else if (c.accept("background") || c.accept("bkgnd") || c.accept("bg")) {
				ref = host.parent(host.thisCard());
			} else {
				fail("ZacCard can't count that yet.");
			}
			std::string value;
			if (!host.property(ref, "number", value)) {
				fail("ZacCard can't count that yet.");
			}
			return value;
		}
		ObjectSpec::Layer layer = ObjectSpec::Layer::Unspecified;
		if (c.isAny({ "card", "cd" }) && c.isAny({ "buttons", "btns", "fields", "flds" }, 1)) {
			layer = ObjectSpec::Layer::Card;
			c.pos++;
		} else if (c.isAny({ "background", "bkgnd", "bg" }) && c.isAny({ "buttons", "btns", "fields", "flds" }, 1)) {
			layer = ObjectSpec::Layer::Background;
			c.pos++;
		}
		const std::string w = c.take().lower;
		if (w == "buttons" || w == "btns") {
			return std::to_string(host.count(ObjectSpec::Type::Button, layer));
		}
		if (w == "fields" || w == "flds") {
			return std::to_string(host.count(ObjectSpec::Type::Field, layer));
		}
		if (w == "cards" || w == "cds") {
			if (c.accept("in") || c.accept("of")) {
				if (c.accept("this")) {
					if (c.isAny({ "background", "bkgnd", "bg" })) {
						c.pos++;
						return std::to_string(host.count(ObjectSpec::Type::Card, ObjectSpec::Layer::Background));
					}
					c.accept("stack");
					return std::to_string(host.count(ObjectSpec::Type::Card, ObjectSpec::Layer::Unspecified));
				}
				if (!c.is("stack")) {
					const size_t start = c.pos;
					ObjectRef background;
					if (objectReference(c, f, background, false)
							&& background.kind == ObjectRef::Kind::Background) {
						return std::to_string(host.countCardsInBackground(background));
					}
					c.pos = start;
				}
				c.accept("stack");
			}
			return std::to_string(host.count(ObjectSpec::Type::Card, ObjectSpec::Layer::Unspecified));
		}
		if (w == "backgrounds" || w == "bkgnds" || w == "bgs") {
			if (c.accept("in") || c.accept("of")) {
				c.accept("this");
				c.accept("stack");
			}
			return std::to_string(host.count(ObjectSpec::Type::Background, ObjectSpec::Layer::Unspecified));
		}
		if (w == "windows") {
			const std::string windows = host.openWindows();
			if (windows.empty()) return "0";
			int lines = 1;
			for (size_t i = 0; i < windows.size(); i++) {
				if (windows[i] == '\r' && i + 1 < windows.size()) lines++;
			}
			return std::to_string(lines);
		}
		if (w == "menus") {
			const std::string menus = host.menuNames();
			return std::to_string(menus.empty() ? 0
				: std::count(menus.begin(), menus.end(), ',') + 1);
		}
		if (w == "menuitems") {
			if (c.accept("in") || c.accept("of")) {
				c.accept("the");
				c.accept("menu");
				return std::to_string(host.menuItemCount(expression(c, f)));
			}
			return "0";
		}
		fail("ZacCard can't count " + quoted(w) + " yet.");
	}

	std::string dateString(const std::string &modifier) {
		const time_t now = time(nullptr);
		struct tm tm;
		localtime_r(&now, &tm);
		char buf[64];
		if (modifier == "long") strftime(buf, sizeof buf, "%A, %B %e, %Y", &tm);
		else if (modifier == "abbr") strftime(buf, sizeof buf, "%a, %b %e, %Y", &tm);
		else snprintf(buf, sizeof buf, "%d/%d/%02d", tm.tm_mon + 1, tm.tm_mday, tm.tm_year % 100);
		std::string s = buf;
		const size_t dbl = s.find("  ");
		if (dbl != std::string::npos) s.erase(dbl, 1);
		return s;
	}

	std::string timeString(const std::string &modifier) {
		const time_t now = time(nullptr);
		struct tm tm;
		localtime_r(&now, &tm);
		const int hour = tm.tm_hour % 12 == 0 ? 12 : tm.tm_hour % 12;
		char buf[32];
		if (modifier == "long") {
			snprintf(buf, sizeof buf, "%d:%02d:%02d %s", hour, tm.tm_min, tm.tm_sec, tm.tm_hour < 12 ? "AM" : "PM");
		} else {
			snprintf(buf, sizeof buf, "%d:%02d %s", hour, tm.tm_min, tm.tm_hour < 12 ? "AM" : "PM");
		}
		return buf;
	}

	bool mouseClick(Frame &f) {
		if (host.mouseDown()) {
			while (host.mouseDown()) host.pumpEvents();
			f.clickSeen = host.mouseClickCount();
			return true;
		}
		const unsigned long count = host.mouseClickCount();
		if (count > f.clickSeen) {
			f.clickSeen = count;
			return true;
		}
		return false;
	}

	std::string globalProperty(const std::string &prop, const std::string &modifier, Frame &f) {
		if (prop == "date") return dateString(modifier);
		if (prop == "time") return timeString(modifier);
		if (prop == "ticks") return formatNumber(std::floor(double(clock()) / CLOCKS_PER_SEC * 60));
		if (prop == "seconds" || prop == "secs") return formatNumber(double(time(nullptr)) + 2082844800.0);
		if (prop == "result") return e.m_result;
		if (prop == "destination") return host.destination();
		if (prop == "target") return objectName(f.target);
		if (prop == "paramcount") return std::to_string(f.params.size());
		if (prop == "params") {
			std::string s = f.handler;
			for (size_t i = 0; i < f.params.size(); i++) s += (i ? "," : " ") + quoted(f.params[i]);
			return s;
		}
		if (prop == "version") return "2.41";
		if (prop == "userlevel") return std::to_string(e.m_userLevel);
		if (prop == "tool") return host.currentToolName();
		if (prop == "blindtyping") return boolean(e.m_blindTyping);
		if (prop == "powerkeys") return boolean(e.m_powerKeys);
		if (prop == "textarrows") return boolean(e.m_textArrows);
		if (prop == "itemdelimiter") return e.m_itemDelimiter;
		if (prop == "menus" || prop == "menu") return host.menuNames();
		if (prop == "windows") return host.openWindows();
		if (prop == "stacks") return host.openStacks();
		if (prop == "stacksinuse") return host.stacksInUse();
		if (prop == "lockmessages") return boolean(messagesLocked());
		if (prop == "lockscreen") return "false";
		if (prop == "mouse") return host.mouseDown() ? "down" : "up";
		if (prop == "mouseclick") return boolean(mouseClick(f));
		if (prop == "diskspace") return std::to_string(host.freeDiskSpace());
		/* HyperCard reports "done" once its sound playback finishes. ZacCard's
		 * HyperCard `play` command accepts sound cues silently, so sounds are
		 * immediately done; Pyramids' SlideShowCard idle checks this. */
		if (prop == "sound") return "done";
		/* Plenty of room for the old memory checks (handbook p. 749). */
		if (prop == "heapspace" || prop == "stackspace") return std::to_string(16 * 1024 * 1024);
		if (prop == "longwindowtitles") return "false";
		if (prop == "shortwindowtitles") return "true";
		if (prop == "mousev" || prop == "mouseh" || prop == "mouseloc"
				|| prop == "clickv" || prop == "clickh" || prop == "clickloc") {
			int h = 0, v = 0;
			if (prop == "clickv" || prop == "clickh" || prop == "clickloc") host.clickPosition(h, v);
			else host.mousePosition(h, v);
			if (prop == "mousev" || prop == "clickv") return std::to_string(v);
			if (prop == "mouseh" || prop == "clickh") return std::to_string(h);
			return std::to_string(h) + "," + std::to_string(v);
		}
		if (prop == "selection") return e.m_selectionPart.valid() ? e.m_selectionText : std::string();
		if (prop == "selectedline" || prop == "selectedtext" || prop == "selectedchunk"
				|| prop == "selectedfield") {
			if (!e.m_selectionPart.valid()) return "";
			const std::string fieldExpr = std::string(e.m_selectionPart.backgroundPart
				? "bkgnd field" : "card field") + " id " + std::to_string(e.m_selectionPart.partId);
			if (prop == "selectedtext") return e.m_selectionText;
			if (prop == "selectedchunk") return e.m_selectionChunk;
			if (prop == "selectedfield") return fieldExpr;
			return "line " + std::to_string(e.m_selectionLine) + " of " + fieldExpr;
		}
		if (prop == "clickline") return host.clickLine();
		if (prop == "clicktext") return host.clickText();
		if (prop == "clickchunk") return host.clickChunk();
		if (prop == "clickfield") return host.clickField();
		if (prop == "commandkey" || prop == "optionkey" || prop == "shiftkey") {
			return host.modifierDown(prop) ? "down" : "up";
		}
		if (prop == "debugger") return e.m_debugger;
		if (prop == "messagewatcher") return e.m_messageWatcher;
		if (prop == "variablewatcher") return e.m_variableWatcher;
		if (prop == "tracedelay") return std::to_string(e.m_traceDelay);
		std::string printed;
		if (host.printProperty(prop, printed)) return printed;
		std::string painted;
		if (host.paintProperty(prop, painted)) return painted;
		if (kQuietGlobals.count(prop)) return "false"; /* not changed here */
		fail("Can't understand " + quoted("the " + prop) + ".");
	}

	std::string callFunction(const std::string &name, const std::vector<std::string> &args, Frame &f) {
		auto arg = [&](size_t i) { return i < args.size() ? args[i] : std::string(); };
		auto num = [&](size_t i) { return number(arg(i)); };
		auto list = [&]() {
			std::vector<double> values;
			for (const std::string &a : args) {
				const std::string &s = a;
				size_t start = 0;
				for (size_t i = 0; i <= s.size(); i++) {
					if (i == s.size() || s[i] == ',') {
						values.push_back(number(s.substr(start, i - start)));
						start = i + 1;
					}
				}
			}
			if (values.empty()) fail("Expected numbers here.");
			return values;
		};
		if (name == "mouseclick") return boolean(mouseClick(f));
		if (name == "mouse") return host.mouseDown() ? "down" : "up";
		if (name == "heapspace" || name == "stackspace") return std::to_string(16 * 1024 * 1024);
		if (name == "selectedbutton") return host.selectedButton(int(num(0)), false);
		if (name == "destination") return host.destination();
		if (name == "fontexists") return boolean(host.fontExists(arg(0), arg(1)));
		if (name == "length") return std::to_string(arg(0).size());
		if (name == "abs") return formatNumber(std::fabs(num(0)));
		if (name == "sqrt") return formatNumber(std::sqrt(num(0)));
		if (name == "trunc") return formatNumber(std::trunc(num(0)));
		if (name == "round") return formatNumber(std::nearbyint(num(0))); /* SANE: half to even */
		if (name == "sin") return formatNumber(std::sin(num(0)));
		if (name == "cos") return formatNumber(std::cos(num(0)));
		if (name == "tan") return formatNumber(std::tan(num(0)));
		if (name == "atan") return formatNumber(std::atan(num(0)));
		if (name == "exp") return formatNumber(std::exp(num(0)));
		if (name == "exp1") return formatNumber(std::expm1(num(0)));
		if (name == "exp2") return formatNumber(std::exp2(num(0)));
		if (name == "ln") return formatNumber(std::log(num(0)));
		if (name == "ln1") return formatNumber(std::log1p(num(0)));
		if (name == "log2") return formatNumber(std::log2(num(0)));
		if (name == "random") {
			const long n = long(num(0));
			if (n < 1) return "0";
			return std::to_string(long(rng()() % unsigned(n)) + 1);
		}
		if (name == "chartonum") return std::to_string(arg(0).empty() ? 0 : uint8_t(arg(0)[0]));
		if (name == "numtochar") return std::string(1, char(int(num(0)) & 0xFF));
		if (name == "offset") {
			const size_t at = lower(arg(1)).find(lower(arg(0)));
			return std::to_string(at == std::string::npos ? 0 : at + 1);
		}
		if (name == "max" || name == "min" || name == "sum" || name == "average") {
			const std::vector<double> v = list();
			double r = name == "max" ? *std::max_element(v.begin(), v.end())
				: name == "min" ? *std::min_element(v.begin(), v.end()) : 0;
			if (name == "sum" || name == "average") {
				for (double x : v) r += x;
				if (name == "average") r /= double(v.size());
			}
			return formatNumber(r);
		}
		if (name == "value") return evaluateText(arg(0), f);
		if (name == "param") {
			const long i = long(num(0));
			if (i == 0) return f.handler;
			return i >= 1 && size_t(i) <= f.params.size() ? f.params[size_t(i - 1)] : std::string();
		}
		if (name == "paramcount") return std::to_string(f.params.size());
		if (name == "result") return e.m_result;
		if (name == "date") return dateString("");
		if (name == "time") return timeString("");
		std::string value;
		if (dispatch(f.me, name, args, true, f.me, value)) {
			return value;
		}
		std::string externalError;
		if (callExternal(f, name, args, true, value, externalError)) {
			if (!externalError.empty()) fail(externalError);
			return value;
		}
		fail("Can't understand " + quoted(name) + ".");
	}

	std::string evaluateText(const std::string &text, Frame &f) {
		const std::vector<Token> tokens = tokenize(text);
		Cursor c{ tokens };
		if (c.atEnd()) return {};
		std::string v = expression(c, f);
		if (!c.atEnd()) fail("Can't understand " + quoted(c.peek()->text) + ".");
		return v;
	}

	/* ---- commands ---- */

	void endOfCommand(Cursor &c, const std::string &name) {
		if (!c.atEnd()) {
			fail("Can't understand arguments of command " + name + ".");
		}
	}

	std::vector<std::string> argumentList(Cursor &c, Frame &f) {
		std::vector<std::string> args;
		if (c.atEnd()) return args;
		do {
			// HyperCard allowed omitted middle arguments ("cmd a,,c"), which
			// arrive as empty strings.
			if (c.atEnd() || (c.peek()->kind == Token::Op && c.peek()->text == ",")) {
				args.push_back("");
			} else {
				args.push_back(expression(c, f));
			}
		} while (c.accept(","));
		return args;
	}

	/* Handler arguments: variable names pass their value, while a bare word
	 * with no variable ("newLink stack") is literal text, as HyperCard
	 * treated command parameters. */
	std::vector<std::string> handlerArguments(Cursor &c, Frame &f) {
		std::vector<std::string> args;
		if (c.atEnd()) return args;
		do {
			if (c.atEnd() || (c.peek()->kind == Token::Op && c.peek()->text == ",")) {
				args.push_back("");
				continue;
			}
			const Token *t = c.peek();
			const bool alone = !c.peek(1) || c.peek(1)->kind == Token::Newline
				|| (c.peek(1)->kind == Token::Op && c.peek(1)->text == ",");
			if (t && t->kind == Token::Word && alone && !variable(f, t->lower, false)
					&& !wordConstants().count(t->lower)) {
				args.push_back(c.take().text);
			} else {
				args.push_back(expression(c, f));
			}
		} while (c.accept(","));
		return args;
	}

	bool parseVisualSpec(Cursor &c, Frame &f, VisualEffect &effect) {
		(void)f;
		c.accept("effect");
		std::vector<std::string> words;
		while (!c.atEnd()) {
			if (c.is("to") || c.isAny({ "fast", "slow", "slowly", "very" })) break;
			const Token &t = c.take();
			if (t.kind != Token::Word && t.kind != Token::String) return false;
			words.push_back(lower(t.text));
		}
		if (words.empty()) return false;
		for (const std::string &word : words) {
			effect.effect += (effect.effect.empty() ? "" : " ") + word;
		}
		if (c.accept("very")) {
			if (c.accept("fast")) effect.speed = "very fast";
			else if (c.accept("slow") || c.accept("slowly")) effect.speed = "very slow";
			else return false;
		} else if (c.accept("fast")) {
			effect.speed = "fast";
		} else if (c.accept("slow") || c.accept("slowly")) {
			effect.speed = "slow";
		}
		if (c.accept("to")) {
			if (c.atEnd()) return false;
			const Token &t = c.take();
			if (t.kind != Token::Word && t.kind != Token::String) return false;
			effect.image = lower(t.text);
			if (effect.image == "grey") effect.image = "gray";
		}
		return true;
	}

	Flow command(Cursor &c, Frame &f) {
		const Token &first = c.take();
		if (first.kind != Token::Word) {
			fail("Can't understand " + quoted(first.text) + ".");
		}
		const std::string name = first.lower;
		if (name == "global") {
			do {
				const Token &v = c.take();
				f.globals.insert(v.lower);
				f.locals.erase(v.lower);
			} while (c.accept(","));
			endOfCommand(c, name);
			return Flow::Normal;
		}
		if (name == "exit") {
			if (c.accept("repeat")) return Flow::ExitRepeat;
			if (c.accept("to")) {
				c.accept("hypercard") || c.accept("zaccard");
				throw ExitAll{};
			}
			c.take();
			return Flow::ExitHandler;
		}
		if (name == "pass") {
			c.take();
			return Flow::Pass;
		}
		if (name == "return") {
			f.returnValue = c.atEnd() ? std::string() : expression(c, f);
			e.m_result = f.returnValue;
			endOfCommand(c, name);
			return Flow::Return;
		}
		if (name == "next" && c.accept("repeat")) {
			return Flow::NextRepeat;
		}
		/* HyperCard sends command statements up the message path as
		 * messages; a handler can intercept the command and either stop it
		 * or `pass` it on to HyperCard's built-in action. */
		static const std::set<std::string> kNotIntercepted = {
			"send", "do", "domenu",
		};
		const bool interceptable = (kBuiltinCommands.count(name) || kUnsupportedCommands.count(name))
			&& !kNotIntercepted.count(name) && !intercepting.count(name);
		if (interceptable) {
			std::vector<std::string> rawArgs;
			for (size_t i = c.pos; i < c.t.size(); i++) {
				const Token &token = c.t[i];
				if (token.kind == Token::Newline) continue;
				rawArgs.push_back(token.text);
			}
			std::string value;
			intercepting.insert(name);
			bool handled = false;
			try {
				handled = dispatch(f.me, name, rawArgs, false, f.target, value);
			} catch (...) {
				intercepting.erase(name);
				throw;
			}
			intercepting.erase(name);
			if (handled) {
				e.m_result = value;
				return Flow::Normal;
			}
		}
		if (name == "put") {
			const std::string value = expression(c, f);
			if (c.atEnd()) {
				host.setMessageBox(value);
				host.showMessageBox(true);
				return Flow::Normal;
			}
			const int mode = c.accept("into") ? 0 : c.accept("after") ? 1 : c.accept("before") ? 2 : -1;
			if (mode < 0) fail("Can't understand arguments of command put.");
			const Container k = container(c, f);
			endOfCommand(c, name);
			store(k, f, value, mode);
			return Flow::Normal;
		}
		if (name == "get") {
			const std::string value = expression(c, f);
			endOfCommand(c, name);
			setVariable(f, "it", value);
			return Flow::Normal;
		}
		if (name == "go") {
			goCommand(c, f);
			return Flow::Normal;
		}
		if (name == "answer") {
			if (c.accept("file")) {
				/* Home's New Link uses "answer file prompt of type filter"
				 * to choose a stack or document (handbook page 463). */
				const std::string prompt = c.is("of") || c.atEnd() ? std::string() : expression(c, f);
				std::string filter;
				if (c.accept("of")) {
					c.accept("type");
					filter = expression(c, f);
				}
				endOfCommand(c, name);
				std::string path;
				const bool chosen = host.answerFile(prompt, filter, path);
				setVariable(f, "it", chosen ? path : std::string());
				e.m_result = chosen ? "" : "Cancel";
				return Flow::Normal;
			}
			if (c.accept("folder")) {
				const std::string prompt = c.atEnd() ? std::string() : expression(c, f);
				endOfCommand(c, name);
				std::string path;
				const bool chosen = host.answerFolder(prompt, path);
				setVariable(f, "it", chosen ? path : std::string());
				e.m_result = chosen ? "" : "Cancel";
				return Flow::Normal;
			}
			if (c.accept("program")) {
				const std::string prompt = c.atEnd() ? std::string() : expression(c, f);
				std::string processType;
				if (c.accept("of")) {
					c.accept("type");
					processType = expression(c, f);
				}
				endOfCommand(c, name);
				std::string path;
				const bool chosen = host.answerProgram(prompt, processType, path);
				setVariable(f, "it", chosen ? path : std::string());
				e.m_result = chosen ? "" : "Cancel";
				return Flow::Normal;
			}
			const std::string prompt = expression(c, f);
			std::vector<std::string> buttons;
			if (c.accept("with")) {
				do {
					buttons.push_back(concatenation(c, f));
				} while (buttons.size() < 3 && c.accept("or"));
			}
			endOfCommand(c, name);
			if (buttons.empty()) buttons.push_back("OK");
			setVariable(f, "it", host.answer(prompt, buttons));
			return Flow::Normal;
		}
		if (name == "ask") {
			if (c.accept("file")) {
				const std::string prompt = expression(c, f);
				std::string initial;
				if (c.accept("with")) initial = expression(c, f);
				endOfCommand(c, name);
				std::string path;
				const bool chosen = host.askFile(prompt, initial, path);
				setVariable(f, "it", chosen ? path : std::string());
				e.m_result = chosen ? "" : "Cancel";
				return Flow::Normal;
			}
			if (c.accept("password")) {
				const bool clear = c.accept("clear");
				const std::string prompt = c.atEnd() ? std::string() : expression(c, f);
				std::string initial;
				if (c.accept("with")) initial = expression(c, f);
				endOfCommand(c, name);
				std::string reply;
				const bool ok = host.askPassword(prompt, initial, reply);
				if (ok) {
					setVariable(f, "it", clear ? reply : std::to_string(askPasswordHash(reply)));
				} else {
					setVariable(f, "it", "");
				}
				e.m_result = ok ? "" : "Cancel";
				return Flow::Normal;
			}
			const std::string prompt = expression(c, f);
			std::string initial;
			if (c.accept("with")) initial = expression(c, f);
			endOfCommand(c, name);
			std::string reply;
			const bool ok = host.ask(prompt, initial, reply);
			setVariable(f, "it", ok ? reply : std::string());
			e.m_result = ok ? "" : "Cancel";
			return Flow::Normal;
		}
		if (name == "beep") {
			const int times = c.atEnd() ? 1 : int(number(expression(c, f)));
			endOfCommand(c, name);
			for (int i = 0; i < std::min(times, 10); i++) host.beep();
			return Flow::Normal;
		}
		if (name == "open") {
			if (c.accept("printing")) {
				bool withDialog = false;
				if (c.accept("with")) {
					if (!c.accept("dialog")) fail("Expected dialog after \"with\" in open printing.");
					withDialog = true;
				}
				endOfCommand(c, name);
				e.m_result = host.beginPrinting(false, withDialog, {});
				return Flow::Normal;
			}
			if (c.accept("report")) {
				c.expect("printing", "Expected printing after report.");
				bool withDialog = false;
				std::string templateName;
				if (c.accept("with")) {
					if (c.accept("dialog")) {
						withDialog = true;
					} else if (c.accept("template")) {
						templateName = expression(c, f);
					} else {
						fail("Expected dialog or template after \"with\" in open report printing.");
					}
				}
				endOfCommand(c, name);
				e.m_result = host.beginPrinting(true, withDialog, templateName);
				return Flow::Normal;
			}
			bool fileOnly = false, stackOnly = false;
			if (c.accept("file")) fileOnly = true;
			else if (c.accept("stack")) stackOnly = true;
			const std::string target = c.atEnd() ? std::string() : expression(c, f);
			std::string withApp;
			if (c.accept("with")) withApp = expression(c, f);
			endOfCommand(c, name);
			if (fileOnly) {
				std::string error;
				e.m_result = host.openTextFile(target, error) ? ""
					: (error.empty() ? std::string("Can't open that file.") : error);
			} else {
				e.m_result = host.openDocument(target, withApp, stackOnly);
			}
			return Flow::Normal;
		}
		if (name == "read") {
			c.accept("from");
			c.accept("file");
			const std::string path = expression(c, f);
			TextReadRequest request;
			if (c.accept("at")) {
				request.hasStart = true;
				double n = number(expression(c, f));
				request.start = std::isfinite(n)
					? (long long)std::clamp(n, -1e12, 1e12) : 0;
			}
			if (c.accept("for")) {
				request.hasCount = true;
				double n = number(expression(c, f));
				request.count = std::isfinite(n) && n > 0
					? (long long)std::min(n, 1e12) : 0;
			} else if (c.accept("until")) {
				request.hasUntil = true;
				if (!c.accept("eof") && !c.accept("end")) {
					request.until = expression(c, f);
				}
			}
			endOfCommand(c, name);
			std::string data, error;
			const bool ok = host.readTextFile(path, request, data, error);
			setVariable(f, "it", data);
			e.m_result = ok ? "" : (error.empty() ? std::string("Can't read from file.") : error);
			return Flow::Normal;
		}
		if (name == "play") {
			if (c.accept("stop")) {
				c.pos = c.t.size();
				host.stopSound();
				return Flow::Normal;
			}
			std::string sound;
			if (!c.atEnd()) {
				sound = expression(c, f);
				while (c.accept(",") || c.accept("and")) {
					if (c.atEnd()) break;
					(void)expression(c, f);
				}
			}
			c.pos = c.t.size();
			host.playSound(sound);
			return Flow::Normal;
		}
		if (name == "export" || name == "import") {
			const bool exporting = name == "export";
			c.expect("paint", "Can't understand arguments of command " + name + ".");
			c.expect(exporting ? "to" : "from",
				"Can't understand arguments of command " + name + ".");
			c.expect("file", "Can't understand arguments of command " + name + ".");
			const std::string path = expression(c, f);
			endOfCommand(c, name);
			e.m_result = exporting ? host.exportPaint(path) : host.importPaint(path);
			return Flow::Normal;
		}
		if (name == "dial") {
			const std::string number = expression(c, f);
			bool modem = false;
			std::string modemCommands;
			if (c.accept("with")) {
				if (!c.accept("modem")) fail("Expected modem after \"with\" in dial.");
				modem = true;
				if (!c.atEnd()) modemCommands = expression(c, f);
			}
			endOfCommand(c, name);
			host.dial(number, modem, modemCommands);
			e.m_result = "";
			return Flow::Normal;
		}
		if (name == "keydown" || name == "commandkeydown" || name == "controlkey"
				|| name == "functionkey" || name == "arrowkey" || name == "enterinfield"
				|| name == "returninfield" || name == "enterkey" || name == "returnkey"
				|| name == "tabkey") {
			std::string arg;
			if (name == "keydown" || name == "commandkeydown" || name == "arrowkey") {
				arg = expression(c, f);
			} else if (name == "controlkey" || name == "functionkey") {
				arg = formatNumber(number(expression(c, f)));
			}
			endOfCommand(c, name);
			host.keyCommand(name, arg);
			e.m_result = "";
			return Flow::Normal;
		}
		if (name == "flash") {
			double count = 1;
			if (!c.atEnd()) count = number(expression(c, f));
			endOfCommand(c, name);
			host.flash(int(std::clamp(count, 1.0, 20.0)));
			e.m_result = "";
			return Flow::Normal;
		}
		if (name == "type") {
			const std::string text = expression(c, f);
			bool commandKey = false;
			if (c.accept("with")) {
				bool any = false;
				do {
					if (c.accept("commandkey") || c.accept("cmdkey")) {
						commandKey = true;
						any = true;
					} else if (c.accept("shiftkey") || c.accept("optionkey")
							|| c.accept("controlkey")) {
						any = true;
					} else {
						fail("Expected a modifier key after \"with\" in type.");
					}
				} while (c.accept(","));
				if (!any) fail("Expected commandKey after \"with\" in type.");
			}
			endOfCommand(c, name);
			host.typeText(text, commandKey);
			e.m_result = "";
			return Flow::Normal;
		}
		if (name == "drag") {
			c.expect("from", "Can't understand arguments of command drag.");
			auto pointText = [&]() {
				std::string value = expression(c, f);
				while (c.accept(",")) value += "," + expression(c, f);
				return value;
			};
			auto parsePoint = [&](const std::string &text, int &h, int &v) {
				const size_t comma = text.find(',');
				if (comma == std::string::npos) return false;
				double x = 0, y = 0;
				if (!toNumber(text.substr(0, comma), x) || !toNumber(text.substr(comma + 1), y)) {
					return false;
				}
				h = int(x);
				v = int(y);
				return true;
			};
			const std::string fromPoint = pointText();
			c.expect("to", "Can't understand arguments of command drag.");
			const std::string toPoint = pointText();
			bool shift = false, option = false, command = false;
			if (c.accept("with")) {
				do {
					if (c.accept("shiftkey")) shift = true;
					else if (c.accept("optionkey")) option = true;
					else if (c.accept("commandkey") || c.accept("cmdkey")) command = true;
					else fail("Can't understand " + quoted(c.atEnd() ? "with" : c.peek()->text)
						+ " after \"with\" in drag.");
				} while (c.accept(","));
			}
			endOfCommand(c, name);
			int fromH = 0, fromV = 0, toH = 0, toV = 0;
			if (!parsePoint(fromPoint, fromH, fromV) || !parsePoint(toPoint, toH, toV)) {
				fail("Expected a point (two numbers separated by a comma) in drag.");
			}
			host.drag(fromH, fromV, toH, toV, shift, option, command);
			e.m_result = "";
			return Flow::Normal;
		}
		if (name == "click") {
			/* Scripted clicks: "click at 443,310" presses the control at
			 * a card point (People at Leisure's loading panel and
			 * keyword fields), and "click at the clickLoc" selects the
			 * word under the pointer for Find. */
			c.accept("at");
			std::string where;
			if (!c.atEnd()) {
				where = expression(c, f);
				while (c.accept(",")) where += "," + expression(c, f);
			}
			endOfCommand(c, name);
			std::vector<double> values;
			size_t start = 0;
			for (size_t i = 0; i <= where.size(); i++) {
				if (i == where.size() || where[i] == ',') {
					double n = 0;
					if (toNumber(where.substr(start, i - start), n)) values.push_back(n);
					start = i + 1;
				}
			}
			if (values.size() >= 2) {
				const int h = int(values[0]), v = int(values[1]);
				if (!host.clickAt(h, v)) {
					ObjectRef part;
					const std::string selected = host.selectWordAt(h, v, part);
					if (!selected.empty()) {
						e.m_selectionPart = part;
						e.m_selectionText = selected;
						e.m_selectionLine = 1;
						e.m_selectionChunk = selected;
					}
				}
			}
			return Flow::Normal;
		}
		if (name == "picture") {
			const std::vector<std::string> args = argumentList(c, f);
			endOfCommand(c, name);
			const std::string file = args.size() > 0 ? args[0] : std::string();
			const std::string source = args.size() > 1 && !args[1].empty()
				? args[1] : std::string("file");
			const std::string style = args.size() > 2 && !args[2].empty()
				? args[2] : std::string("zoom");
			bool visible = true;
			int depth = 0;
			if (args.size() > 3 && !args[3].empty()) {
				double numberValue = 0;
				/* HyperCard 2.0-era picture calls (NLU's ShowThePict)
				 * put a bit depth where later versions expect the
				 * visible Boolean: "picture name,resource,roundRect,0". */
				if (args.size() == 4 && toNumber(args[3], numberValue)) {
					depth = int(numberValue);
				} else {
					visible = truth(args[3]);
				}
			}
			if (args.size() > 4 && !args[4].empty()) depth = int(number(args[4]));
			const bool floating = args.size() > 5 ? truth(args[5]) : false;
			e.m_result = host.showPicture(file, source, style, visible, depth, floating);
			return Flow::Normal;
		}
		if (name == "find") {
			bool whole = false;
			if (c.accept("whole")) {
				whole = true;
			} else {
				c.accept("chars") || c.accept("characters") || c.accept("words")
					|| c.accept("string") || c.accept("text");
			}
			const std::string text = expression(c, f);
			std::string field;
			if (c.accept("in")) {
				c.accept("field");
				field = expression(c, f);
			}
			endOfCommand(c, name);
			if (!host.findText(text, field, whole)) {
				e.m_result = "Not found";
				host.beep();
			} else {
				e.m_result = text;
			}
			return Flow::Normal;
		}
		if (name == "sort") {
			if (c.isAny({ "cards", "card", "cds", "cd" })) {
				c.accept("cards") || c.accept("card") || c.accept("cds") || c.accept("cd");
				int backgroundId = 0;
				if (c.accept("of") || c.accept("in")) {
					c.accept("this");
					if (c.accept("background") || c.accept("bkgnd") || c.accept("bg")) {
						ObjectRef bg = host.parent(host.thisCard());
						backgroundId = bg.layerId;
					}
				}
				bool ascending = true;
				bool numeric = false;
				while (c.isAny({ "ascending", "descending", "text", "numeric", "international", "datetime" })) {
					const std::string w = c.take().lower;
					if (w == "descending") ascending = false;
					else if (w == "numeric") numeric = true;
				}
				std::string field;
				if (c.accept("by")) {
					if (c.accept("background") || c.accept("bkgnd") || c.accept("bg")
							|| c.accept("card") || c.accept("cd")) {
						c.accept("field") || c.accept("fld");
					} else {
						c.accept("field") || c.accept("fld");
					}
					field = expression(c, f);
				}
				while (c.isAny({ "ascending", "descending", "text", "numeric", "international", "datetime" })) {
					const std::string w = c.take().lower;
					if (w == "descending") ascending = false;
					else if (w == "numeric") numeric = true;
				}
				endOfCommand(c, name);
				host.sortCards(field, ascending, numeric, backgroundId);
				return Flow::Normal;
			}
			/* "sort books", "sort items of cs numeric", "sort lines of list":
			 * sort a container's lines (the default) or another chunk type. */
			ChunkType chunk = ChunkType::Line;
			if (c.isAny({ "lines", "line" })) {
				c.take();
				c.expect("of", "Expected \"of\" after sort lines.");
			} else if (c.isAny({ "items", "item" })) {
				chunk = ChunkType::Item;
				c.take();
				c.expect("of", "Expected \"of\" after sort items.");
			} else if (c.isAny({ "words", "word" })) {
				chunk = ChunkType::Word;
				c.take();
				c.expect("of", "Expected \"of\" after sort words.");
			} else if (c.isAny({ "chars", "char", "characters", "character" })) {
				chunk = ChunkType::Char;
				c.take();
				c.expect("of", "Expected \"of\" after sort characters.");
			}
			const Container target = container(c, f);
			bool ascending = true;
			bool numeric = false;
			while (c.isAny({ "ascending", "descending", "text", "numeric", "international", "datetime" })) {
				const std::string w = c.take().lower;
				if (w == "descending") ascending = false;
				else if (w == "numeric") numeric = true;
			}
			endOfCommand(c, name);
			const std::string text = containerValue(target, f);
			if (text.empty()) return Flow::Normal;
			const char sep = chunk == ChunkType::Item ? delimiter() : '\r';
			std::vector<std::string> parts;
			if (chunk == ChunkType::Char) {
				for (char ch : text) parts.emplace_back(1, ch);
			} else if (chunk == ChunkType::Word) {
				const auto ranges = chunkRanges(text, chunk, delimiter());
				for (const auto &range : ranges) parts.push_back(text.substr(range.first, range.second - range.first));
			} else {
				const bool trailing = text.back() == sep;
				size_t start = 0;
				for (size_t i = 0; i <= text.size(); i++) {
					if (i != text.size() && text[i] != sep) continue;
					if (i == text.size() && start == text.size() && trailing) break;
					parts.push_back(text.substr(start, i - start));
					start = i + 1;
				}
			}
			const auto less = [&](const std::string &a, const std::string &b) {
				if (numeric) {
					double x = 0, y = 0;
					const bool nx = toNumber(a, x), ny = toNumber(b, y);
					if (nx && ny) return ascending ? x < y : x > y;
					if (nx != ny) return nx;
				}
				const int order = lower(a).compare(lower(b));
				return ascending ? order < 0 : order > 0;
			};
			std::stable_sort(parts.begin(), parts.end(), less);
			std::string sorted;
			if (chunk == ChunkType::Word) {
				for (const std::string &part : parts) {
					if (!sorted.empty()) sorted += ' ';
					sorted += part;
				}
			} else if (chunk == ChunkType::Char) {
				for (const std::string &part : parts) sorted += part;
			} else {
				for (size_t i = 0; i < parts.size(); i++) {
					if (i) sorted += sep;
					sorted += parts[i];
				}
				if (!text.empty() && text.back() == sep) sorted += sep;
			}
			store(target, f, sorted, 0);
			return Flow::Normal;
		}
		if (name == "save") {
			endOfCommand(c, name);
			if (!host.saveStack()) fail("The stack couldn't be saved.");
			return Flow::Normal;
		}
		if (name == "mark" || name == "unmark") {
			const bool marked = name == "mark";
			c.accept("card") || c.accept("cd");
			endOfCommand(c, name);
			host.markCard(marked);
			return Flow::Normal;
		}
		if (name == "help") {
			endOfCommand(c, name);
			host.showHelp();
			return Flow::Normal;
		}
		if (name == "reset") {
			if (c.accept("paint")) host.resetPaintProperties();
			else if (c.accept("printing")) host.resetPrintProperties();
			c.pos = c.t.size(); /* menus have nothing to reset */
			e.m_result = "";
			return Flow::Normal;
		}
		if (name == "close") {
			if (c.accept("printing")) {
				endOfCommand(c, name);
				e.m_result = host.endPrinting();
				return Flow::Normal;
			}
			if (c.accept("window")) {
				const std::string window = expression(c, f);
				endOfCommand(c, name);
				host.closeWindow(window);
				return Flow::Normal;
			}
			if (c.accept("file")) {
				const std::string path = expression(c, f);
				endOfCommand(c, name);
				std::string error;
				e.m_result = host.closeTextFile(path, error) ? ""
					: (error.empty() ? std::string("File not open.") : error);
				return Flow::Normal;
			}
			c.pos = c.t.size();
			host.closeStack();
			return Flow::Normal;
		}
		if (name == "create" || name == "delete") {
			if (c.accept("menu")) {
				const std::string menu = c.atEnd() ? std::string() : expression(c, f);
				endOfCommand(c, name);
				if (name == "create") host.createMenu(menu);
				else host.deleteMenu(menu);
				return Flow::Normal;
			}
			if (name == "create" && c.accept("stack")) {
				const std::string path = expression(c, f);
				int backgroundId = 0;
				if (c.accept("with")) {
					c.accept("this");
					if (c.accept("background") || c.accept("bkgnd") || c.accept("bg")) {
						backgroundId = host.parent(host.thisCard()).layerId;
					}
				}
				endOfCommand(c, name);
				if (!host.createStackFromBackground(path, backgroundId)) {
					e.m_result = "Failed to create the stack.";
				} else {
					e.m_result = "";
				}
				return Flow::Normal;
			}
			if (name == "delete") {
				if (c.accept("menuitem")) {
					const std::string item = expression(c, f);
					if (!c.accept("of")) c.accept("from");
					c.accept("the");
					c.accept("menu");
					const std::string menu = expression(c, f);
					endOfCommand(c, name);
					host.deleteMenuItem(menu, item);
					return Flow::Normal;
				}
				/* "delete last char of theText": the handbook's
				 * Delete command, page 420. */
				ChunkSpec spec;
				if (chunkSpec(c, f, spec)) {
					/* chunkSpec has already consumed the "of". */
					Container k;
					if (c.atEnd()) {
						k.kind = Container::Variable;
						k.var = "it";
					} else {
						k = container(c, f);
					}
					endOfCommand(c, name);
					const std::string text = containerValue(k, f);
					int from = 1, to = 1;
					resolveChunk(spec, text, from, to);
					const int count = chunkCount(text, spec.type, delimiter());
					if (count <= 0 || from < 1 || from > count) return Flow::Normal;
					if (to > count) to = count;
					if (to < from) to = from;
					store(k, f, chunkDelete(text, spec.type, from, to, delimiter()), 0);
					return Flow::Normal;
				}
				/* `delete [card|background] button|field ...`: remove the
				 * part from the current card or background. */
				ObjectRef part;
				if (objectReference(c, f, part, false)
						&& (part.kind == ObjectRef::Kind::Button
							|| part.kind == ObjectRef::Kind::Field)) {
					endOfCommand(c, name);
					std::string error;
					if (!host.deletePart(part, error)) {
						fail(error.empty() ? "ZacCard can't delete that part." : error);
					}
					e.m_result = "";
					return Flow::Normal;
				}
			}
		}
		if (name == "print") {
			if (c.atEnd()) fail("Expected what to print.");
			if (c.accept("all")) {
				c.expect("cards", "Expected cards after \"print all\".");
				endOfCommand(c, name);
				host.printAllCards();
				e.m_result = "";
				return Flow::Normal;
			}
			if (c.accept("marked")) {
				c.expect("cards", "Expected cards after \"print marked\".");
				endOfCommand(c, name);
				host.printMarkedCards();
				e.m_result = "";
				return Flow::Normal;
			}
			auto parsePoint = [&](int &x, int &y) {
				std::string text = expression(c, f);
				while (c.accept(",")) text += "," + expression(c, f);
				std::vector<double> values;
				size_t start = 0;
				for (size_t i = 0; i <= text.size(); i++) {
					if (i != text.size() && text[i] != ',') continue;
					double n = 0;
					if (!toNumber(text.substr(start, i - start), n)) fail("Expected a point here.");
					values.push_back(n);
					start = i + 1;
				}
				if (values.size() < 2) fail("Expected a point here.");
				x = int(values[0]);
				y = int(values[1]);
			};
			const size_t startPos = c.pos;
			static const std::set<std::string> kObjectWords = {
				"card", "cd", "this", "background", "bkgnd", "bg", "button", "btn",
				"field", "fld", "first", "second", "third", "fourth", "fifth", "sixth",
				"seventh", "eighth", "ninth", "tenth", "last", "next", "prev", "previous",
				"middle", "mid", "any",
			};
			const bool startsObject = c.peek() && c.peek()->kind == Token::Word
				&& kObjectWords.count(c.peek()->lower);
			if (startsObject) {
				ObjectRef ref;
				bool got = false;
				try {
					got = objectReference(c, f, ref, false);
				} catch (const ScriptError &err) {
					if (err.message.rfind("No such", 0) == 0) {
						e.m_result = err.message;
						c.pos = c.t.size();
						return Flow::Normal;
					}
					throw;
				}
				if (got && (ref.kind == ObjectRef::Kind::Field || ref.kind == ObjectRef::Kind::Button)
						&& c.atEnd()) {
					host.printPart(ref);
					e.m_result = "";
					return Flow::Normal;
				}
				if (got && ref.kind == ObjectRef::Kind::Card) {
					bool hasRect = false;
					int left = 0, top = 0, right = 0, bottom = 0;
					if (c.accept("from")) {
						int x1 = 0, y1 = 0, x2 = 0, y2 = 0;
						parsePoint(x1, y1);
						c.expect("to", "Expected \"to\" after print rectangle start.");
						parsePoint(x2, y2);
						hasRect = true;
						left = std::min(x1, x2);
						top = std::min(y1, y2);
						right = std::max(x1, x2);
						bottom = std::max(y1, y2);
					}
					endOfCommand(c, name);
					host.printCard(ref, hasRect, left, top, right, bottom);
					e.m_result = "";
					return Flow::Normal;
				}
				c.pos = startPos;
			}
			const std::string value = expression(c, f);
			if (c.accept("with")) {
				const std::string app = expression(c, f);
				endOfCommand(c, name);
				e.m_result = host.printFileWithApp(value, app);
				return Flow::Normal;
			}
			if (c.accept("cards")) {
				const int count = int(number(value));
				endOfCommand(c, name);
				host.printNextCards(count);
				e.m_result = "";
				return Flow::Normal;
			}
			endOfCommand(c, name);
			host.printText(value);
			e.m_result = "";
			return Flow::Normal;
		}
		if (name == "copy") {
			if (!c.accept("template")) fail("Expected template after copy.");
			const std::string templ = expression(c, f);
			c.expect("to", "Expected \"to stack\" in copy template.");
			c.accept("the");
			c.accept("stack");
			const std::string target = expression(c, f);
			endOfCommand(c, name);
			e.m_result = host.copyTemplate(templ, target);
			return Flow::Normal;
		}
		if (name == "run") {
			c.pos = c.t.size();
			e.m_result = "";
			return Flow::Normal;
		}
		if (name == "request") {
			if (c.accept("appleevent")) {
				c.pos = c.t.size();
				setVariable(f, "it", "");
				e.m_result = "No current Apple event";
				return Flow::Normal;
			}
			const std::string expr = expression(c, f);
			bool local = false;
			std::string program;
			if (c.accept("from") || c.accept("of")) {
				if (c.accept("this")) {
					c.expect("program", "Expected program after this in request.");
					local = true;
				} else if (c.accept("program")) {
					program = expression(c, f);
					const std::string l = lower(program);
					local = l == "hypercard" || l == "zaccard" || l == "zaccard 9";
				} else {
					fail("Expected program after of/from in request.");
				}
			} else {
				local = true;
			}
			endOfCommand(c, name);
			if (local) {
				setVariable(f, "it", evaluateText(expr, f));
				e.m_result = "";
			} else {
				setVariable(f, "it", "");
				e.m_result = "Couldn't find that program.";
			}
			return Flow::Normal;
		}
		if (name == "reply") {
			c.accept("error");
			if (!c.atEnd()) {
				(void)expression(c, f);
				if (c.accept("with")) {
					c.accept("keyword");
					(void)expression(c, f);
				}
			}
			c.pos = c.t.size();
			e.m_result = "No current Apple event";
			return Flow::Normal;
		}
		if (name == "domenu") {
			/* `doMenu menuItem[, menuName]` is both a command and a message:
			 * a stack handler such as Home's `on doMenu menuItem, menuName`
			 * runs first, and `pass doMenu` reaches HyperCard's own menu. */
			const std::vector<std::string> args = handlerArguments(c, f);
			endOfCommand(c, name);
			std::string value;
			if (dispatch(f.me, name, args, false, f.target, value)) {
				e.m_result = value;
				return Flow::Normal;
			}
			host.doMenu(args.empty() ? std::string() : args[0]);
			e.m_result = "";
			return Flow::Normal;
		}
		if (name == "enable" || name == "disable") {
			/* Apple's stacks enable and disable buttons and menu items
			 * by name. */
			const size_t start = c.pos;
			c.accept("the");
			c.accept("menu");
			std::string item, menu;
			if (menuItemBody(c, f, item, menu)) {
				endOfCommand(c, name);
				host.setMenuItem(menu, item, "enabled", name == "enable" ? "true" : "false");
				return Flow::Normal;
			}
			c.pos = start;
			ObjectRef ref;
			objectReference(c, f, ref, true);
			endOfCommand(c, name);
			std::string error;
			if (!host.setProperty(ref, "enabled", name == "enable" ? "true" : "false", error)) {
				fail(error.empty() ? "Can't " + name + " that." : error);
			}
			return Flow::Normal;
		}
		if (name == "add" || name == "subtract") {
			const double amount = number(expression(c, f));
			c.expect(name == "add" ? "to" : "from", "Can't understand arguments of command " + name + ".");
			const Container k = container(c, f);
			endOfCommand(c, name);
			const double base = number(containerValue(k, f));
			store(k, f, formatNumber(name == "add" ? base + amount : base - amount), 0);
			return Flow::Normal;
		}
		if (name == "multiply" || name == "divide") {
			const Container k = container(c, f);
			c.expect("by", "Can't understand arguments of command " + name + ".");
			const double amount = number(expression(c, f));
			endOfCommand(c, name);
			const double base = number(containerValue(k, f));
			if (name == "divide" && amount == 0) fail("Can't divide by zero.");
			store(k, f, formatNumber(name == "multiply" ? base * amount : base / amount), 0);
			return Flow::Normal;
		}
		if (name == "visual") {
			VisualEffect effect;
			if (!parseVisualSpec(c, f, effect)) {
				fail("Can't understand arguments of command visual.");
			}
			endOfCommand(c, name);
			f.visualEffects.push_back(effect);
			return Flow::Normal;
		}
		if (name == "unlock") {
			if (c.accept("screen") && c.accept("with")) {
				VisualEffect effect;
				if (!parseVisualSpec(c, f, effect)) {
					fail("Can't understand arguments of command unlock.");
				}
				f.visualEffects.push_back(effect);
			}
			c.pos = c.t.size();
			return Flow::Normal;
		}
		if (name == "lock") {
			c.pos = c.t.size();
			return Flow::Normal;
		}
		if (name == "choose") {
			std::string tool;
			while (!c.atEnd()) tool += (tool.empty() ? "" : " ") + c.take().lower;
			host.chooseTool(tool);
			return Flow::Normal;
		}
		if (name == "select") {
			if (c.accept("empty")) {
				endOfCommand(c, name);
				if (e.m_selectionPart.valid() && host.preserveSelectionOnEmpty(e.m_selectionPart)) {
					return Flow::Normal;
				}
				e.m_selectionPart = ObjectRef();
				e.m_selectionText.clear();
				e.m_selectionChunk.clear();
				e.m_selectionLine = 0;
				host.selectionChanged(ObjectRef(), 0, 0);
				host.selectFieldRange(ObjectRef(), 0, 0);
				return Flow::Normal;
			}
			const bool before = c.accept("before");
			const bool after = !before && c.accept("after");
			bool textOnly = false;
			if ((before || after) && c.is("text") && c.is("of", 1)) {
				c.pos += 2;
				textOnly = true;
			} else if (!before && !after && c.is("text") && c.is("of", 1)) {
				c.pos += 2;
				textOnly = true;
			}
			Container k = container(c, f);
			endOfCommand(c, name);
			if (k.kind != Container::Part) return Flow::Normal;
			if (!textOnly && !before && !after && k.chunks.empty()) {
				/* select [button | field] selects the object itself. */
				e.m_selectionPart = ObjectRef();
				e.m_selectionText.clear();
				e.m_selectionChunk.clear();
				e.m_selectionLine = 0;
				host.selectionChanged(ObjectRef(), 0, 0);
				host.selectPart(k.part);
				return Flow::Normal;
			}
			/* "select char 1 to 25 of line 3 of card field id 6": the
			 * Select command records a text selection; the selectedLine,
			 * selectedText, selectedChunk and selectedField functions read
			 * it (handbook pages 740-752). */
			const std::string whole = containerBase(k, f);
			size_t startOffset = 0, endOffset = whole.size();
			if (!textOnly && !k.chunks.empty()) {
				std::string current = whole;
				size_t absolute = 0;
				bool valid = true;
				for (const ChunkSpec &spec : k.chunks) {
					int from = 1, to = 1;
					resolveChunk(spec, current, from, to);
					const std::vector<std::pair<size_t, size_t>> ranges =
						chunkRanges(current, spec.type, delimiter());
					if (from < 1 || size_t(from) > ranges.size()) { valid = false; break; }
					if (to < from) to = from;
					if (size_t(to) > ranges.size()) to = int(ranges.size());
					const size_t localStart = ranges[size_t(from - 1)].first;
					const size_t localEnd = ranges[size_t(to - 1)].second;
					startOffset = absolute + localStart;
					endOffset = absolute + localEnd;
					absolute = startOffset;
					current = current.substr(localStart, localEnd - localStart);
				}
				if (!valid) { startOffset = 0; endOffset = 0; }
			}
			if (before || after) {
				const size_t point = before ? startOffset : endOffset;
				startOffset = endOffset = point;
			}
			const auto lineAt = [&](size_t offset) {
				int line = 1;
				for (size_t i = 0; i < offset && i < whole.size(); i++) {
					if (whole[i] == '\r') line++;
				}
				return line;
			};
			const int line = lineAt(startOffset);
			const int lineTo = endOffset > startOffset ? lineAt(endOffset - 1) : line;
			if (k.part.kind == ObjectRef::Kind::Button) {
				/* select line N of popup button: choose one menu item; it does
				 * not become a field text selection. */
				if (!k.chunks.empty() && !textOnly && !before && !after) {
					host.selectPartLine(k.part, line, lineTo);
				}
				return Flow::Normal;
			}
			e.m_selectionPart = k.part;
			e.m_selectionLine = line;
			e.m_selectionText = (before || after) ? std::string()
				: (textOnly ? whole : whole.substr(startOffset, endOffset - startOffset));
			const std::string fieldExpr = std::string(k.part.backgroundPart ? "bkgnd field" : "card field")
				+ " id " + std::to_string(k.part.partId);
			e.m_selectionChunk = std::string("line ") + std::to_string(line)
				+ (lineTo > line ? " to " + std::to_string(lineTo) : "") + " of " + fieldExpr;
			host.selectionChanged(e.m_selectionPart, line, lineTo);
			host.selectFieldRange(k.part, int(startOffset), int(endOffset));
			return Flow::Normal;
		}
		if ((name == "start" || name == "stop") && c.accept("using")) {
			const bool start = name == "start";
			c.accept("stack"); /* usually present; "start using this stack" omits it */
			bool thisStack = false;
			std::string which;
			if (c.is("this") && c.is("stack", 1)) {
				c.pos += 2;
				thisStack = true;
			} else if (c.is("me") && !c.peek(1)) {
				c.pos++;
				if (f.me.kind == ObjectRef::Kind::Stack && f.me.stackWindow != 0
						&& !host.property(f.me, "long name", which)) {
					host.property(f.me, "short name", which);
				}
				if (which.empty()) thisStack = true;
			} else if (c.atEnd()) {
				fail("Expected a stack after \"" + name + " using\".");
			} else {
				which = expression(c, f);
			}
			endOfCommand(c, name);
			std::string error;
			if (start) {
				if (host.startUsingStack(which, thisStack, error)) {
					e.m_result = "";
				} else {
					e.m_result = error.empty() ? "Can't start using that stack." : error;
				}
			} else {
				host.stopUsingStack(which, thisStack);
				e.m_result = "";
			}
			return Flow::Normal;
		}
		if (name == "wait") {
			waitCommand(c, f);
			return Flow::Normal;
		}
		if (name == "debug") {
			if (!c.accept("checkpoint")) {
				fail("Can't understand arguments of command debug.");
			}
			endOfCommand(c, name);
			debugPause(f, "checkpoint");
			e.m_result = "";
			return Flow::Normal;
		}
		if (name == "edit") {
			c.accept("the");
			c.expect("script", "Can't understand arguments of command edit.");
			c.expect("of", "Can't understand arguments of command edit.");
			ObjectRef ref;
			objectReference(c, f, ref, true);
			endOfCommand(c, name);
			host.editScript(ref);
			e.m_result = "";
			return Flow::Normal;
		}
		if (name == "write") {
			const std::string text = expression(c, f);
			c.expect("to", "Can't understand arguments of command write.");
			c.expect("file", "Can't understand arguments of command write.");
			const std::string path = expression(c, f);
			TextWriteRequest request;
			if (c.accept("at")) {
				request.hasOffset = true;
				if (c.accept("eof") || c.accept("end")) {
					request.atEnd = true;
				} else {
					double n = number(expression(c, f));
					request.offset = std::isfinite(n)
						? (long long)std::clamp(n, -1e12, 1e12) : 0;
				}
			}
			endOfCommand(c, name);
			std::string error;
			const bool ok = host.writeTextFile(path, text, request, error);
			e.m_result = ok ? "" : (error.empty() ? std::string("Error writing to file.") : error);
			return Flow::Normal;
		}
		if (name == "convert") {
			convertCommand(c, f);
			return Flow::Normal;
		}
		if (name == "show" || name == "hide") {
			const bool show = name == "show";
			if (isMessageBox(c)) {
				endOfCommand(c, name);
				host.showMessageBox(show);
				return Flow::Normal;
			}
			if (c.accept("window")) {
				const std::string name = expression(c, f);
				endOfCommand(c, show ? "show" : "hide");
				if (show) host.showWindow(name);
				else host.hideWindow(name);
				return Flow::Normal;
			}
			if ((c.is("message") || c.is("variable")) && c.is("watcher", 1)) {
				const bool message = c.peek()->lower == "message";
				c.pos += 2;
				endOfCommand(c, show ? "show" : "hide");
				if (show) host.showWindow(message ? "Message Watcher" : "Variable Watcher");
				else host.hideWindow(message ? "Message Watcher" : "Variable Watcher");
				return Flow::Normal;
			}
			if (c.isAny({ "menubar", "titlebar", "groups", "all", "tool", "pattern", "picture", "pict" })
					|| c.isAny({ "picture", "pict" }, 1)
					|| (c.isAny({ "message", "scroll", "tool", "pattern", "menu", "card" })
						&& c.is("window", 1))) {
				c.pos = c.t.size(); /* not shown or hidden by ZacCard yet */
				return Flow::Normal;
			}
			ObjectRef ref;
			objectReference(c, f, ref, true);
			if (c.accept("at")) {
				c.pos = c.t.size();
			}
			endOfCommand(c, name);
			std::string error;
			if (!host.setProperty(ref, "visible", boolean(show), error)) fail(error);
			return Flow::Normal;
		}
		if (name == "set") {
			setCommand(c, f);
			return Flow::Normal;
		}
		if (name == "send") {
			const std::string message = expression(c, f);
			ObjectRef target = f.me;
			if (c.accept("to")) {
				if (c.accept("window")) {
					const std::string window = expression(c, f);
					endOfCommand(c, name);
					std::string value, externalError;
					if (!host.sendWindowMessage(window, message, value, externalError)) {
						fail("No such window.");
					}
					if (!externalError.empty()) fail(externalError);
					e.m_result = value;
					return Flow::Normal;
				} else if (c.isAny({ "hypercard", "zaccard" })) {
					c.pos++;
					target = ObjectRef();
				} else {
					objectReference(c, f, target, true);
				}
			}
			endOfCommand(c, name);
			sendText(message, target, f);
			return Flow::Normal;
		}
		if (name == "push") {
			ObjectRef card = host.thisCard();
			if (c.accept("recent") || c.accept("forth")) {
				/* HyperCard's recent-card list. The top of it is where we
				 * are; old Home stacks (and the MerryXmas script) push it
				 * when they open. */
				c.accept("card") || c.accept("cd");
			} else if (!c.atEnd()) {
				objectReference(c, f, card, true);
			}
			endOfCommand(c, name);
			if (card.stackWindow == 0) card.stackWindow = host.hostWindowId();
			std::vector<ObjectRef> &pushed = sharedPushedCards();
			if (pushed.size() < 20) pushed.push_back(card);
			return Flow::Normal;
		}
		if (name == "pop") {
			c.accept("card") || c.accept("cd");
			/* "pop card into theCard": put the card's long name in the
			 * container instead of going there (handbook page 412). */
			Container destination;
			const bool into = c.accept("into") || c.accept("after") || c.accept("before");
			if (into) destination = container(c, f);
			endOfCommand(c, name);
			std::vector<ObjectRef> &pushed = sharedPushedCards();
			if (!pushed.empty()) {
				const ObjectRef card = pushed.back();
				pushed.pop_back();
				if (into) {
					std::string name;
					if (!host.property(card, "long name", name)) name = objectName(card);
					store(destination, f, name, 0);
				} else {
					host.goTo(card);
				}
			}
			return Flow::Normal;
		}
		if (name == "do") {
			const std::string text = expression(c, f);
			if (c.accept("as")) {
				if (c.atEnd()) fail("Expected a scripting language after \"as\".");
				(void)c.take();
			}
			endOfCommand(c, name);
			const Script script = compile("on do\r" + text + "\rend do");
			if (!script.error.empty()) fail(script.error);
			if (!script.handlers.empty()) {
				return block(script.handlers[0].body, f);
			}
			return Flow::Normal;
		}
		/* Stack Templates' palette XCMD: ZacCard's window plays its part. */
		if (name == "stacktemplatepal") {
			const std::vector<std::string> args = argumentList(c, f);
			endOfCommand(c, name);
			const std::string top = args.size() > 0 ? args[0] : "Create Stack";
			const std::string bottom = args.size() > 1 ? args[1] : "Templates";
			int x = 0, y = 0;
			if (args.size() > 2) x = int(number(args[2]));
			if (args.size() > 3) y = int(number(args[3]));
			host.showTemplatePalette(top, bottom, x, y);
			sharedGlobals()["havestacktemplatepal"] = "true";
			sharedGlobals()["stacktemplatepalloc"] = std::to_string(x) + "," + std::to_string(y);
			return Flow::Normal;
		}
		/* Native Super Grouper and Window Manager replace Power Tools'
		 * NewPalette windows. */
		if (name == "palette") {
			const std::string which = expression(c, f);
			int x = 0, y = 0;
			bool hasPoint = false;
			if (c.accept(",") && !c.atEnd()) {
				const std::string point = expression(c, f);
				const size_t comma = point.find(',');
				double px = 0, py = 0;
				if (comma != std::string::npos
						&& toNumber(point.substr(0, comma), px)
						&& toNumber(point.substr(comma + 1), py)) {
					x = int(px);
					y = int(py);
					hasPoint = true;
				}
			}
			endOfCommand(c, name);
			(void)host.showPalette(which, x, y, hasPoint);
			e.m_result = "";
			return Flow::Normal;
		}
		/* Color Tools' non-AddColor helpers.  There is no separate 32-bit
		 * QuickDraw or clicker here, but 8-bit color is available. */
		if (name == "enviro") {
			c.pos = c.t.size();
			e.m_result = "8";
			return Flow::Normal;
		}
		if (name == "editor" || name == "clicker" || name == "display") {
			c.pos = c.t.size();
			return Flow::Normal;
		}
		/* Power Tools' GeneralPalette XCMD: the navigation palette. */
		if (name == "generalpalette") {
			const std::vector<std::string> args = argumentList(c, f);
			endOfCommand(c, name);
			const std::string center = args.size() > 0 ? args[0] : "List of Tools";
			int x = 0, y = 0;
			if (args.size() > 1) x = int(number(args[1]));
			if (args.size() > 2) y = int(number(args[2]));
			host.showGeneralPalette(center, x, y);
			sharedGlobals()["havegeneralpalette"] = "true";
			sharedGlobals()["generalpaletteloc"] = std::to_string(x) + "," + std::to_string(y);
			return Flow::Normal;
		}
		if (name == "opencolortools") {
			c.pos = c.t.size();
			host.addColor("palette", {});
			return Flow::Normal;
		}
		/* AddColor: the selector is the first argument, then comma-separated
		 * parameters.  "AddColorpalette" and "AddColormode" are the same
		 * XCMD with a joined selector. */
		if (name.rfind("addcolor", 0) == 0) {
			const bool plain = name == "addcolor";
			std::string selector = plain
				? (c.atEnd() ? std::string() : expression(c, f))
				: name.substr(8);
			std::vector<std::string> args;
			if (c.accept(",")) args = handlerArguments(c, f);
			else if (!plain && !c.atEnd()) args = handlerArguments(c, f);
			endOfCommand(c, name);
			e.m_result = host.addColor(selector, args);
			return Flow::Normal;
		}
		/* Anything else is a message, sent up the path from me. */
		const std::vector<std::string> args = handlerArguments(c, f);
		endOfCommand(c, name);
		std::string value;
		/* `target` stays the object that received the original message
		 * through handlers the first one calls; ReadyMade Buttons uses
		 * "top of target" inside currentLine, called from goCard. */
		if (dispatch(f.me, name, args, false, f.target, value)) {
			e.m_result = value;
			return Flow::Normal;
		}
		/* An XCMD is a global command, not a handler on the message path.
		 * The host owns its execution; a refusal here preserves HyperCard's
		 * usual error for a command nobody knows. */
		std::string externalError;
		if (callExternal(f, name, args, false, value, externalError)) {
			if (!externalError.empty()) fail(externalError);
			e.m_result = value;
			return Flow::Normal;
		}
		if (kUnsupportedCommands.count(name)) {
			fail("ZacCard can't do the " + quoted(first.text) + " command yet.");
		}
		fail("Can't understand " + quoted(first.text) + ".");
	}

	/* Message arguments are mostly literal text: Home's menu sends
	 * "NewLink stack", and that "stack" must not be read as this stack. */
	std::vector<std::string> messageArguments(Cursor &c, Frame &f) {
		std::vector<std::string> args;
		if (c.atEnd()) return args;
		do {
			const Token *t = c.peek();
			const bool alone = !c.peek(1) || c.peek(1)->kind == Token::Newline
				|| (c.peek(1)->kind == Token::Op && c.peek(1)->text == ",");
			if (t && t->kind == Token::Word && alone) {
				args.push_back(c.take().text);
			} else {
				args.push_back(expression(c, f));
			}
		} while (c.accept(","));
		return args;
	}

	void sendText(const std::string &message, const ObjectRef &target, Frame &f) {
		const std::vector<Token> tokens = tokenize(message);
		if (tokens.empty() || tokens[0].kind != Token::Word) return;
		Cursor c{ tokens };
		const std::string name = c.take().lower;
		std::vector<std::string> args;
		bool parsed = true;
		try {
			args = messageArguments(c, f);
		} catch (const ScriptError &) {
			parsed = false;
		}
		std::string value;
		if (parsed && target.valid() && dispatch(target, name, args, false, target, value)) {
			e.m_result = value;
			return;
		}
		std::string externalError;
		if (parsed && callExternal(f, name, args, false, value, externalError)) {
			if (!externalError.empty()) fail(externalError);
			e.m_result = value;
			return;
		}
		if (kBuiltinCommands.count(name)) {
			/* Nobody handled it: HyperCard itself runs the command. */
			Frame inner = f;
			inner.me = target.valid() ? target : f.me;
			Cursor all{ tokens };
			command(all, inner);
			return;
		}
		if (!parsed) {
			/* Parse it once more for HyperCard's own error message. */
			Cursor again{ tokens };
			again.take();
			(void)messageArguments(again, f);
		}
	}

	/* `${first} [and second]` date/time formats after from or to. */
	void mergeFormatSpec(FormatSpec &spec, const FormatSpec &part) {
		if (part.seconds || part.dateItems) {
			if (spec.hasDate || spec.hasTime || spec.seconds || spec.dateItems) {
				fail("Can't combine those date and time formats.");
			}
			spec.seconds = part.seconds;
			spec.dateItems = part.dateItems;
			return;
		}
		if (part.hasDate) {
			if (spec.hasDate || spec.seconds || spec.dateItems) {
				fail("Can't combine those date and time formats.");
			}
			spec.hasDate = true;
			spec.dateStyle = part.dateStyle;
			spec.dateAutoInput = part.dateAutoInput;
		}
		if (part.hasTime) {
			if (spec.hasTime || spec.seconds || spec.dateItems) {
				fail("Can't combine those date and time formats.");
			}
			spec.hasTime = true;
			spec.timeStyle = part.timeStyle;
		}
	}

	FormatSpec parseOneFormat(Cursor &c, bool forInput) {
		FormatSpec spec;
		std::string adjective;
		if (c.isAny({ "long", "short", "abbr", "abbrev", "abbreviated" })) {
			adjective = c.take().lower;
		}
		const Token *next = c.peek();
		if (!next) fail("Expected a date or time format here.");
		if (next->kind == Token::String) {
			if (!adjective.empty()) {
				fail("Expected a date or time after " + quoted(adjective) + ".");
			}
			const std::string text = next->text;
			c.pos++;
			Cursor sub{ tokenize(text) };
			if (sub.atEnd()) fail("Expected a date or time format here.");
			FormatSpec inner = parseFormat(sub, forInput);
			if (!sub.atEnd()) {
				fail("Can't understand " + quoted(sub.peek()->text) + " in a date format.");
			}
			return inner;
		}
		const Token &word = c.take();
		if (word.kind != Token::Word) fail("Expected a date or time format here.");
		const std::string type = word.lower;
		if (type == "date" || type == "time") {
			if (adjective.empty()) {
				if (type == "date") {
					spec.hasDate = true;
					spec.dateStyle = DateStyle::Short;
					if (forInput) spec.dateAutoInput = true;
				} else {
					spec.hasTime = true;
					spec.timeStyle = TimeStyle::Short;
				}
				return spec;
			}
			if (adjective != "long" && adjective != "short" && adjective != "abbr"
					&& adjective != "abbrev" && adjective != "abbreviated") {
				fail("Unknown date or time format " + quoted(adjective + " " + type) + ".");
			}
			if (type == "date") {
				spec.hasDate = true;
				spec.dateStyle = adjective == "long" ? DateStyle::Long
					: adjective == "short" ? DateStyle::Short : DateStyle::Abbr;
			} else {
				spec.hasTime = true;
				spec.timeStyle = adjective == "long" ? TimeStyle::Long : TimeStyle::Short;
			}
			return spec;
		}
		if (!adjective.empty()) {
			fail("Unknown date or time format " + quoted(adjective + " " + word.text) + ".");
		}
		if (type == "dateitems") {
			spec.dateItems = true;
			return spec;
		}
		if (type == "seconds" || type == "secs") {
			spec.seconds = true;
			return spec;
		}
		fail("Unknown date or time format " + quoted(word.text) + ".");
	}

	FormatSpec parseFormat(Cursor &c, bool forInput) {
		FormatSpec spec;
		mergeFormatSpec(spec, parseOneFormat(c, forInput));
		while (c.accept("and")) {
			mergeFormatSpec(spec, parseOneFormat(c, forInput));
		}
		return spec;
	}

	void convertCommand(Cursor &c, Frame &f) {
		const size_t start = c.pos;
		Container target;
		bool intoContainer = false;
		try {
			Container trial = container(c, f);
			if (c.is("from") || c.is("to")) {
				target = trial;
				intoContainer = true;
			} else {
				c.pos = start;
			}
		} catch (const ScriptError &) {
			c.pos = start;
		}
		const std::string input = intoContainer ? containerValue(target, f) : expression(c, f);
		FormatSpec from;
		bool hasFrom = false;
		if (c.accept("from")) {
			from = parseFormat(c, true);
			hasFrom = true;
		}
		c.expect("to", "Can't understand arguments of command convert.");
		const FormatSpec to = parseFormat(c, false);
		endOfCommand(c, "convert");
		DateTimeValue value;
		const bool parsed = hasFrom ? parseSourceDateTime(input, from, value)
			: parseAutoDateTime(input, value);
		if (!parsed) {
			e.m_result = "Invalid date";
			return;
		}
		std::string output;
		if (!formatDateTime(value, to, output)) {
			e.m_result = "Invalid date";
			return;
		}
		if (intoContainer) store(target, f, output, 0);
		else setVariable(f, "it", output);
		e.m_result = "";
	}

	void goCommand(Cursor &c, Frame &f) {
		c.accept("to");
		if (c.accept("back")) {
			endOfCommand(c, "go");
			if (!f.visualEffects.empty()) {
				host.setVisualEffects(f.visualEffects);
				f.visualEffects.clear();
			}
			host.goBack();
			return;
		}
		if (c.accept("home")) {
			endOfCommand(c, "go");
			host.showHome();
			return;
		}
		if (c.accept("help")) {
			endOfCommand(c, "go");
			host.showHelp();
			return;
		}
		if (c.isAny({ "forth", "recent" })) {
			c.pos++;
			c.accept("card");
			endOfCommand(c, "go");
			if (!f.visualEffects.empty()) {
				host.setVisualEffects(f.visualEffects);
				f.visualEffects.clear();
			}
			host.goForth();
			e.m_result = "";
			return;
		}
		ObjectRef card;
		bool found;
		std::string stackDestination;
		const size_t start = c.pos;
		if (c.isAny({ "next", "prev", "previous", "first", "last", "middle", "mid", "any" })
				&& !c.isAny({ "card", "cd", "background", "bkgnd", "bg" }, 1)) {
			/* "go next": the card is implied */
			ObjectSpec spec;
			const std::string w = c.take().lower;
			spec.by = w == "next" ? ObjectSpec::By::Next : (w == "prev" || w == "previous") ? ObjectSpec::By::Prev
				: w == "first" ? ObjectSpec::By::First : w == "last" ? ObjectSpec::By::Last
				: w == "any" ? ObjectSpec::By::Any : ObjectSpec::By::Middle;
			found = host.resolve(spec, card);
		} else if (c.is("stack") || (c.is("this") && c.is("stack", 1))) {
			const bool thisStack = c.accept("this");
			c.pos++;
			if (!c.atEnd()) {
				const std::string name = expression(c, f);
				std::string current;
				ObjectRef stack;
				ObjectSpec spec;
				spec.type = ObjectSpec::Type::Stack;
				host.resolve(spec, stack);
				host.property(stack, "short name", current);
				/* "in a new window" is accepted: ZacCard opens each
				 * stack in its own window anyway. */
				if (c.accept("in")) {
					c.accept("a") || c.accept("an");
					c.accept("new");
					c.accept("window");
				}
				if (!equalNoCase(name, current) && !host.openStack(name)) {
					endOfCommand(c, "go");
					e.m_result = "No such stack.";
					return;
				}
			} else if (!thisStack) {
				endOfCommand(c, "go");
				e.m_result = "No such stack.";
				return;
			}
			endOfCommand(c, "go");
			e.m_result = "";
			return;
		} else {
			try {
				found = objectReference(c, f, card, false);
				if (!found) {
					/* "go 3", "go "Index"": a card by number or name */
					c.pos = start;
					ObjectSpec spec;
					spec.value = expression(c, f);
					double n;
					spec.by = toNumber(spec.value, n) ? ObjectSpec::By::Number : ObjectSpec::By::Name;
					stackDestination = spec.by == ObjectSpec::By::Name ? spec.value : std::string();
					found = host.resolve(spec, card);
				}
			} catch (const ScriptError &err) {
				if (err.message.rfind("No such", 0) != 0) throw;
				found = false;
				c.pos = c.t.size();
			}
		}
		/* "in a new window" is accepted: ZacCard opens each stack in its
		 * own window anyway.  Help buttons use
		 * "go to card ... of stack ... in a new window". */
		if (c.accept("in")) {
			c.accept("a") || c.accept("an");
			c.accept("new");
			c.accept("window");
		}
		if (c.is("of")) fail("ZacCard can't go to other stacks yet.");
		endOfCommand(c, "go");
		if (!found && !stackDestination.empty()) {
			/* "go "Address"" opens that stack at its first card; the
			 * handbook explains this on page 408 and Home's links use a
			 * bare stack name. */
			if (host.openStack(stackDestination)) {
				e.m_result = "";
				return;
			}
		}
		if (!found || (card.kind != ObjectRef::Kind::Card && card.kind != ObjectRef::Kind::Background)) {
			e.m_result = "No such card.";
			return;
		}
		e.m_result = "";
		if (!f.visualEffects.empty()) {
			host.setVisualEffects(f.visualEffects);
			f.visualEffects.clear();
		}
		host.goTo(card);
	}

	void waitCommand(Cursor &c, Frame &f) {
		c.accept("for");
		if (c.is("until") || c.is("while")) {
			const bool until = c.take().lower == "until";
			const size_t start = c.pos;
			for (int i = 0; i < 60 * 60; i++) {
				c.pos = start;
				if (truth(expression(c, f)) == until) {
					return;
				}
				step();
				host.wait(1);
			}
			fail("The script was stopped: it waited too long.");
		}
		double amount = number(expression(c, f));
		if (c.isAny({ "seconds", "second", "secs", "sec" })) {
			c.pos++;
			amount *= 60;
		} else {
			c.accept("ticks") || c.accept("tick");
		}
		endOfCommand(c, "wait");
		host.wait(int(std::clamp(amount, 0.0, 60.0 * 60)));
	}

	/* "menuItem "Undo" of menu "Edit"" and "last menuItem of menu
	 * "Templates"": a menu item named by name or by its place. */
	bool menuItemBody(Cursor &c, Frame &f, std::string &item, std::string &menu) {
		const size_t start = c.pos;
		std::string ordinal;
		if (c.isAny({ "last", "first", "middle", "mid" })) {
			ordinal = c.take().lower;
			if (ordinal == "mid") ordinal = "middle";
		}
		if (!c.accept("menuitem")) {
			c.pos = start;
			return false;
		}
		if (ordinal.empty()) {
			item = expression(c, f);
		} else {
			item = "__" + ordinal + "__";
		}
		if (!c.accept("of")) {
			c.pos = start;
			return false;
		}
		c.accept("the");
		c.accept("menu");
		menu = expression(c, f);
		return true;
	}

	bool menuItemReference(Cursor &c, Frame &f, std::string &item, std::string &menu) {
		const size_t start = c.pos;
		if (!c.accept("of")) return false;
		if (menuItemBody(c, f, item, menu)) return true;
		c.pos = start;
		return false;
	}

	void setCommand(Cursor &c, Frame &f) {
		c.accept("the");
		std::string prop;
		while (!c.atEnd() && !c.is("of") && !c.is("to")) {
			prop += (prop.empty() ? "" : " ") + c.take().lower;
		}
		if (prop.empty()) fail("Can't understand arguments of command set.");
		if (isChunkStyleProperty(prop) && c.is("of")) {
			const size_t before = c.pos;
			c.pos++;
			TextChunkTarget target;
			if (textChunkTarget(c, f, target)) {
				c.expect("to", "Can't understand arguments of command set.");
				const std::string value = expression(c, f);
				std::string full = value;
				while (c.accept(",")) full += "," + expression(c, f);
				endOfCommand(c, "set");
				std::string error;
				if (!host.setChunkProperty(target.field, target.start, target.end,
						prop, full, error)) {
					fail(error.empty() ? "ZacCard can't set the " + prop + " of that chunk yet." : error);
				}
				return;
			}
			c.pos = before;
		}
		/* "set the checkMark of menuItem "Preferences" of menu "Home" to
		 * true": the Home stack marks and greys its own menu items. */
		{
			std::string item, menu;
			const size_t before = c.pos;
			if (menuItemReference(c, f, item, menu)) {
				c.expect("to", "Can't understand arguments of command set.");
				const std::string value = expression(c, f);
				endOfCommand(c, "set");
				host.setMenuItem(menu, item, prop, value);
				return;
			}
			c.pos = before;
		}
		if (prop == "visible" && c.is("of") && c.isAny({ "msg", "message" }, 1)) {
			c.pos += 3;
			c.accept("box");
			c.expect("to", "Can't understand arguments of command set.");
			const std::string value = expression(c, f);
			endOfCommand(c, "set");
			host.showMessageBox(truth(value));
			return;
		}
		if (c.is("of")) {
			const size_t beforeOf = c.pos;
			c.pos++;
			std::string window;
			bool isWindow = false;
			if (c.accept("window")) {
				window = c.atEnd() ? std::string() : expression(c, f);
				isWindow = true;
			} else if (c.peek() && c.peek()->kind == Token::Word) {
				const std::string *held = variable(f, c.peek()->lower, false);
				if (held && held->rfind("window ", 0) == 0) {
					Cursor inner{ tokenize(*held) };
					if (inner.accept("window") && !inner.atEnd()) {
						window = expression(inner, f);
						if (inner.atEnd()) {
							isWindow = true;
							c.pos++;
						}
					}
				}
			}
			if (isWindow) {
				c.expect("to", "Can't understand arguments of command set.");
				const std::string value = expression(c, f);
				std::string full = value;
				while (c.accept(",")) full += "," + expression(c, f);
				endOfCommand(c, "set");
				if (prop == "visible") {
					if (truth(full)) host.showWindow(window);
					else host.hideWindow(window);
					return;
				}
				std::string error;
				if (!host.setWindowProperty(window, prop, full, error)) {
					fail(error.empty() ? "No such window." : error);
				}
				return;
			}
			c.pos = beforeOf;
		}
		ObjectRef ref;
		const bool ofObject = c.accept("of");
		if (ofObject) objectTarget(c, f, ref, true);
		c.expect("to", "Can't understand arguments of command set.");
		const std::string value = expression(c, f);
		/* "set the loc of btn 1 to 10,20": a point is two items */
		std::string full = value;
		while (c.accept(",")) full += "," + expression(c, f);
		endOfCommand(c, "set");
		if (!ofObject) {
			if (prop == "lockmessages") { setMessagesLocked(truth(full)); return; }
			if (prop == "itemdelimiter") { e.m_itemDelimiter = full.empty() ? "," : full.substr(0, 1); return; }
			if (prop == "userlevel") {
				double n = 0;
				if (toNumber(full, n)) e.m_userLevel = std::clamp(int(n), 1, 5);
				return;
			}
			if (prop == "tool") { host.chooseTool(full); return; }
			if (prop == "blindtyping") { e.m_blindTyping = truth(full); return; }
			if (prop == "powerkeys") { e.m_powerKeys = truth(full); return; }
			if (prop == "textarrows") { e.m_textArrows = truth(full); return; }
			static const std::set<std::string> kPrintProperties = {
				"printmargins", "printtextalign", "printtextfont", "printtextheight",
				"printtextsize", "printtextstyle",
			};
			if (kPrintProperties.count(prop)) {
				std::string error;
				if (!host.setPrintProperty(prop, full, error)) {
					fail(error.empty() ? "ZacCard can't set the " + prop + " yet." : error);
				}
				return;
			}
			if (host.setPaintProperty(prop, full)) return;
			if (prop == "debugger") { e.m_debugger = full.empty() ? "ScriptEditor" : full; return; }
			if (prop == "messagewatcher") { e.m_messageWatcher = full; return; }
			if (prop == "variablewatcher") { e.m_variableWatcher = full; return; }
			if (prop == "tracedelay") {
				double n = 0;
				if (toNumber(full, n)) e.m_traceDelay = std::max(0, int(n));
				return;
			}
			if (kQuietGlobals.count(prop)) return;
			fail("ZacCard can't set the " + prop + " yet.");
		}
		std::string error;
		if (!host.setProperty(ref, prop, full, error)) {
			fail(error.empty() ? "ZacCard can't set the " + prop + " of that object yet." : error);
		}
	}
};

/* ---- Engine ---- */

static bool s_lockMessages = false;

bool Engine::messagesLocked() {
	return s_lockMessages;
}

void Engine::setMessagesLocked(bool locked) {
	s_lockMessages = locked;
}

Engine::Engine(Host &host) : m_host(host) {}
Engine::~Engine() = default;

std::string Engine::check(const std::string &script) const {
	return compile(script).error;
}

static Result failure(const ScriptError &err) {
	Result r;
	r.ok = false;
	r.error = err.message;
	r.errorLine = err.line;
	r.errorObject = err.object;
	return r;
}

Result Engine::send(const ObjectRef &target, const std::string &message,
		const std::vector<std::string> &args) {
	Result result;
	Impl impl(*this);
	if (m_depth == 0) {
		m_steps = 0;
		m_debugStepping = false;
		m_debugTrace = false;
	}
	try {
		result.handled = impl.dispatch(target, lower(message), args, false, target, result.value);
	} catch (const ScriptError &err) {
		result = failure(err);
	} catch (const ExitAll &) {
		result.handled = true;
	}
	return result;
}

Result Engine::sendTextMessage(const std::string &message) {
	Result result;
	Impl impl(*this);
	if (m_depth == 0) {
		m_steps = 0;
		m_debugStepping = false;
		m_debugTrace = false;
	}
	Frame frame;
	frame.clickSeen = m_host.mouseClickCount();
	frame.me = frame.target = m_host.thisCard();
	frame.handler = "msg";
	frame.scriptText = message;
	try {
		impl.sendText(message, frame.me, frame);
		result.handled = true;
		result.value = m_result;
	} catch (const ScriptError &err) {
		result = failure(err);
	} catch (const ExitAll &) {
		result.handled = true;
	}
	return result;
}

Result Engine::runMessageBox(const std::string &line) {
	Result result;
	Impl impl(*this);
	m_steps = 0;
	m_debugStepping = false;
	m_debugTrace = false;
	const std::vector<Token> tokens = tokenize(line);
	std::vector<Token> statement;
	for (const Token &t : tokens) {
		if (t.kind != Token::Newline) statement.push_back(t);
	}
	if (statement.empty()) {
		return result;
	}
	Frame frame;
	frame.clickSeen = m_host.mouseClickCount();
	frame.me = frame.target = m_host.thisCard();
	frame.handler = "msg";
	frame.scriptText = line;
	try {
		const Token &first = statement[0];
		bool isCommand = first.kind == Token::Word
			&& (kBuiltinCommands.count(first.lower) || kUnsupportedCommands.count(first.lower)
				|| m_host.hasExternal(first.lower, false));
		if (!isCommand && first.kind == Token::Word) {
			/* a handler somewhere on the path makes it a command */
			for (ObjectRef o = frame.me; o.valid(); o = m_host.parent(o)) {
				auto script = impl.scriptFor(o);
				if (script && script->find(first.lower, false)) {
					isCommand = true;
					break;
				}
			}
			if (!isCommand) {
				for (const ObjectRef &library : m_host.usedStacks()) {
					auto script = impl.scriptFor(library);
					if (script && script->find(first.lower, false)) {
						isCommand = true;
						break;
					}
				}
			}
		}
		if (first.lower == "if" || first.lower == "repeat") {
			const Script script = compile("on msg\r" + line + "\rend msg");
			if (!script.error.empty()) throw ScriptError{ script.error };
			impl.block(script.handlers[0].body, frame);
		} else if (isCommand) {
			Cursor c{ statement };
			impl.command(c, frame);
		} else {
			Cursor c{ statement };
			result.value = impl.expression(c, frame);
			if (!c.atEnd()) {
				throw ScriptError{ "Can't understand " + quoted(first.text) + "." };
			}
			m_host.setMessageBox(result.value);
		}
		result.handled = true;
	} catch (const ScriptError &err) {
		result = failure(err);
	} catch (const ExitAll &) {
		result.handled = true;
	}
	return result;
}

Result Engine::evaluate(const std::string &expression) {
	Result result;
	Impl impl(*this);
	m_steps = 0;
	m_debugStepping = false;
	m_debugTrace = false;
	Frame frame;
	frame.clickSeen = m_host.mouseClickCount();
	frame.me = frame.target = m_host.thisCard();
	try {
		result.value = impl.evaluateText(expression, frame);
	} catch (const ScriptError &err) {
		result = failure(err);
	}
	return result;
}

} // namespace zaccard::hypertalk
