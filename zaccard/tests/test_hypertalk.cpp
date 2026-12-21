/* HyperTalk: tokens, chunks, expressions, control structures and message
 * passing, against a small in-memory host. */

#include "hypertalk.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <map>

using namespace zaccard::hypertalk;

static int failures = 0;
#define CHECK(cond) \
	do { \
		if (!(cond)) { \
			fprintf(stderr, "%s:%d: CHECK(%s) failed\n", __FILE__, __LINE__, #cond); \
			failures++; \
		} \
	} while (0)
#define CHECK_EQ(a, b) \
	do { \
		const std::string x_ = (a), y_ = (b); \
		if (x_ != y_) { \
			fprintf(stderr, "%s:%d: \"%s\" != \"%s\"\n", __FILE__, __LINE__, x_.c_str(), y_.c_str()); \
			failures++; \
		} \
	} while (0)

/* Three cards on one background; card 1 has button 1, all share bg field 1. */
struct MockHost : Host {
	struct Card {
		int id;
		std::string name, script;
	};
	std::vector<Card> cards = { { 101, "One", "" }, { 102, "Two", "" }, { 103, "Three", "" } };
	int current = 0, previous = -1;
	std::string buttonScript, bgScript, stackScript, fieldText = "alpha beta";
	std::string buttonText = "Alpha\rBeta\rGamma";
	std::string msg, lastAnswer;
	std::vector<std::string> answerButtons;
	std::string answerReply;
	int beeps = 0;
	bool buttonVisible = true;
	bool findResult = false;
	std::string foundText, foundField;
	std::string sortField;
	bool sortAscending = true;
	bool sortNumeric = false;
	int sortBackground = 0;
	int saves = 0, homes = 0, helps = 0, closes = 0;
	std::string openedStack;
	bool openStackResult = false;
	bool marked = false;
	Engine *engine = nullptr;
	std::vector<std::string> log;
	std::string externalName, externalValue, externalError;
	std::string externalIt;
	std::vector<std::string> externalArgs;
	bool externalFunction = false;
	int externalCalls = 0;
	std::map<std::string, std::string> windowProps;
	std::string shownWindow, hiddenWindow, closedWindow;
	std::string windowMessageTarget, windowMessage;
	std::string menuItem;
	int menuCalls = 0;
	int windowId = 0;
	bool hasWindowResult = false;
	bool windowVisibleResult = true;
	std::string windowsList;
	std::string windowVisibleQuery;
	std::string chunkReadProperty, chunkSetProperty, chunkValue = "plain", chunkSetValue;
	int chunkReadStart = -1, chunkReadEnd = -1, chunkSetStart = -1, chunkSetEnd = -1;
	std::string currentTool = "Browse Tool", chosenTool;
	int chooseToolCalls = 0;
	std::string fieldScrollSet;
	int editScriptCalls = 0;
	ObjectRef editedScriptObject;
	int dragCalls = 0;
	int dragFromH = 0, dragFromV = 0, dragToH = 0, dragToV = 0;
	bool dragShift = false, dragOption = false, dragCommand = false;
	int typeCalls = 0;
	std::string typedText;
	bool typedCommandKey = false;
	int flashCalls = 0, flashTimes = 0;
	int forthCalls = 0;
	int askPasswordCalls = 0;
	bool askPasswordCancel = false;
	std::string askPasswordPrompt, askPasswordInitial;
	int answerFolderCalls = 0, answerProgramCalls = 0;
	std::string answerFolderPrompt, answerFolderPath = ":Vol:Folder";
	std::string answerProgramPrompt, answerProgramType, answerProgramPath = ":Apps:App";
	int debugBreakCalls = 0;
	std::vector<DebugAction> debugActions;
	std::vector<std::string> debugReasons, debugScripts, debugHandlers;
	std::vector<int> debugLines;
	int dialCalls = 0;
	std::string dialNumber, dialModemCommands;
	bool dialModem = false;
	int exportPaintCalls = 0, importPaintCalls = 0;
	std::string exportPaintFile, importPaintFile;
	std::string exportPaintResult, importPaintResult;
	int visualEffectCalls = 0;
	std::vector<VisualEffect> visualEffects;
	int keyCommandCalls = 0;
	std::string lastKeyCommand, lastKeyArg;
	int printBeginCalls = 0, printEndCalls = 0, printResetCalls = 0;
	bool printReport = false, printWithDialog = false;
	std::string printTemplate;
	std::string printBeginResult, printEndResult;
	std::vector<std::string> printCalls;
	std::string printTextValue, printPartText, printFile, printApp, copiedTemplate, copiedTarget;
	int printCardLeft = 0, printCardTop = 0, printCardRight = 0, printCardBottom = 0;
	bool printCardRect = false;
	int printNextCount = 0;
	std::map<std::string, std::string> printProps;
	int selectRangeCalls = 0, selectStart = -1, selectEnd = -1;
	ObjectRef selectRangePart, selectedPartObject;
	int selectPartCalls = 0;
	int selectPartLineCalls = 0, selectLineFrom = -1, selectLineTo = -1;
	int deletePartCalls = 0;
	ObjectRef deletedPart;
	std::string deletePartResult;
	unsigned long clicks = 0;
	bool clickOnPump = false;
	std::string soundName;
	int soundStops = 0;
	std::string pictureFile, pictureSource, pictureStyle;
	bool pictureVisible = false;
	int pictureDepth = -1;
	bool pictureFloating = true;
	std::string selectedWord = "flag";
	int clickH = 0, clickV = 0;
	std::string openedDocument, openedWith, openDocumentResult;
	bool openedStackOnly = false;
	std::string putMenuItem, putMenuMessage;
	int putMenuMode = 0;
	std::string fileContent;
	struct MockTextStream {
		std::string content;
		size_t readPos = 0;
		size_t writePos = 0;
		bool written = false;
		bool readOnly = false;
	};
	std::map<std::string, MockTextStream> textStreams;
	std::map<std::string, std::string> textFiles;
	std::map<std::string, bool> readOnlyTextFiles;
	std::string openTextError, readTextError, writeTextError, closeTextError;
	bool openedTextFile = false, closedTextFile = false;
	std::vector<std::string> inUse;
	std::vector<ObjectRef> libraryRefs;
	std::vector<std::string> libraryScripts;
	bool startUsingResult = true;
	std::string lastStarted, lastStopped;
	bool lastStartThisStack = false;
	int bgCards = 5;
	std::string menuNamesValue = "File,Edit,Go";
	int menuItemCountValue = 3;
	std::string menuItemsValue;
	std::map<std::string, std::string> menuValues;
	bool mouseIsDown = false;

	ObjectRef button() { return { ObjectRef::Kind::Button, false, cards[size_t(current)].id, 1 }; }
	ObjectRef card(int i) { return { ObjectRef::Kind::Card, false, cards[size_t(i)].id, 0 }; }
	ObjectRef bg() { return { ObjectRef::Kind::Background, false, 1, 0 }; }
	ObjectRef stack() { return { ObjectRef::Kind::Stack, false, 0, 0 }; }
	ObjectRef field() { return { ObjectRef::Kind::Field, true, 1, 1 }; }

	ObjectRef parent(const ObjectRef &o) override {
		switch (o.kind) {
		case ObjectRef::Kind::Button:
		case ObjectRef::Kind::Field: return card(current);
		case ObjectRef::Kind::Card: return bg();
		case ObjectRef::Kind::Background: return stack();
		default: return {};
		}
	}
	std::string script(const ObjectRef &o) override {
		switch (o.kind) {
		case ObjectRef::Kind::Button: return buttonScript;
		case ObjectRef::Kind::Card:
			for (const Card &c : cards) if (c.id == o.layerId) return c.script;
			return {};
		case ObjectRef::Kind::Background: return bgScript;
		case ObjectRef::Kind::Stack:
			for (size_t i = 0; i < libraryRefs.size(); i++) {
				if (o.stackWindow != 0 && libraryRefs[i].stackWindow == o.stackWindow) {
					return i < libraryScripts.size() ? libraryScripts[i] : std::string();
				}
			}
			return stackScript;
		default: return {};
		}
	}
	ObjectRef thisCard() override { return card(current); }
	int hostWindowId() const override { return windowId; }
	bool startUsingStack(const std::string &name, bool thisStack, std::string &error) override {
		lastStarted = name;
		lastStartThisStack = thisStack;
		if (!startUsingResult) {
			error = "Can't start using that stack.";
			return false;
		}
		const std::string entry = thisStack ? "Test" : name;
		inUse.erase(std::remove(inUse.begin(), inUse.end(), entry), inUse.end());
		inUse.insert(inUse.begin(), entry);
		return true;
	}
	bool stopUsingStack(const std::string &name, bool thisStack) override {
		lastStopped = thisStack ? "self" : name;
		const std::string entry = thisStack ? "Test" : name;
		inUse.erase(std::remove(inUse.begin(), inUse.end(), entry), inUse.end());
		return true;
	}
	std::string stacksInUse() override {
		std::string out;
		for (const std::string &name : inUse) {
			if (!out.empty()) out += "\r";
			out += name;
		}
		return out;
	}
	std::vector<ObjectRef> usedStacks() override { return libraryRefs; }
	void doMenu(const std::string &item) override { menuItem = item; menuCalls++; }
	bool findText(const std::string &text, const std::string &field, bool whole) override {
		(void)whole;
		foundText = text;
		foundField = field;
		return findResult;
	}
	void sortCards(const std::string &field, bool ascending, bool numeric = false,
			int backgroundId = 0) override {
		sortField = field;
		sortAscending = ascending;
		sortNumeric = numeric;
		sortBackground = backgroundId;
	}
	bool saveStack() override { saves++; return true; }
	void markCard(bool value) override { marked = value; }
	void showHome() override { homes++; }
	void showHelp() override { helps++; }
	void closeStack() override { closes++; }
	bool openStack(const std::string &name) override { openedStack = name; return openStackResult; }
	bool resolve(const ObjectSpec &s, ObjectRef &out) override {
		if (s.type == ObjectSpec::Type::Stack) { out = stack(); return true; }
		if (s.type == ObjectSpec::Type::Field) {
			if ((s.by == ObjectSpec::By::Number && s.value == "1") || (s.by == ObjectSpec::By::Name && s.value == "Notes")) {
				out = field();
				out.backgroundPart = s.layer != ObjectSpec::Layer::Card;
				out.cardId = cards[size_t(current)].id;
				return true;
			}
			return false;
		}
		if (s.type == ObjectSpec::Type::Button) {
			if (current == 0 && s.value == "1") { out = button(); return true; }
			return false;
		}
		if (s.type == ObjectSpec::Type::Background) { out = bg(); return true; }
		const int n = int(cards.size());
		int i = -1;
		switch (s.by) {
		case ObjectSpec::By::This: i = current; break;
		case ObjectSpec::By::Next: i = (current + 1) % n; break;
		case ObjectSpec::By::Prev: i = (current + n - 1) % n; break;
		case ObjectSpec::By::First: i = 0; break;
		case ObjectSpec::By::Last: i = n - 1; break;
		case ObjectSpec::By::Middle: i = n / 2; break;
		case ObjectSpec::By::Any: i = 0; break;
		case ObjectSpec::By::Number: i = atoi(s.value.c_str()) - 1; break;
		case ObjectSpec::By::Id:
			for (int k = 0; k < n; k++) if (std::to_string(cards[size_t(k)].id) == s.value) i = k;
			break;
		case ObjectSpec::By::Name:
			for (int k = 0; k < n; k++) if (cards[size_t(k)].name == s.value) i = k;
			break;
		}
		if (i < 0 || i >= n) return false;
		out = card(i);
		return true;
	}
	bool property(const ObjectRef &o, const std::string &name, std::string &value) override {
		if (o.kind == ObjectRef::Kind::Card) {
			for (const Card &c : cards) {
				if (c.id != o.layerId) continue;
				if (name == "name") value = "card \"" + c.name + "\"";
				else if (name == "short name") value = c.name;
				else if (name == "id" || name == "short id") value = std::to_string(c.id);
				else return false;
				return true;
			}
		}
		if (o.kind == ObjectRef::Kind::Button && name == "name") { value = "card button \"Go\""; return true; }
		if (o.kind == ObjectRef::Kind::Button && name == "visible") { value = buttonVisible ? "true" : "false"; return true; }
		if (o.kind == ObjectRef::Kind::Field && name == "scroll") { value = "26"; return true; }
		if (o.kind == ObjectRef::Kind::Stack && name == "short name") { value = "Test"; return true; }
		if (o.kind == ObjectRef::Kind::Stack && name == "name") { value = "stack \"Test\""; return true; }
		if (o.kind == ObjectRef::Kind::Stack && name == "long name") {
			value = "stack \":home:Desktop:Book\"";
			return true;
		}
		if (o.kind == ObjectRef::Kind::Background && name == "name") { value = "bkgnd id 1"; return true; }
		return false;
	}
	bool setProperty(const ObjectRef &o, const std::string &name, const std::string &value, std::string &error) override {
		if (o.kind == ObjectRef::Kind::Button && name == "visible") { buttonVisible = value == "true"; return true; }
		if (o.kind == ObjectRef::Kind::Field && name == "scroll") { fieldScrollSet = value; return true; }
		error = "Can't set that.";
		return false;
	}
	bool chunkProperty(const ObjectRef &field, int start, int end,
			const std::string &property, std::string &value) override {
		if (field.kind != ObjectRef::Kind::Field) return false;
		chunkReadProperty = property;
		chunkReadStart = start;
		chunkReadEnd = end;
		value = chunkValue;
		return true;
	}
	bool setChunkProperty(const ObjectRef &field, int start, int end,
			const std::string &property, const std::string &value, std::string &) override {
		if (field.kind != ObjectRef::Kind::Field) return false;
		chunkSetProperty = property;
		chunkSetStart = start;
		chunkSetEnd = end;
		chunkSetValue = value;
		return true;
	}
	std::string currentToolName() const override { return currentTool; }
	void chooseTool(const std::string &name) override {
		chooseToolCalls++;
		chosenTool = currentTool = name;
	}
	std::string text(const ObjectRef &o) override {
		if (o.kind == ObjectRef::Kind::Field) return fieldText;
		if (o.kind == ObjectRef::Kind::Button) return buttonText;
		return "";
	}
	void setText(const ObjectRef &o, const std::string &t) override { if (o.kind == ObjectRef::Kind::Field) fieldText = t; }
	bool goTo(const ObjectRef &c) override {
		for (size_t i = 0; i < cards.size(); i++) {
			if (cards[i].id == c.layerId) {
				if (engine) engine->send(card(current), "closeCard");
				previous = current;
				current = int(i);
				log.push_back("go " + cards[i].name);
				if (engine) engine->send(card(current), "openCard");
				return true;
			}
		}
		return false;
	}
	bool goBack() override {
		if (previous < 0) return false;
		std::swap(current, previous);
		return true;
	}
	bool goForth() override {
		forthCalls++;
		return true;
	}
	int count(ObjectSpec::Type t, ObjectSpec::Layer) override {
		if (t == ObjectSpec::Type::Card) return int(cards.size());
		if (t == ObjectSpec::Type::Background) return 1;
		if (t == ObjectSpec::Type::Field) return 1;
		return current == 0 ? 1 : 0;
	}
	int countCardsInBackground(const ObjectRef &) override { return bgCards; }
	std::string menuNames() override { return menuNamesValue; }
	int menuItemCount(const std::string &) override { return menuItemCountValue; }
	std::string menuItems(const std::string &) override { return menuItemsValue; }
	bool hasMenuItem(const std::string &menu, const std::string &item) override {
		const std::string prefix = menu + "|" + item + "|";
		for (const auto &entry : menuValues) {
			if (entry.first.rfind(prefix, 0) == 0) return true;
		}
		return false;
	}
	bool menuItemProperty(const std::string &menu, const std::string &item,
			const std::string &property, std::string &value) override {
		auto it = menuValues.find(menu + "|" + item + "|" + property);
		if (it == menuValues.end()) return false;
		value = it->second;
		return true;
	}
	void setMenuItem(const std::string &menu, const std::string &item,
			const std::string &property, const std::string &value) override {
		menuValues[menu + "|" + item + "|" + property] = value;
	}
	bool mouseDown() override { return mouseIsDown; }
	std::string answer(const std::string &p, const std::vector<std::string> &b) override {
		lastAnswer = p;
		answerButtons = b;
		return answerReply.empty() ? b.back() : answerReply;
	}
	bool ask(const std::string &, const std::string &initial, std::string &reply) override {
		reply = initial + "!";
		return true;
	}
	bool askPassword(const std::string &prompt, const std::string &initial,
			std::string &reply) override {
		askPasswordCalls++;
		askPasswordPrompt = prompt;
		askPasswordInitial = initial;
		if (askPasswordCancel) return false;
		reply = "Secret";
		return true;
	}
	bool answerFolder(const std::string &prompt, std::string &path) override {
		answerFolderCalls++;
		answerFolderPrompt = prompt;
		if (answerFolderPath.empty()) return false;
		path = answerFolderPath;
		return true;
	}
	bool answerProgram(const std::string &prompt, const std::string &processType,
			std::string &path) override {
		answerProgramCalls++;
		answerProgramPrompt = prompt;
		answerProgramType = processType;
		if (answerProgramPath.empty()) return false;
		path = answerProgramPath;
		return true;
	}
	void beep() override { beeps++; }
	void playSound(const std::string &name) override { soundName = name; }
	void stopSound() override { soundStops++; }
	std::string showPicture(const std::string &file, const std::string &source,
			const std::string &style, bool visible, int depth, bool floating) override {
		pictureFile = file;
		pictureSource = source;
		pictureStyle = style;
		pictureVisible = visible;
		pictureDepth = depth;
		pictureFloating = floating;
		return {};
	}
	void clickPosition(int &h, int &v) override { h = clickH; v = clickV; }
	std::string selectWordAt(int h, int v, ObjectRef &part) override {
		clickH = h;
		clickV = v;
		part = field();
		return selectedWord;
	}
	std::string openDocument(const std::string &name, const std::string &withApp,
			bool stackOnly) override {
		openedDocument = name;
		openedWith = withApp;
		openedStackOnly = stackOnly;
		return openDocumentResult;
	}
	void editScript(const ObjectRef &object) override {
		editScriptCalls++;
		editedScriptObject = object;
	}
	void drag(int fromH, int fromV, int toH, int toV, bool shiftKey,
			bool optionKey, bool commandKey) override {
		dragCalls++;
		dragFromH = fromH;
		dragFromV = fromV;
		dragToH = toH;
		dragToV = toV;
		dragShift = shiftKey;
		dragOption = optionKey;
		dragCommand = commandKey;
	}
	void typeText(const std::string &text, bool commandKey) override {
		typeCalls++;
		typedText = text;
		typedCommandKey = commandKey;
	}
	void flash(int times) override {
		flashCalls++;
		flashTimes = times;
	}
	DebugAction debugBreak(const ObjectRef &, const std::string &handler,
			int line, const std::string &script, const std::string &reason) override {
		debugBreakCalls++;
		debugHandlers.push_back(handler);
		debugLines.push_back(line);
		debugScripts.push_back(script);
		debugReasons.push_back(reason);
		if (debugBreakCalls - 1 < int(debugActions.size())) return debugActions[size_t(debugBreakCalls - 1)];
		return DebugAction::Continue;
	}
	void dial(const std::string &number, bool modem,
			const std::string &modemCommands) override {
		dialCalls++;
		dialNumber = number;
		dialModem = modem;
		dialModemCommands = modemCommands;
	}
	std::string exportPaint(const std::string &fileName) override {
		exportPaintCalls++;
		exportPaintFile = fileName;
		return exportPaintResult;
	}
	std::string importPaint(const std::string &fileName) override {
		importPaintCalls++;
		importPaintFile = fileName;
		return importPaintResult;
	}
	void setVisualEffects(const std::vector<VisualEffect> &effects) override {
		visualEffectCalls++;
		visualEffects = effects;
	}
	void keyCommand(const std::string &command, const std::string &arg) override {
		keyCommandCalls++;
		lastKeyCommand = command;
		lastKeyArg = arg;
	}
	std::string beginPrinting(bool report, bool withDialog, const std::string &templateName) override {
		printBeginCalls++;
		printReport = report;
		printWithDialog = withDialog;
		printTemplate = templateName;
		return printBeginResult;
	}
	std::string endPrinting() override {
		printEndCalls++;
		return printEndResult;
	}
	void printCard(const ObjectRef &card, bool hasRect, int left, int top, int right, int bottom) override {
		printCalls.push_back("card:" + std::to_string(card.layerId));
		printCardRect = hasRect;
		printCardLeft = left; printCardTop = top; printCardRight = right; printCardBottom = bottom;
	}
	void printAllCards() override { printCalls.push_back("all"); }
	void printMarkedCards() override { printCalls.push_back("marked"); }
	void printNextCards(int count) override { printNextCount = count; printCalls.push_back("next:" + std::to_string(count)); }
	void printPart(const ObjectRef &part) override {
		printCalls.push_back("part:" + std::to_string(part.partId));
		printPartText = text(part);
	}
	void printText(const std::string &value) override { printCalls.push_back("text"); printTextValue = value; }
	std::string printFileWithApp(const std::string &file, const std::string &app) override {
		printFile = file; printApp = app;
		return "Couldn't open that application.";
	}
	std::string copyTemplate(const std::string &name, const std::string &stackName) override {
		copiedTemplate = name; copiedTarget = stackName;
		return {};
	}
	bool printProperty(const std::string &name, std::string &value) override {
		auto it = printProps.find(name);
		if (it == printProps.end()) return Host::printProperty(name, value);
		value = it->second;
		return true;
	}
	bool setPrintProperty(const std::string &name, const std::string &value, std::string &error) override {
		if (name.rfind("print", 0) != 0) { error = "Unknown printing property."; return false; }
		printProps[name] = value;
		error.clear();
		return true;
	}
	void resetPrintProperties() override { printResetCalls++; printProps.clear(); }
	void selectFieldRange(const ObjectRef &part, int start, int end) override {
		selectRangeCalls++;
		selectRangePart = part;
		selectStart = start;
		selectEnd = end;
	}
	void selectPart(const ObjectRef &part) override {
		selectPartCalls++;
		selectedPartObject = part;
	}
	bool selectPartLine(const ObjectRef &part, int lineFrom, int lineTo) override {
		selectPartLineCalls++;
		selectedPartObject = part;
		selectLineFrom = lineFrom;
		selectLineTo = lineTo;
		return true;
	}
	bool deletePart(const ObjectRef &part, std::string &error) override {
		deletePartCalls++;
		deletedPart = part;
		if (!deletePartResult.empty()) { error = deletePartResult; return false; }
		error.clear();
		return true;
	}
	bool openTextFile(const std::string &name, std::string &error) override {
		openedTextFile = true;
		if (!openTextError.empty()) { error = openTextError; return false; }
		if (textStreams.count(name)) { error = "File is already open."; return false; }
		MockTextStream stream;
		const auto contentEntry = textFiles.find(name);
		stream.content = contentEntry != textFiles.end() ? contentEntry->second : fileContent;
		const auto readOnlyEntry = readOnlyTextFiles.find(name);
		stream.readOnly = readOnlyEntry != readOnlyTextFiles.end() && readOnlyEntry->second;
		textStreams[name] = stream;
		error.clear();
		return true;
	}
	bool readTextFile(const std::string &name, const TextReadRequest &request,
			std::string &data, std::string &error) override {
		data.clear();
		if (!readTextError.empty()) { error = readTextError; return false; }
		auto entry = textStreams.find(name);
		if (entry == textStreams.end()) { error = "File not open."; return false; }
		const std::string &content = entry->second.content;
		const long long size = (long long)content.size();
		long long pos = (long long)entry->second.readPos;
		if (request.hasStart) pos = request.start >= 0 ? request.start : size + request.start;
		pos = std::clamp<long long>(pos, 0, size);
		long long end = size;
		if (request.hasCount) end = std::min<long long>(size, pos + std::max<long long>(0, request.count));
		if (request.hasUntil && !request.until.empty()) {
			for (long long i = pos; i < end; i++) {
				if (request.until.find(content[size_t(i)]) != std::string::npos) {
					end = i + 1;
					break;
				}
			}
		}
		data = content.substr(size_t(pos), size_t(end - pos));
		for (char &c : data) if (c == '\0') c = ' ';
		entry->second.readPos = size_t(end);
		error.clear();
		return true;
	}
	bool writeTextFile(const std::string &name, const std::string &text,
			const TextWriteRequest &request, std::string &error) override {
		if (!writeTextError.empty()) { error = writeTextError; return false; }
		auto entry = textStreams.find(name);
		if (entry == textStreams.end()) { error = "File not open."; return false; }
		if (entry->second.readOnly) { error = "File is open read-only."; return false; }
		MockTextStream &stream = entry->second;
		const long long size = (long long)stream.content.size();
		long long pos = 0;
		bool truncate = false;
		if (request.hasOffset) {
			if (request.atEnd) pos = size;
			else pos = request.offset >= 0 ? request.offset : size + request.offset;
			pos = std::clamp<long long>(pos, 0, size);
			stream.written = true;
		} else if (!stream.written) {
			truncate = true;
			stream.written = true;
		} else {
			pos = std::clamp<long long>((long long)stream.writePos, 0, size);
		}
		if (truncate) stream.content.clear();
		if (size_t(pos) > stream.content.size()) stream.content.resize(size_t(pos), '\0');
		if (stream.content.size() < size_t(pos) + text.size()) {
			stream.content.resize(size_t(pos) + text.size());
		}
		for (size_t i = 0; i < text.size(); i++) stream.content[size_t(pos) + i] = text[i];
		stream.writePos = size_t(pos) + text.size();
		error.clear();
		return true;
	}
	bool closeTextFile(const std::string &name, std::string &error) override {
		closedTextFile = true;
		if (!closeTextError.empty()) { error = closeTextError; return false; }
		auto entry = textStreams.find(name);
		if (entry == textStreams.end()) { error = "File not open."; return false; }
		textFiles[name] = entry->second.content;
		textStreams.erase(entry);
		error.clear();
		return true;
	}
	void putMenu(const std::string &, const std::string &item, int mode,
			const std::string &message) override {
		putMenuItem = item;
		putMenuMode = mode;
		putMenuMessage = message;
	}
	unsigned long mouseClickCount() const override { return clicks; }
	void pumpEvents() override {
		if (clickOnPump) {
			clickOnPump = false;
			clicks++;
		}
	}
	std::string messageBox() override { return msg; }
	void setMessageBox(const std::string &t) override { msg = t; }
	void showMessageBox(bool) override {}
	void wait(int) override {}
	bool hasExternal(const std::string &name, bool function) override {
		return !function && (name == "zacexternal" || name == "zacexternalfail");
	}
	std::string openWindows() override { return windowsList; }
	bool hasWindow(const std::string &) override { return hasWindowResult; }
	bool windowVisible(const std::string &name) override {
		windowVisibleQuery = name;
		return windowVisibleResult;
	}
	void showWindow(const std::string &name) override { shownWindow = name; windowVisibleResult = true; }
	void hideWindow(const std::string &name) override { hiddenWindow = name; windowVisibleResult = false; }
	void closeWindow(const std::string &name) override { closedWindow = name; hasWindowResult = false; }
	bool sendWindowMessage(const std::string &window, const std::string &message,
			std::string &value, std::string &error) override {
		(void)error;
		windowMessageTarget = window;
		windowMessage = message;
		value = "ok";
		return true;
	}
	bool windowProperty(const std::string &, const std::string &property,
			std::string &value) override {
		auto it = windowProps.find(property);
		if (it == windowProps.end()) return false;
		value = it->second;
		return true;
	}
	bool setWindowProperty(const std::string &, const std::string &property,
			const std::string &value, std::string &) override {
		windowProps[property] = value;
		return true;
	}
	bool external(const std::string &name, const std::vector<std::string> &args,
			bool function, std::string &value, std::string &error) override {
		externalCalls++;
		externalName = name;
		externalIt = engine ? engine->externalIt() : std::string();
		externalArgs = args;
		externalFunction = function;
		if (name == "zacexternal") {
			value = function ? "42" : std::string();
			return true;
		}
		if (name == "zacexternalfail") {
			error = "The external failed.";
			return true;
		}
		return false;
	}
};

static std::string eval(Engine &e, const std::string &expr) {
	const Result r = e.evaluate(expr);
	if (!r.ok) {
		return "ERROR: " + r.error;
	}
	return r.value;
}

static void testTokens() {
	const auto t = tokenize("on mouseUp -- comment\r  put \"a b\" & 3.5 into x \xC2\r  <> \xB2 \xAD\rend mouseUp");
	CHECK(t.size() > 10);
	CHECK_EQ(t[0].lower, "on");
	CHECK_EQ(t[1].text, "mouseUp");
	CHECK(t[2].kind == Token::Newline);
	CHECK(t[4].kind == Token::String && t[4].text == "a b");
	CHECK(t[6].kind == Token::Number && t[6].text == "3.5");
	/* ¬ continues the line: no Newline before <> */
	CHECK(t[9].kind == Token::Op && t[9].text == "<>");
	CHECK(t[10].text == "<=" && t[11].text == "<>");
	CHECK(t[11].line == 3);
}

static void testCompile() {
	Script s = compile("on mouseUp\r  if x then\r    beep\r  else if y then beep\r  else\r    repeat 3\r      beep\r    end repeat\r  end if\rend mouseUp\rfunction double n\r  return n * 2\rend double\r");
	CHECK(s.error.empty());
	CHECK(s.handlers.size() == 2);
	CHECK(s.find("mouseup", false) != nullptr);
	CHECK(s.find("double", true) != nullptr);
	CHECK(s.find("double", false) == nullptr);
	Script bad = compile("on mouseUp\r  if x then\r    beep\rend mouseUp");
	CHECK(!bad.error.empty());
	Script unbalanced = compile("on mouseUp\r  beep\r");
	CHECK(!unbalanced.error.empty());
}

static void testChunks() {
	CHECK_EQ(chunkGet("one two  three", ChunkType::Word, 2, 2), "two");
	CHECK_EQ(chunkGet("one two  three", ChunkType::Word, 2, 3), "two  three");
	CHECK_EQ(chunkGet("a,b,c", ChunkType::Item, 3, 3), "c");
	CHECK_EQ(chunkGet("a\rb\rc", ChunkType::Line, 2, 2), "b");
	CHECK_EQ(chunkGet("hello", ChunkType::Char, 2, 4), "ell");
	CHECK_EQ(chunkGet("hello", ChunkType::Char, 9, 9), "");
	CHECK(chunkCount("a,b,", ChunkType::Item) == 2);
	CHECK(chunkCount("", ChunkType::Line) == 0);
	CHECK(chunkCount("  x  y ", ChunkType::Word) == 2);
	/* A quoted stack path with spaces is one word, so Home's and Stack
	 * Templates' "word 2 of the long name" tests compare whole paths. */
	CHECK_EQ(chunkGet("stack \":home:More Stacks:Stack Templates\"", ChunkType::Word, 2, 2),
		"\":home:More Stacks:Stack Templates\"");
	CHECK(chunkCount("stack \":home:More Stacks:Stack Templates\"", ChunkType::Word) == 2);
	CHECK_EQ(chunkPut("a,b,c", ChunkType::Item, 2, 2, "X", 0), "a,X,c");
	CHECK_EQ(chunkPut("a", ChunkType::Item, 3, 3, "X", 0), "a,,X");
	CHECK_EQ(chunkPut("", ChunkType::Item, 3, 3, "X", 0), ",,X");
	CHECK_EQ(chunkPut("one two", ChunkType::Word, 1, 1, "zero ", 2), "zero one two");
	CHECK_EQ(chunkPut("one two", ChunkType::Word, 2, 2, "!", 1), "one two!");
	CHECK_EQ(chunkDelete("one two three", ChunkType::Word, 2, 2), "one three");
	CHECK_EQ(chunkDelete("one two three", ChunkType::Word, 3, 3), "one two");
	CHECK_EQ(chunkDelete("stack \":home:Desktop:Book\"", ChunkType::Word, 1, 1),
		"\":home:Desktop:Book\"");
	CHECK_EQ(chunkDelete("a,b,c", ChunkType::Item, 1, 1), "b,c");
	CHECK_EQ(chunkDelete("a,b,c", ChunkType::Item, 2, 2), "a,c");
	CHECK_EQ(chunkDelete("a,b,c", ChunkType::Item, 3, 3), "a,b");
	CHECK_EQ(chunkDelete("a\rb\rc", ChunkType::Line, 2, 2), "a\rc");
	CHECK_EQ(chunkDelete("a\rb\rc", ChunkType::Line, 3, 3), "a\rb");
	CHECK_EQ(chunkPut("a,b,c", ChunkType::Item, 2, 2, "", 0), "a,,c");
}

static void testExpressions() {
	MockHost host;
	Engine e(host);
	CHECK(e.check("on mouseUp\r  beep\rend mouseUp").empty());
	CHECK(!e.check("on mouseUp\r  if x then\r    beep\rend mouseUp").empty());
	CHECK_EQ(eval(e, "1 + 2 * 3"), "7");
	CHECK_EQ(eval(e, "(1 + 2) * 3"), "9");
	CHECK_EQ(eval(e, "7 / 2"), "3.5");
	CHECK_EQ(eval(e, "7 div 2 & \",\" & 7 mod 2"), "3,1");
	CHECK_EQ(eval(e, "2 ^ 10"), "1024");
	CHECK_EQ(eval(e, "1 / 3"), "0.333333");
	CHECK_EQ(eval(e, "\"a\" && \"b\" & \"c\""), "a bc");
	CHECK_EQ(eval(e, "3 > 2 and \"abc\" contains \"B\""), "true");
	CHECK_EQ(eval(e, "\"b\" is in \"abc\""), "true");
	CHECK_EQ(eval(e, "\"x\" is not in \"abc\""), "true");
	CHECK_EQ(eval(e, "\"ABC\" = \"abc\""), "true");
	CHECK_EQ(eval(e, "10 = 10.0"), "true");
	CHECK_EQ(eval(e, "not (1 is 2)"), "true");
	CHECK_EQ(eval(e, "5 is a number"), "true");
	CHECK_EQ(eval(e, "\"five\" is not a number"), "true");
	CHECK_EQ(eval(e, "word 2 of \"hello big world\""), "big");
	CHECK_EQ(eval(e, "the last word of \"hello big world\""), "world");
	CHECK_EQ(eval(e, "char 1 to 3 of item 2 of \"x,yellow\""), "yel");
	CHECK_EQ(eval(e, "the number of words in \"a b c\""), "3");
	CHECK_EQ(eval(e, "the length of \"hello\""), "5");
	CHECK_EQ(eval(e, "length(\"hello\") + 1"), "6");
	CHECK_EQ(eval(e, "max(3, 9, 4)"), "9");
	CHECK_EQ(eval(e, "average(\"2,4\")"), "3");
	CHECK_EQ(eval(e, "round(2.5) & round(3.5)"), "24");
	CHECK_EQ(eval(e, "offset(\"c\", \"abcd\")"), "3");
	CHECK_EQ(eval(e, "the number of cards"), "3");
	CHECK_EQ(eval(e, "the short name of this card"), "One");
	CHECK_EQ(eval(e, "the id of card 2"), "102");
	CHECK_EQ(eval(e, "the name of next card"), "card \"Two\"");
	CHECK_EQ(eval(e, "field 1"), "alpha beta");
	CHECK_EQ(eval(e, "word 2 of bg field \"Notes\""), "beta");
	CHECK_EQ(eval(e, "there is a card \"Three\""), "true");
	CHECK_EQ(eval(e, "there is no card \"Four\""), "true");
	CHECK_EQ(eval(e, "empty is \"\""), "true");
	CHECK_EQ(eval(e, "unquotedLiteral"), "unquotedLiteral");
	CHECK_EQ(eval(e, "the value of \"2 + 2\""), "4");
	CHECK(eval(e, "1 +").rfind("ERROR", 0) == 0);
	CHECK(eval(e, "\"a\" + 1").rfind("ERROR", 0) == 0);
	CHECK(eval(e, "card field 9").rfind("ERROR: No such", 0) == 0);
}

static void testHandlers() {
	MockHost host;
	Engine e(host);
	host.engine = &e;

	/* The two scripts the first milestone needs, run by the interpreter. */
	host.buttonScript = "on mouseUp\r  go to next card\rend mouseUp";
	Result r = e.send(host.button(), "mouseUp");
	CHECK(r.ok && r.handled);
	CHECK(host.current == 1);

	host.current = 0;
	host.buttonScript = "on mouseUp\r  answer \"Hello from ZacCard!\"\rend mouseUp";
	r = e.send(host.button(), "mouseUp");
	CHECK(r.ok);
	CHECK_EQ(host.lastAnswer, "Hello from ZacCard!");

	/* Messages travel up: button → card → background → stack. */
	host.buttonScript = "on mouseUp\r  greet \"Zac\"\rend mouseUp";
	host.bgScript = "on greet who\r  put \"Hi \" & who into field 1\rend greet";
	r = e.send(host.button(), "mouseUp");
	CHECK(r.ok);
	CHECK_EQ(host.fieldText, "Hi Zac");

	/* pass sends it on */
	host.cards[0].script = "on mouseUp\r  put \"card\" after field 1\r  pass mouseUp\rend mouseUp";
	host.stackScript = "on mouseUp\r  put \"+stack\" after field 1\rend mouseUp";
	host.buttonScript.clear();
	host.fieldText.clear();
	r = e.send(host.button(), "mouseUp");
	CHECK(r.ok);
	CHECK_EQ(host.fieldText, "card+stack");
	host.cards[0].script.clear();
	host.stackScript.clear();

	/* functions, control structures, globals */
	host.buttonScript =
		"function fact n\r"
		"  if n <= 1 then return 1\r"
		"  return n * fact(n - 1)\r"
		"end fact\r"
		"on mouseUp\r"
		"  global total\r"
		"  put 0 into total\r"
		"  repeat with i = 1 to 5\r"
		"    if i is 3 then next repeat\r"
		"    add i to total\r"
		"  end repeat\r"
		"  put 0 into n\r"
		"  repeat until n >= 4\r"
		"    add 1 to n\r"
		"    if n = 10 then exit repeat\r"
		"  end repeat\r"
		"  put total & \",\" & n & \",\" & fact(5) into msg\r"
		"  put \"x\" into item 3 of msg\r"
		"end mouseUp\r";
	r = e.send(host.button(), "mouseUp");
	CHECK(r.ok);
	if (!r.ok) fprintf(stderr, "  %s (line %d)\n", r.error.c_str(), r.errorLine);
	CHECK_EQ(host.msg, "12,4,x");

	/* Handlers can intercept built-in commands; passing runs the built-in. */
	host.beeps = 0;
	host.stackScript = "on beep\r  put \"caught\" into msg\r  pass beep\rend beep";
	host.buttonScript = "on mouseUp\r  beep\rend mouseUp";
	r = e.send(host.button(), "mouseUp");
	CHECK(r.ok && host.beeps == 1);
	CHECK_EQ(host.msg, "caught");
	host.beeps = 0;
	host.msg.clear();
	host.stackScript = "on beep\r  put \"swallowed\" into msg\rend beep";
	r = e.send(host.button(), "mouseUp");
	CHECK(r.ok && host.beeps == 0);
	CHECK_EQ(host.msg, "swallowed");
	host.stackScript =
		"on set\r"
		"  if the param of 1 is \"userlevel\" and the param of 3 is \"1\" then\r"
		"    put \"caught set\" into msg\r"
		"    exit set\r"
		"  end if\r"
		"  pass set\r"
		"end set";
	host.buttonScript = "on mouseUp\r  set userlevel to 1\rend mouseUp";
	r = e.send(host.button(), "mouseUp");
	CHECK(r.ok);
	CHECK_EQ(host.msg, "caught set");
	CHECK_EQ(eval(e, "the userLevel"), "5");
	host.buttonScript = "on mouseUp\r  set userlevel to 3\rend mouseUp";
	r = e.send(host.button(), "mouseUp");
	CHECK(r.ok);
	CHECK_EQ(eval(e, "the userLevel"), "3");
	host.stackScript = "on go\r  put \"going\" into msg\r  pass go\rend go";
	host.current = 0;
	host.buttonScript = "on mouseUp\r  go next card\rend mouseUp";
	r = e.send(host.button(), "mouseUp");
	CHECK(r.ok && host.current == 1);
	host.forthCalls = 0;
	r = e.runMessageBox("go recent card");
	CHECK(r.ok && host.forthCalls == 1);
	r = e.runMessageBox("go forth");
	CHECK(r.ok && host.forthCalls == 2);
	CHECK_EQ(host.msg, "going");
	host.stackScript.clear();
	host.current = 0;

	/* if / else if / else blocks */
	host.buttonScript =
		"on choose n\r"
		"  if n = 1 then\r"
		"    put \"one\" into msg\r"
		"  else if n = 2 then\r"
		"    put \"two\" into msg\r"
		"  else\r"
		"    put \"many\" into msg\r"
		"  end if\r"
		"end choose\r";
	e.send(host.button(), "choose", { "2" });
	CHECK_EQ(host.msg, "two");
	e.send(host.button(), "choose", { "7" });
	CHECK_EQ(host.msg, "many");

	/* answer with buttons sets it */
	host.buttonScript = "on mouseUp\r  answer \"Sure?\" with \"No\" or \"Yes\"\r  put it into msg\rend mouseUp";
	host.answerReply = "No";
	e.send(host.button(), "mouseUp");
	CHECK(host.answerButtons.size() == 2);
	CHECK_EQ(host.msg, "No");

	/* ask password hashes the reply with HyperCard's Atkinson hash;
	 * clear returns it directly, and cancel leaves it empty with result Cancel. */
	host.askPasswordCalls = 0;
	host.askPasswordCancel = false;
	host.buttonScript = "on mouseUp\r  ask password \"Enter:\" with \"x\"\r  put it into msg\rend mouseUp";
	r = e.send(host.button(), "mouseUp");
	CHECK(r.ok && host.askPasswordCalls == 1);
	CHECK_EQ(host.askPasswordPrompt, "Enter:");
	CHECK_EQ(host.askPasswordInitial, "x");
	CHECK_EQ(host.msg, "1309466871");
	host.buttonScript = "on mouseUp\r  ask password clear \"Enter:\"\r  put it into msg\rend mouseUp";
	r = e.send(host.button(), "mouseUp");
	CHECK(r.ok && host.msg == "Secret");
	host.askPasswordCancel = true;
	host.buttonScript = "on mouseUp\r  ask password \"Enter:\"\r  put it into msg\r  put the result into msg\rend mouseUp";
	r = e.send(host.button(), "mouseUp");
	CHECK(r.ok && host.msg == "Cancel");
	host.askPasswordCancel = false;

	/* answer folder and answer program return the chosen path in it. */
	host.buttonScript = "on mouseUp\r  answer folder \"Pick folder\"\r  put it into msg\rend mouseUp";
	r = e.send(host.button(), "mouseUp");
	CHECK(r.ok && host.answerFolderCalls == 1 && host.answerFolderPrompt == "Pick folder");
	CHECK_EQ(host.msg, ":Vol:Folder");
	host.buttonScript = "on mouseUp\r  answer program \"Pick app\" of type \"APPL\"\r  put it into msg\rend mouseUp";
	r = e.send(host.button(), "mouseUp");
	CHECK(r.ok && host.answerProgramCalls == 1 && host.answerProgramPrompt == "Pick app"
		&& host.answerProgramType == "APPL");
	CHECK_EQ(host.msg, ":Apps:App");

	/* go by name and id; a missing card sets the result, not an error */
	host.buttonScript = "on mouseUp\r  go card \"Three\"\rend mouseUp";
	host.current = 0;
	e.send(host.button(), "mouseUp");
	CHECK(host.current == 2);
	host.current = 0;
	host.buttonScript = "on mouseUp\r  go to card \"Nowhere\"\r  put the result into msg\rend mouseUp";
	r = e.send(host.button(), "mouseUp");
	CHECK(r.ok);
	CHECK_EQ(host.msg, "No such card.");

	/* visual effects queue until go, and are discarded without a go. */
	host.visualEffectCalls = 0;
	host.visualEffects.clear();
	host.current = 0;
	host.buttonScript =
		"on mouseUp\r"
		"  visual effect dissolve fast to black\r"
		"  visual dissolve slowly to white\r"
		"  go next card\r"
		"end mouseUp";
	r = e.send(host.button(), "mouseUp");
	CHECK(r.ok);
	CHECK(host.current == 1);
	CHECK(host.visualEffectCalls == 1 && host.visualEffects.size() == 2);
	if (host.visualEffects.size() == 2) {
		CHECK_EQ(host.visualEffects[0].effect, "dissolve");
		CHECK_EQ(host.visualEffects[0].speed, "fast");
		CHECK_EQ(host.visualEffects[0].image, "black");
		CHECK_EQ(host.visualEffects[1].effect, "dissolve");
		CHECK_EQ(host.visualEffects[1].speed, "slow");
		CHECK_EQ(host.visualEffects[1].image, "white");
	}
	host.visualEffectCalls = 0;
	host.buttonScript = "on mouseUp\r  visual effect iris open\r  put \"ok\" into msg\rend mouseUp";
	r = e.send(host.button(), "mouseUp");
	CHECK(r.ok && host.visualEffectCalls == 0);

	/* Key-event commands pass their arguments to the host. */
	host.keyCommandCalls = 0;
	host.buttonScript =
		"on mouseUp\r"
		"  keyDown \"x\"\r"
		"  commandKeyDown \"P\"\r"
		"  controlKey 26\r"
		"  functionKey 3\r"
		"  arrowKey left\r"
		"  enterInField\r"
		"  returnInField\r"
		"  enterKey\r"
		"  returnKey\r"
		"  tabKey\r"
		"end mouseUp";
	r = e.send(host.button(), "mouseUp");
	CHECK(r.ok);
	CHECK(host.keyCommandCalls == 10);
	CHECK(host.lastKeyCommand == "tabkey");
	host.buttonScript = "on mouseUp\r  commandKeyDown \"P\"\rend mouseUp";
	r = e.send(host.button(), "mouseUp");
	CHECK(r.ok && host.lastKeyCommand == "commandkeydown" && host.lastKeyArg == "P");
	host.buttonScript = "on mouseUp\r  functionKey 3\rend mouseUp";
	r = e.send(host.button(), "mouseUp");
	CHECK(r.ok && host.lastKeyCommand == "functionkey" && host.lastKeyArg == "3");
	host.buttonScript = "on mouseUp\r  arrowKey left\rend mouseUp";
	r = e.send(host.button(), "mouseUp");
	CHECK(r.ok && host.lastKeyCommand == "arrowkey" && host.lastKeyArg == "left");

	/* select text/before/after forms compute offsets and select parts. */
	host.fieldText = "alpha beta\rgamma delta";
	host.selectRangeCalls = 0;
	host.stackScript = "on selAll\r  select text of field 1\rend selAll";
	r = e.send(host.stack(), "selAll");
	CHECK(r.ok);
	CHECK(host.selectRangeCalls == 1 && host.selectStart == 0 && host.selectEnd == 22);
	host.stackScript = "on selBefore\r  select before text of field 1\rend selBefore";
	r = e.send(host.stack(), "selBefore");
	CHECK(r.ok);
	CHECK(host.selectRangeCalls == 2 && host.selectStart == 0 && host.selectEnd == 0);
	host.stackScript = "on selAfter\r  select after last char of field 1\rend selAfter";
	r = e.send(host.stack(), "selAfter");
	CHECK(r.ok);
	CHECK(host.selectRangeCalls == 3 && host.selectStart == 22 && host.selectEnd == 22);
	host.stackScript = "on selChunk\r  select char 3 to 7 of field 1\rend selChunk";
	r = e.send(host.stack(), "selChunk");
	CHECK(r.ok);
	CHECK(host.selectRangeCalls == 4 && host.selectStart == 2 && host.selectEnd == 7);
	host.stackScript = "on selBeforeChar\r  select before char 3 of field 1\rend selBeforeChar";
	r = e.send(host.stack(), "selBeforeChar");
	CHECK(r.ok);
	CHECK(host.selectRangeCalls == 5 && host.selectStart == 2 && host.selectEnd == 2);
	host.selectPartCalls = 0;
	host.current = 0;
	host.stackScript = "on selBtn\r  select button 1\rend selBtn";
	r = e.send(host.stack(), "selBtn");
	CHECK(r.ok && host.selectPartCalls == 1 && host.selectedPartObject.kind == ObjectRef::Kind::Button);
	host.selectPartLineCalls = 0;
	host.selectedPartObject = {};
	host.stackScript = "on selPopup\r  select line 3 of button 1\rend selPopup";
	r = e.send(host.stack(), "selPopup");
	CHECK(r.ok && host.selectPartLineCalls == 1 && host.selectLineFrom == 3
		&& host.selectedPartObject.kind == ObjectRef::Kind::Button);
	host.stackScript.clear();

	/* export/import paint pass the file and copy the host result. */
	host.exportPaintResult.clear();
	host.buttonScript = "on mouseUp\r  export paint to file \"out.pntg\"\r  put the result into msg\rend mouseUp";
	r = e.send(host.button(), "mouseUp");
	CHECK(r.ok && host.exportPaintCalls == 1 && host.exportPaintFile == "out.pntg");
	CHECK_EQ(host.msg, "");
	host.importPaintResult = "Bad data in MacPaint file.";
	host.buttonScript = "on mouseUp\r  import paint from file \"in.pntg\"\r  put the result into msg\rend mouseUp";
	r = e.send(host.button(), "mouseUp");
	CHECK(r.ok && host.importPaintCalls == 1 && host.importPaintFile == "in.pntg");
	CHECK_EQ(host.msg, "Bad data in MacPaint file.");
	host.importPaintResult.clear();

	/* dial passes its number and optional modem command string. */
	host.dialCalls = 0;
	host.buttonScript = "on mouseUp\r  dial \"555-1212\"\rend mouseUp";
	r = e.send(host.button(), "mouseUp");
	CHECK(r.ok && host.dialCalls == 1 && host.dialNumber == "555-1212" && !host.dialModem);
	host.buttonScript = "on mouseUp\r  dial \"493-996-1010\" with modem \"ATDT\"\rend mouseUp";
	r = e.send(host.button(), "mouseUp");
	CHECK(r.ok && host.dialCalls == 2 && host.dialNumber == "493-996-1010"
		&& host.dialModem && host.dialModemCommands == "ATDT");

	/* debug checkpoint pauses the script through the host debugger; Continue
	 * resumes, Step pauses on the next statement, and low user levels ignore
	 * checkpoints. */
	e.runMessageBox("set the userLevel to 5");
	host.msg.clear();
	host.debugBreakCalls = 0;
	host.debugActions.clear();
	host.buttonScript = "on mouseUp\r  debug checkpoint\r  put \"after\" into msg\rend mouseUp";
	r = e.send(host.button(), "mouseUp");
	CHECK(r.ok);
	CHECK_EQ(host.msg, "after");
	CHECK(host.debugBreakCalls == 1);
	CHECK(host.debugReasons.size() == 1 && host.debugReasons[0] == "checkpoint");
	CHECK(host.debugHandlers.size() == 1 && host.debugHandlers[0] == "mouseup");
	CHECK(host.debugLines.size() == 1 && host.debugLines[0] == 2);
	CHECK(!host.debugScripts.empty() && host.debugScripts[0].find("debug checkpoint") != std::string::npos);
	host.msg.clear();
	host.debugBreakCalls = 0;
	host.debugReasons.clear();
	host.debugLines.clear();
	host.debugActions = { DebugAction::Step, DebugAction::Continue };
	host.buttonScript = "on mouseUp\r  debug checkpoint\r  put \"one\" into msg\r  put \"two\" into msg\rend mouseUp";
	r = e.send(host.button(), "mouseUp");
	CHECK(r.ok);
	CHECK_EQ(host.msg, "two");
	CHECK(host.debugBreakCalls == 2);
	CHECK(host.debugReasons.size() == 2 && host.debugReasons[0] == "checkpoint"
		&& host.debugReasons[1] == "step");
	CHECK(host.debugLines.size() == 2 && host.debugLines[0] == 2 && host.debugLines[1] == 3);
	host.debugBreakCalls = 0;
	host.debugActions = { DebugAction::Stop };
	host.buttonScript = "on mouseUp\r  debug checkpoint\r  put \"stopped\" into msg\rend mouseUp";
	r = e.send(host.button(), "mouseUp");
	CHECK(!r.ok && r.error == "The script was stopped.");
	CHECK(host.debugBreakCalls == 1);
	host.debugBreakCalls = 0;
	host.debugActions.clear();
	host.msg.clear();
	host.buttonScript = "on mouseUp\r  set the userLevel to 4\r  debug checkpoint\r  put \"low\" into msg\rend mouseUp";
	r = e.send(host.button(), "mouseUp");
	CHECK(r.ok && host.debugBreakCalls == 0);
	CHECK_EQ(host.msg, "low");
	e.runMessageBox("set the userLevel to 5");

	/* flash takes an optional count, clamped to a sane range. */
	host.flashCalls = 0;
	host.buttonScript = "on mouseUp\r  flash 3\rend mouseUp";
	r = e.send(host.button(), "mouseUp");
	CHECK(r.ok && host.flashCalls == 1 && host.flashTimes == 3);
	host.buttonScript = "on mouseUp\r  flash 0\rend mouseUp";
	r = e.send(host.button(), "mouseUp");
	CHECK(r.ok && host.flashCalls == 2 && host.flashTimes == 1);

	/* type passes text and the optional commandKey flag. */
	host.typeCalls = 0;
	host.buttonScript = "on mouseUp\r  type \"X\" with cmdKey\rend mouseUp";
	r = e.send(host.button(), "mouseUp");
	CHECK(r.ok);
	CHECK(host.typeCalls == 1 && host.typedText == "X" && host.typedCommandKey);
	host.buttonScript = "on mouseUp\r  type \"abc\"\rend mouseUp";
	r = e.send(host.button(), "mouseUp");
	CHECK(r.ok);
	CHECK(host.typeCalls == 2 && host.typedText == "abc" && !host.typedCommandKey);

	/* drag parses points and modifier keys. */
	host.dragCalls = 0;
	host.buttonScript = "on mouseUp\r  drag from 10,20 to 30,40 with shiftKey, commandKey\rend mouseUp";
	r = e.send(host.button(), "mouseUp");
	CHECK(r.ok);
	CHECK(host.dragCalls == 1);
	CHECK(host.dragFromH == 10 && host.dragFromV == 20);
	CHECK(host.dragToH == 30 && host.dragToV == 40);
	CHECK(host.dragShift && !host.dragOption && host.dragCommand);

	/* edit script resolves the object and hands it to the host. */
	host.editScriptCalls = 0;
	host.buttonScript = "on mouseUp\r  edit script of me\rend mouseUp";
	r = e.send(host.button(), "mouseUp");
	CHECK(r.ok);
	CHECK(host.editScriptCalls == 1);
	CHECK(host.editedScriptObject.kind == ObjectRef::Kind::Button);

	/* openCard reaches the new card's script */
	host.current = 0;
	host.cards[1].script = "on openCard\r  beep\rend openCard";
	host.buttonScript = "on mouseUp\r  go next\rend mouseUp";
	e.send(host.button(), "mouseUp");
	CHECK(host.beeps == 1);
	host.cards[1].script.clear();

	/* hide sets visible */
	host.current = 0;
	host.buttonScript = "on mouseUp\r  hide me\rend mouseUp";
	e.send(host.button(), "mouseUp");
	CHECK(!host.buttonVisible);

	/* errors carry the object and line */
	host.buttonScript = "on mouseUp\r  beep\r  unknowncmd 3\rend mouseUp";
	r = e.send(host.button(), "mouseUp");
	CHECK(!r.ok);
	CHECK_EQ(r.error, "Can't understand \"unknowncmd\".");
	CHECK(r.errorLine == 3);
	CHECK_EQ(r.errorObject, "card button \"Go\"");

	host.buttonScript = "on mouseUp\r  find \"x\" in field \"Notes\"\rend mouseUp";
	host.findResult = false;
	r = e.send(host.button(), "mouseUp");
	CHECK(r.ok && host.foundText == "x" && host.foundField == "Notes");
	host.findResult = true;
	r = e.send(host.button(), "mouseUp");
	CHECK(r.ok);

	host.buttonScript = "on mouseUp\r  sort cards by field \"Notes\" descending\rend mouseUp";
	r = e.send(host.button(), "mouseUp");
	CHECK(r.ok && host.sortField == "Notes" && !host.sortAscending);

	host.buttonScript = "on mouseUp\r  save\r  mark card\r  go home\r  go help\r  help\r  reset\r  close\rend mouseUp";
	r = e.send(host.button(), "mouseUp");
	CHECK(r.ok && host.saves == 1 && host.marked && host.homes == 1 && host.helps == 2 && host.closes == 1);

	host.buttonScript = "on mouseUp\r  go stack \"Other\"\rend mouseUp";
	host.openStackResult = true;
	r = e.send(host.button(), "mouseUp");
	CHECK(r.ok && host.openedStack == "Other");
	host.openStackResult = false;
	r = e.send(host.button(), "mouseUp");
	CHECK(r.ok && host.openedStack == "Other");
	host.buttonScript = "on mouseUp\r  go to stack \"Other\" in a new window\rend mouseUp";
	host.openStackResult = true;
	r = e.send(host.button(), "mouseUp");
	CHECK(r.ok && host.openedStack == "Other");

	/* Apple's Home stack builds its own menu and pushes a recent card.
	 * The window draws the menu; the script must still run cleanly. */
	host.fieldText.clear();
	host.buttonScript =
		"on mouseUp\r"
		"  push recent card\r"
		"  create menu \"Home\"\r"
		"  put \"One,Two\" into menu \"Home\" with \"first,second\"\r"
		"  if \"Home\" is in the menus then put \"menu\" into field 1\r"
		"  if there is no menu \"Home\" then put \"no menu\" into field 1\r"
		"  delete menu \"Home\"\r"
		"  domenu \"Quit Hypercard\"\r"
		"end mouseUp";
	r = e.send(host.button(), "mouseUp");
	CHECK(r.ok);
	CHECK_EQ(host.fieldText, "no menu");

	/* Commands common in original stacks' open/navigation handlers do not
	 * stop a script, and "in a new window" is accepted. */
	host.buttonScript =
		"on mouseUp\r"
		"  choose browse tool\r"
		"  select line 1 of cd fld \"Notes\"\r"
		"  push recent card\r"
		"  go to stack \"Other\" in a new window\r"
		"  put \"opened\" into msg\r"
		"end mouseUp";
	host.openStackResult = true;
	r = e.send(host.button(), "mouseUp");
	CHECK(r.ok);
	CHECK(host.openedStack == "Other");
	CHECK_EQ(host.msg, "opened");

	/* delete removes a named button or field through the host. */
	host.deletePartCalls = 0;
	host.deletedPart = {};
	host.deletePartResult.clear();
	host.stackScript = "on delPart\r  delete button 1\rend delPart";
	r = e.send(host.stack(), "delPart");
	CHECK(r.ok && host.deletePartCalls == 1
		&& host.deletedPart.kind == ObjectRef::Kind::Button
		&& !host.deletedPart.backgroundPart && host.deletedPart.partId == 1);
	r = e.runMessageBox("delete bg field \"Notes\"");
	CHECK(r.ok && host.deletePartCalls == 2
		&& host.deletedPart.kind == ObjectRef::Kind::Field
		&& host.deletedPart.backgroundPart && host.deletedPart.partId == 1);
	host.deletePartResult = "Can't delete that part.";
	r = e.runMessageBox("delete card field 1");
	CHECK(!r.ok && r.error == "Can't delete that part.");
	host.deletePartResult.clear();

	/* Printing commands queue pages and close printing never closes the stack. */
	host.printBeginCalls = host.printEndCalls = host.closes = 0;
	host.printCalls.clear();
	host.fieldText = "alpha beta";
	host.msg.clear();
	host.buttonScript =
		"on mouseUp\r"
		"  open printing\r"
		"  print card\r"
		"  print card from 1,2 to 30,40\r"
		"  print all cards\r"
		"  print marked cards\r"
		"  print 3 cards\r"
		"  print field 1\r"
		"  print \"hello\"\r"
		"  print \"doc\" with \"Teach\"\r"
		"  put the result into msg\r"
		"  close printing\r"
		"end mouseUp";
	r = e.send(host.button(), "mouseUp");
	CHECK(r.ok);
	CHECK(host.printBeginCalls == 1 && host.printEndCalls == 1 && host.closes == 0);
	CHECK(host.printCalls.size() == 7);
	CHECK(host.printCalls[0] == "card:101" && host.printCalls[1] == "card:101");
	CHECK(host.printCardRect && host.printCardLeft == 1 && host.printCardTop == 2
		&& host.printCardRight == 30 && host.printCardBottom == 40);
	CHECK(host.printCalls[2] == "all" && host.printCalls[3] == "marked");
	CHECK(host.printCalls[4] == "next:3" && host.printNextCount == 3);
	CHECK(host.printCalls[5] == "part:1" && host.printPartText == "alpha beta");
	CHECK(host.printCalls[6] == "text" && host.printTextValue == "hello");
	CHECK(host.printFile == "doc" && host.printApp == "Teach");
	CHECK(host.msg == "Couldn't open that application.");
	host.printBeginResult = "no such report template";
	host.printCalls.clear();
	r = e.runMessageBox("open report printing with template \"Labels\"");
	CHECK(r.ok && host.printReport && host.printTemplate == "Labels");
	CHECK(e.evaluate("the result").value == "no such report template");
	host.printBeginResult.clear();
	r = e.runMessageBox("open printing with dialog");
	CHECK(r.ok && host.printWithDialog && !host.printReport);
	r = e.runMessageBox("close printing");
	CHECK(r.ok && host.closes == 0);
	host.stackScript = "on doCopy\r  copy template \"Labels\" to stack \"Target\"\rend doCopy";
	r = e.send(host.stack(), "doCopy");
	CHECK(r.ok && host.copiedTemplate == "Labels" && host.copiedTarget == "Target");
	r = e.runMessageBox("set the printMargins to 10,20,30,40");
	CHECK(r.ok && host.printProps["printmargins"] == "10,20,30,40");
	r = e.runMessageBox("the printTextSize");
	CHECK(r.ok && r.value == "10");
	r = e.runMessageBox("reset printing");
	CHECK(r.ok && host.printResetCalls == 1);
	r = e.runMessageBox("run");
	CHECK(r.ok && r.value.empty());
	host.msg.clear();
	host.buttonScript = "on mouseUp\r  request \"the number of cards\" from this program\r  put it into msg\rend mouseUp";
	r = e.send(host.button(), "mouseUp");
	CHECK(r.ok && host.msg == "3");
	r = e.runMessageBox("request appleEvent data");
	CHECK(r.ok && e.evaluate("the result").value == "No current Apple event");
	r = e.runMessageBox("reply \"hello\"");
	CHECK(r.ok && e.evaluate("the result").value == "No current Apple event");

	/* runaway scripts stop */
	host.buttonScript = "on mouseUp\r  repeat forever\r    add 1 to x\r  end repeat\rend mouseUp";
	e.setStepLimit(10000);
	r = e.send(host.button(), "mouseUp");
	CHECK(!r.ok && r.error.find("too long") != std::string::npos);
	host.buttonScript = "on mouseUp\r  mouseUp\rend mouseUp";
	r = e.send(host.button(), "mouseUp");
	CHECK(!r.ok && r.error == "Too much recursion.");

	/* unhandled messages are not errors */
	host.buttonScript.clear();
	host.bgScript.clear();
	r = e.send(host.button(), "mouseUp");
	CHECK(r.ok && !r.handled);
}

static void testMessageBox() {
	MockHost host;
	Engine e(host);
	host.engine = &e;
	Result r = e.runMessageBox("3 * 4");
	CHECK(r.ok);
	CHECK_EQ(host.msg, "12");
	r = e.runMessageBox("go to last card");
	CHECK(r.ok && host.current == 2);
	r = e.runMessageBox("put the short name of this card");
	CHECK(r.ok);
	CHECK_EQ(host.msg, "Three");
	r = e.runMessageBox("blah blah");
	CHECK(!r.ok);
	host.bgScript = "on hello\r  put \"hi\" into msg\rend hello";
	r = e.runMessageBox("hello");
	CHECK(r.ok);
	CHECK_EQ(host.msg, "hi");
	r = e.runMessageBox("send \"go first\" to this card");
	CHECK(r.ok && host.current == 0);
}

static void testExternalDispatch() {
	MockHost host;
	Engine e(host);

	/* XCMD: an unknown command reaches the host before the "can't do"
	 * fallback. */
	Result r = e.runMessageBox("zacexternal 3");
	CHECK(r.ok);
	CHECK(host.externalCalls == 1);
	CHECK_EQ(host.externalName, "zacexternal");
	CHECK(!host.externalFunction);

	/* The handler's `it` variable reaches the XCMD helper, for EvalExpr
	 * requests such as BarButton's "item 1 of It". */
	host.engine = &e;
	host.stackScript = "on probeIt\r  get \"42,277,469,289\"\r  zacexternal 3\rend probeIt";
	r = e.send(host.stack(), "probeIt");
	CHECK(r.ok);
	CHECK_EQ(host.externalIt, "42,277,469,289");
	host.engine = nullptr;

	/* XFCN: an unknown function in an expression returns the host's value. */
	r = e.evaluate("zacexternal(3)");
	CHECK(r.ok);
	CHECK_EQ(r.value, "42");
	CHECK(host.externalCalls == 3);
	CHECK(host.externalFunction);

	/* A host error fails the script with the host's message. */
	r = e.runMessageBox("zacexternalfail");
	CHECK(!r.ok);
	CHECK_EQ(r.error, "The external failed.");

	/* A command nobody handles still gets HyperCard's usual error. */
	r = e.runMessageBox("notanexternal 3");
	CHECK(!r.ok);
	CHECK(r.error.find("Can't understand") != std::string::npos);

	/* `send` reaches an XCMD too. */
	r = e.runMessageBox("send \"zacexternal 3\" to this card");
	CHECK(r.ok);
	CHECK(host.externalName == "zacexternal");

	/* HyperCard allowed omitted middle arguments between commas. Pyramids
	 * passes an empty ink argument to ColorizeHC as "Add",pict,rect,,"copy". */
	r = e.runMessageBox("zacexternal \"Add\",\"pict\",\"0,0\",,\"copy\"");
	CHECK(r.ok);
	CHECK(host.externalArgs.size() == 5);
	if (host.externalArgs.size() == 5) {
		CHECK_EQ(host.externalArgs[0], "Add");
		CHECK_EQ(host.externalArgs[1], "pict");
		CHECK_EQ(host.externalArgs[2], "0,0");
		CHECK(host.externalArgs[3].empty());
		CHECK_EQ(host.externalArgs[4], "copy");
	}
}

static void testPlaySoundCommand() {
	MockHost host;
	Engine e(host);
	/* Pyramids' cleanup handlers call "play stop"; People at Leisure plays
	 * its snd resources by name. */
	Result r = e.runMessageBox("play stop");
	CHECK(r.ok);
	CHECK(host.soundStops == 1);
	r = e.runMessageBox("play \"chime\"");
	CHECK(r.ok);
	CHECK_EQ(host.soundName, "chime");
	r = e.evaluate("the sound");
	CHECK(r.ok);
	CHECK_EQ(r.value, "done");
}

static void testSelectionAndOpen() {
	MockHost host;
	Engine e(host);
	host.selectedWord = "flag";
	host.clickH = 89;
	host.clickV = 155;
	host.stackScript =
		"on findWord\r"
		"  click at the clickLoc\r"
		"  put the selection into chosen\r"
		"  put chosen into msg\r"
		"  select empty\r"
		"end findWord";
	Result r = e.send(host.stack(), "findWord");
	CHECK(r.ok);
	CHECK_EQ(host.msg, "flag");
	CHECK(host.clickH == 89 && host.clickV == 155);
	CHECK_EQ(eval(e, "the selection"), "");

	/* "the scroll of bg fld 1 + 26" is arithmetic outside the object
	 * reference, not a field numbered 27 (History of Psychology's Travel
	 * button depends on it). */
	r = e.runMessageBox("put the scroll of bg fld 1 + 26 into msg");
	CHECK(r.ok);
	CHECK_EQ(host.msg, "52");

	/* "go to card ... of stack ... in a new window" is accepted after
	 * resolving the card in the other stack. */
	host.current = 0;
	r = e.runMessageBox("go to card \"Two\" of stack \"Other\" in a new window");
	CHECK(r.ok);
	CHECK(host.current == 1);

	/* `put item after menu` appends without replacing the first item. */
	host.buttonScript = "on mouseUp\r  put \"Third\" after menu \"Home\"\r"
		"  set the menumessage of menuitem \"Third\" of menu \"Home\" to RunThird\rend mouseUp";
	host.menuItem.clear();
	r = e.send(host.button(), "mouseUp");
	CHECK(r.ok);
	CHECK_EQ(host.putMenuItem, "Third");
	CHECK(host.putMenuMode == 1);

	/* `open` reaches the host; `open file`/`read from file`/`close file`
	 * work with a file stream. */
	host.openDocumentResult.clear();
	r = e.runMessageBox("open \"CD:Help:Tour\"");
	CHECK(r.ok);
	CHECK_EQ(host.openedDocument, "CD:Help:Tour");
	CHECK_EQ(eval(e, "the result"), "");
	host.openDocumentResult = "classic app";
	r = e.runMessageBox("open \"CD:Help:Tour\" with \"Finder\"");
	CHECK(r.ok);
	CHECK_EQ(host.openedWith, "Finder");
	CHECK_EQ(eval(e, "the result"), "classic app");
	host.fileContent = "hello world";
	host.msg.clear();
	r = e.runMessageBox("open file \"CD:Notes\"");
	CHECK(r.ok && host.openedTextFile);
	host.stackScript =
		"on readIt\r"
		"  read from file \"CD:Notes\" for 5\r"
		"  put it into msg\r"
		"  close file \"CD:Notes\"\r"
		"end readIt";
	r = e.send(host.stack(), "readIt");
	CHECK(r.ok);
	CHECK_EQ(host.msg, "hello");
	CHECK(host.closedTextFile);
}

static void testXcmdWindows() {
	MockHost host;
	Engine e(host);
	host.hasWindowResult = true;

	/* XCMD windows are part of the window list and respond to show/hide/
	 * close, property access and "send to window". */
	Result r = e.runMessageBox("set the controllerVisible of window \"Movie\" to true");
	CHECK(r.ok);
	CHECK_EQ(host.windowProps["controllervisible"], "true");
	r = e.runMessageBox("show window \"Movie\"");
	CHECK(r.ok);
	CHECK_EQ(host.shownWindow, "Movie");
	CHECK(host.windowVisibleResult);
	r = e.runMessageBox("send \"Play\" to window \"Movie\"");
	CHECK(r.ok);
	CHECK_EQ(host.windowMessageTarget, "Movie");
	CHECK_EQ(host.windowMessage, "Play");
	/* Bare word constants in XCMD command arguments evaluate: Pyramids
	 * calls DrawPictRes empty,"PrevDepressed",475,345. */
	host.externalArgs.clear();
	r = e.runMessageBox("zacexternal empty, unnamed, true, 5");
	CHECK(r.ok);
	CHECK(host.externalArgs.size() == 4);
	if (host.externalArgs.size() == 4) {
		CHECK(host.externalArgs[0].empty());
		CHECK_EQ(host.externalArgs[1], "unnamed");
		CHECK_EQ(host.externalArgs[2], "true");
		CHECK_EQ(host.externalArgs[3], "5");
	}
	r = e.runMessageBox("if there is a window \"Movie\" then close window \"Movie\"");
	CHECK(r.ok);
	CHECK_EQ(host.closedWindow, "Movie");
	CHECK(!host.hasWindowResult);
	r = e.runMessageBox("hide window \"Movie\"");
	CHECK(r.ok);
	CHECK_EQ(host.hiddenWindow, "Movie");
	CHECK(!host.windowVisibleResult);
}

static void testDeleteOutOfRangeAndMenu() {
	MockHost host;
	Engine e(host);
	host.engine = &e;

	/* `delete char` beyond the end (and of an empty string) is a no-op, not
	 * a std::out_of_range crash: Pyramids' show1Map shortens names this way. */
	host.buttonScript =
		"on mouseUp\r"
		"  put \"abc\" into x\r"
		"  delete char 5 of x\r"
		"  put \"\" into y\r"
		"  delete char 1 of y\r"
		"  put \"abcdef\" into z\r"
		"  delete char 2 to 99 of z\r"
		"  put x & \"|\" & y & \"|\" & z into field 1\r"
		"end mouseUp";
	Result r = e.send(host.button(), "mouseUp");
	CHECK(r.ok);
	CHECK_EQ(host.fieldText, "abc||a");

	/* doMenu with its optional menu name reaches a stack's doMenu handler,
	 * and `pass doMenu` falls through to HyperCard's built-in menu action. */
	host.menuCalls = 0;
	host.menuItem.clear();
	host.msg.clear();
	host.stackScript =
		"on doMenu menuItem, menuName\r"
		"  put menuItem & \"/\" & menuName into msg\r"
		"  pass doMenu\r"
		"end doMenu";
	host.buttonScript = "on mouseUp\r  doMenu \"Quit HyperCard\",\"File\"\rend mouseUp";
	r = e.send(host.button(), "mouseUp");
	CHECK(r.ok);
	CHECK_EQ(host.msg, "Quit HyperCard/File");
	CHECK(host.menuCalls == 1);
	CHECK_EQ(host.menuItem, "Quit HyperCard");

	/* Without a handler the built-in still receives the first argument. */
	host.menuCalls = 0;
	host.menuItem.clear();
	host.stackScript.clear();
	host.buttonScript = "on mouseUp\r  domenu \"Quit HyperCard\",\"File\"\rend mouseUp";
	r = e.send(host.button(), "mouseUp");
	CHECK(r.ok);
	CHECK(host.menuCalls == 1);
	CHECK_EQ(host.menuItem, "Quit HyperCard");

	/* push card / pop card round-trips the current card, carrying the host
	 * window identity so another stack window can pop back to it. */
	host.cards[0].script.clear();
	host.cards[1].script.clear();
	host.cards[2].script.clear();
	host.stackScript.clear();
	host.current = 0;
	host.windowId = 17;
	host.buttonScript =
		"on mouseUp\r"
		"  push card\r"
		"  go to last card\r"
		"  pop card\r"
		"end mouseUp";
	r = e.send(host.button(), "mouseUp");
	CHECK(r.ok);
	CHECK(host.current == 0);
	CHECK(host.log.size() >= 2);
	/* pop back did not inherit the previous current card's local state */
	host.windowId = 0;

	/* An XCMD's WinCommand callback sends a raw message string up the
	 * current card's path, where Home's stack handler can receive it. */
	host.msg.clear();
	host.stackScript = "on WinCommand fileName\r  put fileName into msg\rend WinCommand";
	Result raw = e.sendTextMessage("WinCommand G024");
	CHECK(raw.ok);
	CHECK_EQ(host.msg, "G024");
}

static void testMouseClickAndPicture() {
	MockHost host;
	Engine e(host);
	host.engine = &e;
	/* A click before the handler starts doesn't count; a click while it
	 * runs exits `repeat until the mouseClick`. */
	host.clicks = 4;
	CHECK_EQ(eval(e, "the mouseClick"), "false");
	host.clicks = 0;
	host.clickOnPump = true;
	host.stackScript =
		"on waitClick\r"
		"  repeat until the mouseClick\r"
		"  end repeat\r"
		"  put \"clicked\" into msg\r"
		"end waitClick";
	Result r = e.send(host.stack(), "waitClick");
	CHECK(r.ok);
	CHECK_EQ(host.msg, "clicked");

	/* A quoted field name ends at its quote: the "&" belongs to the
	 * expression, not the field name (People at Leisure's openCard). */
	host.fieldText = "alpha beta";
	CHECK_EQ(eval(e, "first line of field \"Notes\" & \".PICT\""), "alpha beta.PICT");

	/* Scripted click and the Picture command are accepted; Picture sets
	 * the result empty and is dispatched to the host. */
	r = e.runMessageBox("click at 443,310");
	CHECK(r.ok);
	r = e.runMessageBox("picture \"CD:Thumbs:One.PICT\",file,rect,false,32");
	CHECK(r.ok);
	CHECK_EQ(eval(e, "the result"), "");
	CHECK_EQ(host.pictureStyle, "rect");
	CHECK(!host.pictureVisible);
	CHECK(host.pictureDepth == 32);
	/* HyperCard 2.0-era calls put a bit depth in the fourth slot. */
	r = e.runMessageBox("picture \"Freud\",resource,roundRect,0");
	CHECK(r.ok);
	CHECK_EQ(host.pictureStyle, "roundRect");
	CHECK_EQ(host.pictureSource, "resource");
	CHECK(host.pictureVisible);
	CHECK(host.pictureDepth == 0);
}

static void testTextFileStreams() {
	MockHost host;
	Engine e(host);
	host.engine = &e;

	/* Reads advance through the open file; until delimiters are included. */
	host.textFiles.clear();
	host.readOnlyTextFiles.clear();
	host.fileContent = "alpha\tbeta\tgamma\rdelta";
	host.stackScript =
		"on readIt\r"
		"  open file \"CD:Notes\"\r"
		"  read from file \"CD:Notes\" until tab\r"
		"  put it into firstPart\r"
		"  read from file \"CD:Notes\" until tab\r"
		"  put it into secondPart\r"
		"  read from file \"CD:Notes\" until return\r"
		"  put it into thirdPart\r"
		"  read from file \"CD:Notes\" until eof\r"
		"  put firstPart & \"|\" & secondPart & \"|\" & thirdPart & \"|\" & it into msg\r"
		"  close file \"CD:Notes\"\r"
		"end readIt";
	Result r = e.send(host.stack(), "readIt");
	CHECK(r.ok);
	CHECK_EQ(host.msg, "alpha\t|beta\t|gamma\r|delta");

	/* at with a positive, zero, or negative offset; the position follows. */
	host.textFiles.clear();
	host.readOnlyTextFiles.clear();
	host.fileContent = "abcdefghij";
	host.stackScript =
		"on offsets\r"
		"  open file \"CD:Data\"\r"
		"  read from file \"CD:Data\" at 3 for 4\r"
		"  put it into a\r"
		"  read from file \"CD:Data\" at -4 for 2\r"
		"  put it into b\r"
		"  read from file \"CD:Data\" at 0 until eof\r"
		"  put it into c\r"
		"  read from file \"CD:Data\" for 2\r"
		"  put a & \"|\" & b & \"|\" & c & \"|\" & it into msg\r"
		"  close file \"CD:Data\"\r"
		"end offsets";
	r = e.send(host.stack(), "offsets");
	CHECK(r.ok);
	CHECK_EQ(host.msg, "defg|gh|abcdefghij|");

	host.stackScript =
		"on sequential\r"
		"  open file \"CD:Data\"\r"
		"  read from file \"CD:Data\" at 2 for 3\r"
		"  put it into a\r"
		"  read from file \"CD:Data\" for 2\r"
		"  put it into b\r"
		"  read from file \"CD:Data\" until \"i;\"\r"
		"  put a & \"|\" & b & \"|\" & it into msg\r"
		"  close file \"CD:Data\"\r"
		"end sequential";
	r = e.send(host.stack(), "sequential");
	CHECK(r.ok);
	CHECK_EQ(host.msg, "cde|fg|hi");

	/* until constants and a multi-character set stop after the delimiter. */
	host.textFiles.clear();
	host.readOnlyTextFiles.clear();
	host.fileContent = "one,two;three\nfour";
	host.stackScript =
		"on stops\r"
		"  open file \"CD:Data\"\r"
		"  read from file \"CD:Data\" until comma\r"
		"  put it into a\r"
		"  read from file \"CD:Data\" until \";:\"\r"
		"  put it into b\r"
		"  read from file \"CD:Data\" until linefeed\r"
		"  put it into c\r"
		"  read from file \"CD:Data\" until eof\r"
		"  put a & \"|\" & b & \"|\" & c & \"|\" & it into msg\r"
		"  close file \"CD:Data\"\r"
		"end stops";
	r = e.send(host.stack(), "stops");
	CHECK(r.ok);
	CHECK_EQ(host.msg, "one,|two;|three\n|four");

	/* for N reads consecutive chunks, and NUL bytes come back as spaces. */
	host.textFiles.clear();
	host.readOnlyTextFiles.clear();
	host.fileContent = std::string("a\0bcdef", 7);
	host.stackScript =
		"on chunks\r"
		"  open file \"CD/Bytes\"\r"
		"  read from file \"CD/Bytes\" for 2\r"
		"  put it into a\r"
		"  read from file \"CD/Bytes\" for 2\r"
		"  put a & \"|\" & it into msg\r"
		"  close file \"CD/Bytes\"\r"
		"end chunks";
	r = e.send(host.stack(), "chunks");
	CHECK(r.ok);
	CHECK_EQ(host.msg, "a |bc");

	/* Errors go into the result, and opening twice or closing twice fails. */
	host.textFiles.clear();
	host.readOnlyTextFiles.clear();
	host.fileContent = "hello";
	host.stackScript =
		"on errs\r"
		"  read from file \"CD/Notes\" for 2\r"
		"  put the result into e1\r"
		"  open file \"CD/Notes\"\r"
		"  put the result into e2\r"
		"  open file \"CD/Notes\"\r"
		"  put the result into e3\r"
		"  close file \"CD/Notes\"\r"
		"  put the result into e4\r"
		"  close file \"CD/Notes\"\r"
		"  put the result into e5\r"
		"  put e1 & \"|\" & e2 & \"|\" & e3 & \"|\" & e4 & \"|\" & e5 into msg\r"
		"end errs";
	r = e.send(host.stack(), "errs");
	CHECK(r.ok);
	CHECK_EQ(host.msg, "File not open.||File is already open.||File not open.");

	host.openTextError = "Can't create that file.";
	host.stackScript = "on badOpen\r  open file \"X\"\r  put the result into msg\rend badOpen";
	r = e.send(host.stack(), "badOpen");
	CHECK(r.ok);
	CHECK_EQ(host.msg, "Can't create that file.");
	host.openTextError.clear();

	/* write replaces on the first sequential write, then appends. */
	host.textFiles["CD/Out"] = "old contents";
	host.stackScript =
		"on wrote\r"
		"  open file \"CD/Out\"\r"
		"  write \"new\" to file \"CD/Out\"\r"
		"  write \"!\" to file \"CD/Out\"\r"
		"  put the result into r\r"
		"  close file \"CD/Out\"\r"
		"  put r into msg\r"
		"end wrote";
	r = e.send(host.stack(), "wrote");
	CHECK(r.ok);
	CHECK_EQ(host.msg, "");
	CHECK_EQ(host.textFiles["CD/Out"], "new!");

	/* An explicit offset writes in place without replacing the rest. */
	host.textFiles["CD/Out"] = "0123456789";
	host.stackScript =
		"on overwrite\r"
		"  open file \"CD/Out\"\r"
		"  write \"AB\" to file \"CD/Out\" at 3\r"
		"  write \"DE\" to file \"CD/Out\"\r"
		"  close file \"CD/Out\"\r"
		"end overwrite";
	r = e.send(host.stack(), "overwrite");
	CHECK(r.ok);
	CHECK_EQ(host.textFiles["CD/Out"], "012ABDE789");

	host.textFiles["CD/Out"] = "0123456789";
	host.stackScript =
		"on appendAt\r"
		"  open file \"CD/Out\"\r"
		"  write \"AB\" to file \"CD/Out\" at eof\r"
		"  write \"C\" to file \"CD/Out\"\r"
		"  close file \"CD/Out\"\r"
		"end appendAt";
	r = e.send(host.stack(), "appendAt");
	CHECK(r.ok);
	CHECK_EQ(host.textFiles["CD/Out"], "0123456789ABC");

	host.textFiles["CD/Out"] = "0123456789";
	host.stackScript =
		"on negativeAt\r"
		"  open file \"CD/Out\"\r"
		"  write \"XY\" to file \"CD/Out\" at -3\r"
		"  close file \"CD/Out\"\r"
		"end negativeAt";
	r = e.send(host.stack(), "negativeAt");
	CHECK(r.ok);
	CHECK_EQ(host.textFiles["CD/Out"], "0123456XY9");

	/* Writing errors report through the result. */
	host.stackScript =
		"on badWrite\r"
		"  write \"x\" to file \"CD/Missing\"\r"
		"  put the result into msg\r"
		"end badWrite";
	r = e.send(host.stack(), "badWrite");
	CHECK(r.ok);
	CHECK_EQ(host.msg, "File not open.");

	host.textFiles["CD/RO"] = "read only";
	host.readOnlyTextFiles["CD/RO"] = true;
	host.stackScript =
		"on readOnlyWrite\r"
		"  open file \"CD/RO\"\r"
		"  write \"x\" to file \"CD/RO\"\r"
		"  put the result into msg\r"
		"  close file \"CD/RO\"\r"
		"end readOnlyWrite";
	r = e.send(host.stack(), "readOnlyWrite");
	CHECK(r.ok);
	CHECK_EQ(host.msg, "File is open read-only.");
	host.readOnlyTextFiles.clear();
	CHECK_EQ(host.textFiles["CD/RO"], "read only");

	host.writeTextError = "Error writing to file.";
	host.textFiles["CD/Err"] = "old";
	host.stackScript =
		"on writeError\r"
		"  open file \"CD/Err\"\r"
		"  write \"x\" to file \"CD/Err\"\r"
		"  put the result into msg\r"
		"  close file \"CD/Err\"\r"
		"end writeError";
	r = e.send(host.stack(), "writeError");
	CHECK(r.ok);
	CHECK_EQ(host.msg, "Error writing to file.");
	host.writeTextError.clear();
}

static void testTextWindowVisibleHelper() {
	MockHost host;
	Engine e(host);
	host.engine = &e;
	host.windowsList = "Home\rW1";
	host.windowVisibleResult = true;
	host.stackScript =
		"function textWinVisible\r"
		"  global winCounter\r"
		"  if winCounter <= 0 then return false\r"
		"  repeat with winNum = 1 to winCounter\r"
		"    put \"W\"&winNum into winName\r"
		"    if winName is in the windows then\r"
		"      if the visible of window winName is true then return true\r"
		"    end if\r"
		"  end repeat\r"
		"  return false\r"
		"end textWinVisible\r"
		"on setCounter\r"
		"  global winCounter\r"
		"  put 1 into winCounter\r"
		"end setCounter";
	Result r = e.send(host.stack(), "setCounter");
	CHECK(r.ok);
	const std::string v = eval(e, "textWinVisible()");
	CHECK_EQ(v, "true");
	CHECK_EQ(host.windowVisibleQuery, "W1");
	CHECK_EQ(eval(e, "visible of window \"W1\" is true"), "true");
	CHECK_EQ(host.windowVisibleQuery, "W1");
}

static void testLibraryStacks() {
	MockHost host;
	Engine e(host);
	host.engine = &e;

	/* start using/stop using parse the stack expression and update the
	 * global stacksInUse list.  A later start using is inserted closest
	 * to the current stack. */
	Result r = e.runMessageBox("start using stack \"Lib\"");
	CHECK(r.ok);
	CHECK_EQ(host.lastStarted, "Lib");
	CHECK(!host.lastStartThisStack);
	CHECK_EQ(e.evaluate("the stacksInUse").value, "Lib");
	r = e.runMessageBox("start using stack \"Other\"");
	CHECK(r.ok);
	CHECK_EQ(e.evaluate("the stacksInUse").value, "Other\rLib");
	r = e.runMessageBox("start using this stack");
	CHECK(r.ok);
	CHECK(host.lastStartThisStack);
	CHECK_EQ(e.evaluate("the number of lines of the stacksInUse").value, "3");
	r = e.runMessageBox("stop using stack \"Lib\"");
	CHECK(r.ok);
	CHECK_EQ(host.lastStopped, "Lib");
	CHECK_EQ(e.evaluate("the stacksInUse").value, "Test\rOther");

	host.startUsingResult = false;
	r = e.runMessageBox("start using stack \"Missing\"");
	CHECK(r.ok);
	CHECK_EQ(e.evaluate("the result").value, "Can't start using that stack.");
	host.startUsingResult = true;

	host.stackScript = "on startSelf\r  start using me\rend startSelf";
	r = e.send(host.stack(), "startSelf");
	CHECK(r.ok);
	CHECK(host.lastStartThisStack);

	/* Handlers in a used stack's stack script receive messages after the
	 * current stack and before Home. */
	ObjectRef first;
	first.kind = ObjectRef::Kind::Stack;
	first.stackWindow = 101;
	ObjectRef second;
	second.kind = ObjectRef::Kind::Stack;
	second.stackWindow = 102;
	host.libraryRefs = { first, second };
	host.libraryScripts = {
		"on libCmd\r  put \"first\" into msg\rend libCmd\r"
		"function libDouble n\r  return n * 2\rend libDouble\r"
		"on both\r  put \"one\" into msg\r  pass both\rend both",
		"on both\r  put \" two\" after msg\rend both"
	};
	r = e.runMessageBox("libCmd");
	CHECK(r.ok);
	CHECK_EQ(host.msg, "first");
	r = e.runMessageBox("put libDouble(21) into msg");
	CHECK(r.ok);
	CHECK_EQ(host.msg, "42");
	host.buttonScript = "on mouseUp\r  libCmd\rend mouseUp";
	r = e.send(host.button(), "mouseUp");
	CHECK(r.ok);
	CHECK_EQ(host.msg, "first");
	host.buttonScript = "on mouseUp\r  both\rend mouseUp";
	r = e.send(host.button(), "mouseUp");
	CHECK(r.ok);
	CHECK_EQ(host.msg, "one two");
}

static void testExpandedBooksLanguage() {
	MockHost host;
	Engine e(host);
	host.engine = &e;

	/* getStackPath's word/char/item deletes leave no quote or colon behind. */
	host.stackScript =
		"on pathTest\r"
		"  get long name of this stack\r"
		"  delete word 1 of it\r"
		"  delete char 1 of it\r"
		"  delete last char of it\r"
		"  set itemdelimiter to \":\"\r"
		"  delete last item of it\r"
		"  set itemdelimiter to \",\"\r"
		"  put it & \":\" into msg\r"
		"end pathTest\r"
		"on sortItems\r"
		"  put \"3,1,2\" into x\r"
		"  sort items of x numeric\r"
		"  put x into msg\r"
		"end sortItems\r"
		"on sortLines\r"
		"  put \"a\" & return & \"b\" into x\r"
		"  sort x descending\r"
		"  put x into msg\r"
		"end sortLines\r"
		"on idTest\r"
		"  put short id of this cd into msg\r"
		"end idTest\r"
		"on windowVar\r"
		"  put \"window W1\" into what\r"
		"  set visible of what to true\r"
		"end windowVar\r"
		"on putMenuItems\r"
		"  put menu \"Books\" into msg\r"
		"end putMenuItems";
	Result r = e.send(host.stack(), "pathTest");
	CHECK(r.ok);
	CHECK_EQ(host.msg, ":home:Desktop:");
	r = e.send(host.stack(), "sortItems");
	CHECK(r.ok);
	CHECK_EQ(host.msg, "1,2,3");
	r = e.send(host.stack(), "sortLines");
	CHECK(r.ok);
	CHECK_EQ(host.msg, "b\ra");
	r = e.send(host.stack(), "idTest");
	CHECK(r.ok);
	CHECK_EQ(host.msg, "101");
	r = e.send(host.stack(), "windowVar");
	CHECK(r.ok);
	CHECK_EQ(host.shownWindow, "W1");
	CHECK_EQ(eval(e, "the short id of this card"), "101");
	CHECK_EQ(eval(e, "number of cards in bg \"details\""), "5");
	CHECK_EQ(eval(e, "number of menus"), "3");
	CHECK_EQ(eval(e, "number of menuitems in menu \"Books\""), "3");
	host.menuItemsValue = "Tool Palette\r-\rLarge Print";
	r = e.send(host.stack(), "putMenuItems");
	CHECK(r.ok);
	CHECK_EQ(host.msg, "Tool Palette\r-\rLarge Print");

	host.menuValues["books|Tool Palette|checkmark"] = "true";
	host.menuValues["books|Tool Palette|enabled"] = "true";
	CHECK_EQ(eval(e, "checkmark of menuitem \"Tool Palette\" of menu \"books\""), "true");
	CHECK_EQ(eval(e, "the checkmark of menuitem \"Tool Palette\" of menu \"books\""), "true");
	CHECK_EQ(eval(e, "there is a menuitem \"Tool Palette\" of menu \"books\""), "true");
	CHECK_EQ(eval(e, "there is no menuitem \"Large Print\" of menu \"books\""), "true");
	CHECK_EQ(eval(e, "enabled of menuitem \"Tool Palette\" of menu \"books\""), "true");

	host.windowProps["rect"] = "1,2,3,4";
	CHECK_EQ(eval(e, "rect of window \"W1\""), "1,2,3,4");
	CHECK_EQ(eval(e, "mouse()"), "up");
	host.mouseIsDown = true;
	CHECK_EQ(eval(e, "mouse()"), "down");
	host.mouseIsDown = false;
	CHECK(!eval(e, "heapspace()").empty());
	CHECK_EQ(eval(e, "cd fld \"Notes\" in cd 1"), "alpha beta");

	/* lockMessages is HyperCard's application-wide property. */
	Engine other(host);
	r = e.runMessageBox("set lockmessages to true");
	CHECK(r.ok);
	CHECK(Engine::messagesLocked());
	CHECK_EQ(other.evaluate("the lockmessages").value, "true");
	e.runMessageBox("set lockmessages to false");
	CHECK(!Engine::messagesLocked());
}

static void testConvertCommand() {
	MockHost host;
	Engine e(host);
	host.engine = &e;
	auto run = [&](const std::string &body) {
		host.msg.clear();
		host.fieldText.clear();
		host.buttonScript = "on mouseUp\r" + body + "\rend mouseUp";
		Result r = e.send(host.button(), "mouseUp");
		if (!r.ok) return std::string("ERROR: ") + r.error;
		return host.msg;
	};

	/* dateItems to every output format (Oct 17 1989 was a Tuesday). */
	CHECK_EQ(run("put \"1989,10,17,17,15,15,3\" into d\rconvert d to long date\rput d into msg"),
		"Tuesday, October 17, 1989");
	CHECK_EQ(run("put \"1989,10,17,17,15,15,3\" into d\rconvert d to abbreviated date\rput d into msg"),
		"Tue, Oct 17, 1989");
	CHECK_EQ(run("put \"1989,10,17,17,15,15,3\" into d\rconvert d to abbrev date\rput d into msg"),
		"Tue, Oct 17, 1989");
	CHECK_EQ(run("put \"1989,10,17,17,15,15,3\" into d\rconvert d to abbr date\rput d into msg"),
		"Tue, Oct 17, 1989");
	CHECK_EQ(run("put \"1989,10,17,17,15,15,3\" into d\rconvert d to short date\rput d into msg"),
		"10/17/89");
	CHECK_EQ(run("put \"1989,10,17,17,15,15,3\" into d\rconvert d to long time\rput d into msg"),
		"5:15:15 PM");
	CHECK_EQ(run("put \"1989,10,17,17,15,15,3\" into d\rconvert d to short time\rput d into msg"),
		"5:15 PM");
	CHECK_EQ(run("put \"1989,10,17,17,15,15,3\" into d\rconvert d to abbreviated time\rput d into msg"),
		"5:15 PM");
	CHECK_EQ(run("put \"1989,10,17,17,15,15,3\" into d\rconvert d to long date and short time\rput d into msg"),
		"Tuesday, October 17, 1989 5:15 PM");
	CHECK_EQ(run("put \"1989,10,17,17,15,15,3\" into d\rconvert d to dateItems\rput d into msg"),
		"1989,10,17,17,15,15,3");
	CHECK_EQ(run("put \"4/9/93\" into d\rconvert d to long date\rput d into msg"),
		"Friday, April 9, 1993");

	/* Midnight and noon use 12 AM and 12 PM. */
	CHECK_EQ(run("convert \"2000,1,1,0,5,0,7\" to long time\rput it into msg"), "12:05:00 AM");
	CHECK_EQ(run("convert \"2000,1,1,12,5,0,7\" to short time\rput it into msg"), "12:05 PM");

	/* Parsing named, numeric, combined, time-only and partial dateItems. */
	CHECK_EQ(run("convert \"Friday, April 9, 1993\" to dateItems\rput it into msg"),
		"1993,4,9,0,0,0,6");
	CHECK_EQ(run("convert \"Fri, Apr 9, 1993\" to short date\rput it into msg"), "4/9/93");
	CHECK_EQ(run("convert \"April 9, 1993\" to dateItems\rput it into msg"),
		"1993,4,9,0,0,0,6");
	CHECK_EQ(run("convert \"4-9-1993\" to short date\rput it into msg"), "4/9/93");
	CHECK_EQ(run("convert \"4/9/93 5:15 PM\" to dateItems\rput it into msg"),
		"1993,4,9,17,15,0,6");
	CHECK_EQ(run("convert \"4/9/93 5:15:09 PM\" to long time\rput it into msg"), "5:15:09 PM");
	CHECK_EQ(run("convert \"5:15 PM\" to dateItems\rput it into msg"),
		"1904,1,1,17,15,0,6");
	CHECK_EQ(run("convert \"1993,4,9\" to dateItems\rput it into msg"),
		"1993,4,9,0,0,0,6");
	CHECK_EQ(run("convert \"1993,4,9\" to long date\rput it into msg"),
		"Friday, April 9, 1993");
	CHECK_EQ(run(
		"put \"1993\" into y\r"
		"put \"4\" into m\r"
		"put \"9\" into d\r"
		"convert (y & \",\" & m & \",\" & d) to seconds\r"
		"convert it to short date\r"
		"put it into msg"), "4/9/93");
	CHECK_EQ(run("convert (the long date) to seconds\rput (it is a number) into msg"), "true");

	/* Explicit source formats. */
	CHECK_EQ(run("convert \"4/9/93\" from short date to dateItems\rput it into msg"),
		"1993,4,9,0,0,0,6");
	CHECK_EQ(run("convert \"4/9/93 5:15 PM\" from date and time to dateItems\rput it into msg"),
		"1993,4,9,17,15,0,6");
	CHECK_EQ(run("convert \"Friday, April 9, 1993 5:15:00 PM\" from long date and long time to dateItems\rput it into msg"),
		"1993,4,9,17,15,0,6");
	CHECK_EQ(run("convert \"19:05\" from time to long time\rput it into msg"), "7:05:00 PM");

	/* seconds round-trips through the Mac epoch. */
	CHECK_EQ(run(
		"put \"1989,10,17,12,15,15,3\" into d\r"
		"convert d to seconds\r"
		"put d into s\r"
		"convert s from seconds to dateItems\r"
		"put s into msg"),
		"1989,10,17,12,15,15,3");
	CHECK_EQ(run(
		"put \"1989,10,17,12,15,15,3\" into d\r"
		"convert d to seconds\r"
		"convert d to dateItems\r"
		"put d into msg"),
		"1989,10,17,12,15,15,3");

	/* Literal input goes to It; container input changes the container and
	 * leaves It alone. A chunk of a container is changed in place. */
	CHECK_EQ(run("convert \"4/9/93\" to long date\rput it & \"|\" & the result into msg"),
		"Friday, April 9, 1993|");
	CHECK_EQ(run(
		"put \"keep\" into it\r"
		"put \"4/9/93\" into d\r"
		"convert d to long date\r"
		"put it & \"|\" & d into msg"),
		"keep|Friday, April 9, 1993");
	CHECK_EQ(run(
		"put \"a\" & return & \"4/9/93\" into data\r"
		"convert line 2 of data to long date\r"
		"put data into msg"),
		"a\rFriday, April 9, 1993");
	CHECK_EQ(run(
		"put \"4/9/93\" into field 1\r"
		"convert field 1 to long date\r"
		"put field 1 into msg"),
		"Friday, April 9, 1993");

	/* Invalid input sets the result and leaves the container alone. */
	CHECK_EQ(run(
		"put \"keep\" into d\r"
		"convert d to dateItems\r"
		"put d & \"|\" & the result into msg"),
		"keep|Invalid date");
	CHECK_EQ(run("convert \"2/30/93\" to seconds\rput the result into msg"), "Invalid date");
	CHECK_EQ(run("convert \"Wednesday, May 6, 1993\" to dateItems\rput the result into msg"),
		"Invalid date");
	CHECK_EQ(run("convert \"1993,4,9,0,0,0,7\" to long date\rput the result into msg"),
		"Invalid date");
	CHECK_EQ(run("convert \"4/9/93\" from long date to seconds\rput the result into msg"),
		"Invalid date");
	CHECK_EQ(run("convert \"Friday, April 9, 1993\" from short date to seconds\rput the result into msg"),
		"Invalid date");
	CHECK_EQ(run(
		"convert \"bad\" to seconds\r"
		"convert \"4/9/93\" to short date\r"
		"put the result into msg"), "");

	/* The message box recognizes convert as a built-in command. */
	Result r = e.runMessageBox("convert \"4/9/93\" to dateItems");
	CHECK(r.ok);
	CHECK_EQ(e.evaluate("the result").value, "");
	r = e.runMessageBox("convert \"bogus\" to dateItems");
	CHECK(r.ok);
	CHECK_EQ(e.evaluate("the result").value, "Invalid date");
}

static void testPowerToolsLanguage() {
	MockHost host;
	Engine e(host);
	host.engine = &e;

	CHECK_EQ(eval(e, "the version of HyperCard"), "2.41");
	CHECK_EQ(eval(e, "the version of HyperCard < 2.1"), "false");
	host.windowsList = "Power Tools\rPelican\rMessage";
	CHECK_EQ(eval(e, "the number of windows"), "3");
	CHECK_EQ(eval(e, "the tool"), "Browse Tool");
	Result r = e.runMessageBox("set the tool to \"Lasso Tool\"");
	CHECK(r.ok);
	CHECK(host.chooseToolCalls == 1);
	CHECK_EQ(host.chosenTool, "Lasso Tool");
	CHECK_EQ(eval(e, "the tool"), "Lasso Tool");

	/* Style properties address chunks inside fields. */
	host.fieldText = "one\rTwo\rthree";
	host.chunkValue = "bold,underline";
	CHECK_EQ(eval(e, "the textStyle of line 2 of bg field \"Notes\""), "bold,underline");
	CHECK_EQ(host.chunkReadProperty, "textstyle");
	CHECK(host.chunkReadStart == 4 && host.chunkReadEnd == 7);
	r = e.runMessageBox("set the textStyle of line 2 of bg field \"Notes\" to plain");
	CHECK(r.ok);
	CHECK_EQ(host.chunkSetProperty, "textstyle");
	CHECK_EQ(host.chunkSetValue, "plain");
	CHECK(host.chunkSetStart == 4 && host.chunkSetEnd == 7);

	/* Chunk expressions can name the object of a property. */
	host.stackScript =
		"on chunkObject\r"
		"  put \"card field 1\" into fieldList\r"
		"  put the scroll of item 1 of fieldList into msg\r"
		"  set scroll of (item 1 of fieldList) to 42\r"
		"end chunkObject\r"
		"on countVar\r"
		"  put \"cd btns\" into theObjs\r"
		"  put number of theObjs into msg\r"
		"end countVar\r"
		"on buttonConcat\r"
		"  put 1 into i\r"
		"  put name of card btn i & \"!\" into msg\r"
		"end buttonConcat\r";
	r = e.send(host.stack(), "chunkObject");
	CHECK(r.ok);
	if (!r.ok) fprintf(stderr, "  %s (line %d)\n", r.error.c_str(), r.errorLine);
	CHECK_EQ(host.msg, "26");
	CHECK_EQ(host.fieldScrollSet, "42");
	host.msg.clear();
	r = e.send(host.stack(), "countVar");
	CHECK(r.ok);
	CHECK_EQ(host.msg, "1");
	host.msg.clear();
	r = e.send(host.stack(), "buttonConcat");
	CHECK(r.ok);
	CHECK_EQ(host.msg, "card button \"Go\"!");
	host.current = 0;
	CHECK_EQ(eval(e, "number of card buttons"), "1");

	/* One-argument functions can drop the "the"/parentheses before "of". */
	host.fieldText = "alpha beta";
	CHECK_EQ(eval(e, "charToNum of last char of field \"Notes\""), "97");

	/* type accepts a comma-separated modifier list. */
	host.typeCalls = 0;
	r = e.runMessageBox("type \"V\" with shiftkey,cmdKey");
	CHECK(r.ok);
	CHECK_EQ(host.typedText, "V");
	CHECK(host.typedCommandKey);
}

int main() {
	testTokens();
	testCompile();
	testChunks();
	testExpressions();
	testHandlers();
	testMessageBox();
	testExternalDispatch();
	testPlaySoundCommand();
	testSelectionAndOpen();
	testXcmdWindows();
	testDeleteOutOfRangeAndMenu();
	testMouseClickAndPicture();
	testTextWindowVisibleHelper();
	testLibraryStacks();
	testExpandedBooksLanguage();
	testConvertCommand();
	testTextFileStreams();
	testPowerToolsLanguage();
	if (failures) {
		fprintf(stderr, "%d failure(s)\n", failures);
		return 1;
	}
	printf("hypertalk: all tests passed\n");
	return 0;
}
