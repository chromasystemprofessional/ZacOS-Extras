#pragma once

/*
 * A HyperTalk interpreter: the start of one. Scripts are split into
 * handlers and block structure (if/repeat) when compiled; commands and
 * expressions are parsed from their tokens as they run, much as
 * HyperCard 1.x did. Messages travel the HyperCard path: part, card,
 * background, stack, then ZacCard itself.
 *
 * Everything is MacRoman, like the stacks. Nothing here can run a program,
 * touch a file or load an XCMD: the host decides what each command does.
 */

#include <map>
#include <memory>
#include <set>
#include <string>
#include <vector>

namespace zaccard::hypertalk {

struct Token {
	enum Kind { Word, Number, String, Op, Newline };
	Kind kind = Word;
	std::string text;
	std::string lower; /* ASCII-lowercased, for keyword matching */
	int line = 1;
};

std::vector<Token> tokenize(const std::string &script);

struct Stmt {
	enum Kind { Simple, If, Repeat };
	Kind kind = Simple;
	int line = 0;
	std::vector<Token> tokens; /* the command; the condition; the repeat form */
	std::vector<Stmt> body, elseBody;
};

struct Handler {
	bool function = false;
	std::string name; /* lowercase */
	std::vector<std::string> params;
	std::vector<Stmt> body;
	int line = 0;
};

struct Script {
	std::vector<Handler> handlers;
	std::string source; /* the text it was compiled from */
	std::string error; /* a structural error found while compiling */
	int errorLine = 0;
	const Handler *find(const std::string &name, bool function) const;
};

Script compile(const std::string &text);

/* A HyperCard object, as the host identifies it. */
struct ObjectRef {
	enum class Kind { None, Button, Field, Card, Background, Stack, Family };
	Kind kind = Kind::None;
	bool backgroundPart = false; /* a part on the background layer */
	int layerId = 0;             /* the card or background (holding the part) */
	int partId = 0;
	int cardId = 0;              /* background parts: whose card's contents */
	int stackWindow = 0;         /* another stack window, or 0 for this one */
	bool valid() const { return kind != Kind::None; }
	bool operator==(const ObjectRef &o) const {
		return kind == o.kind && backgroundPart == o.backgroundPart && layerId == o.layerId
			&& partId == o.partId && stackWindow == o.stackWindow;
	}
	std::string key() const;
};

/* "card field 2", "next card", "background id 3": an object as a script
 * names it, resolved by the host against the current card. */
struct ObjectSpec {
	enum class Type { Button, Field, Card, Background, Stack, Family };
	enum class Layer { Unspecified, Card, Background };
	enum class By { Number, Id, Name, This, Next, Prev, First, Last, Middle, Any };
	Type type = Type::Card;
	Layer layer = Layer::Unspecified;
	By by = By::This;
	std::string value;
	/* "field 1 of card 2 of background "Forms" of stack "Home"": the
	 * object that holds this one.  The handbook gives this form on
	 * page 400; the Home stack depends on it. */
	std::shared_ptr<ObjectSpec> owner;
};

/* One `visual effect` transition queued before a `go`. */
struct VisualEffect {
	std::string effect;
	std::string speed;
	std::string image;
	int durationMs = 0; /* explicit duration for Color Tools transitions */
};

/* Options for HyperTalk's `read from file` command. */
struct TextReadRequest {
	bool hasStart = false;
	long long start = 0; /* >= 0 from start, < 0 from end */
	bool hasCount = false;
	long long count = 0;
	bool hasUntil = false;
	std::string until; /* stop after first char in this set; empty = eof */
};

struct TextWriteRequest {
	bool hasOffset = false;
	bool atEnd = false;
	long long offset = 0; /* >= 0 from start, < 0 from end */
};

/* What the debugger asked for at a checkpoint or step pause. */
enum class DebugAction { Continue, Step, Trace, Stop };

class Host {
public:
	virtual ~Host() = default;
	/* The next object on the message path (part → card → background → stack). */
	virtual ObjectRef parent(const ObjectRef &object) = 0;
	/* Identity of the stack window hosting this interpreter; push/pop card
	 * uses it to find the pushed card's window again across stack windows. */
	virtual int hostWindowId() const { return 0; }
	virtual std::string script(const ObjectRef &object) = 0;
	virtual ObjectRef thisCard() = 0;
	virtual bool resolve(const ObjectSpec &spec, ObjectRef &out) = 0;
	/* Properties by HyperTalk name ("name", "short name", "id", "hilite", ...). */
	virtual bool property(const ObjectRef &object, const std::string &name, std::string &value) = 0;
	virtual bool setProperty(const ObjectRef &object, const std::string &name,
		const std::string &value, std::string &error) = 0;
	virtual std::string text(const ObjectRef &part) = 0;
	virtual void setText(const ObjectRef &part, const std::string &text) = 0;
	/* Styled-text properties of a chunk inside a field, such as
	 * "textStyle of line 2 of bg field "MenuList"".  Byte offsets [start, end). */
	virtual bool chunkProperty(const ObjectRef &field, int start, int end,
		const std::string &property, std::string &value) {
		(void)field; (void)start; (void)end; (void)property; (void)value;
		return false;
	}
	virtual bool setChunkProperty(const ObjectRef &field, int start, int end,
		const std::string &property, const std::string &value, std::string &error) {
		(void)field; (void)start; (void)end; (void)property; (void)value; (void)error;
		return false;
	}
	/* Go to a card; the host sends closeCard, openCard and the rest. */
	virtual bool goTo(const ObjectRef &card) = 0;
	virtual bool goBack() = 0;
	virtual bool goForth() { return false; }
	/* "the number of cards", "the number of bg fields", ... */
	virtual int count(ObjectSpec::Type type, ObjectSpec::Layer layer) = 0;
	/* "the number of cards in bg \"details\"" (a named or ID background). */
	virtual int countCardsInBackground(const ObjectRef &background) {
		(void)background;
		return 0;
	}
	/* selectedButton(family): the highlighted button in a card or
	 * background family, as an object descriptor, or empty. */
	virtual std::string selectedButton(int family, bool background) {
		(void)family; (void)background;
		return {};
	}
	/* the destination / destination(): the stack being moved to during
	 * closeCard, closeBackground, closeStack and suspendStack, else the
	 * current stack's Mac path. */
	virtual std::string destination() { return {}; }
	/* Returns the button clicked. */
	virtual std::string answer(const std::string &prompt, const std::vector<std::string> &buttons) = 0;
	virtual bool ask(const std::string &prompt, const std::string &initial, std::string &reply) = 0;
	/* ask password: the reply is typed hidden; ask password clear passes it
	 * through, otherwise the command hashes it with HyperCard's algorithm. */
	virtual bool askPassword(const std::string &prompt, const std::string &initial,
		std::string &reply) {
		return ask(prompt, initial, reply);
	}
	virtual void beep() = 0;
	virtual std::string messageBox() = 0;
	virtual void setMessageBox(const std::string &text) = 0;
	virtual void showMessageBox(bool show) = 0;
	virtual bool messageBoxVisible() { return false; }
	virtual void wait(int ticks) = 0;
	/* Search fields for text and go to the first card; `field` is a field
	 * name, or empty for every field. False when there is no match. */
	virtual bool findText(const std::string &text, const std::string &field, bool whole) {
		(void)text; (void)field; (void)whole;
		return false;
	}
	/* Sort cards by a field's text (or by card name when `field` is empty).
	 * `backgroundId` limits the sort to the cards of one background, as
	 * Home's reorder script does. */
	virtual void sortCards(const std::string &field, bool ascending, bool numeric = false,
		int backgroundId = 0) {
		(void)field; (void)ascending; (void)numeric; (void)backgroundId;
	}
	/* The HyperTalk `save` command. */
	virtual bool saveStack() { return false; }
	/* `mark card` and `unmark card`. */
	virtual void markCard(bool marked) { (void)marked; }
	/* The stack list and menu list that Home and many Apple stacks inspect:
	 * "the stacks" is one open stack per line, frontmost first; "the menus"
	 * is the menu titles. */
	virtual std::string openStacks() { return {}; }
	virtual std::string openWindows() { return {}; }
	virtual std::string menuNames() { return {}; }
	/* HyperCard's library stacks ("start using stack ...").  `stacksInUse`
	 * is the global property's return-separated list of full path names,
	 * in message-passing order.  `usedStacks` returns the stack objects in
	 * that same order so messages can reach their stack scripts. */
	virtual bool startUsingStack(const std::string &name, bool thisStack,
		std::string &error) {
		(void)name; (void)thisStack;
		error = "ZacCard can't start using stacks yet.";
		return false;
	}
	virtual bool stopUsingStack(const std::string &name, bool thisStack) {
		(void)name; (void)thisStack;
		return false;
	}
	virtual std::string stacksInUse() { return {}; }
	virtual std::vector<ObjectRef> usedStacks() { return {}; }
	virtual bool hasMenu(const std::string &name) { (void)name; return false; }
	virtual int menuItemCount(const std::string &name) { (void)name; return 0; }
	virtual bool hasMenuItem(const std::string &menu, const std::string &item) {
		(void)menu; (void)item;
		return false;
	}
	virtual std::string menuItems(const std::string &name) { (void)name; return {}; }
	virtual bool hasWindow(const std::string &name) { (void)name; return false; }
	/* "the script of stack "Home"" while another stack is in front. */
	virtual std::string stackScript(const std::string &name) { (void)name; return {}; }
	/* The field, line, text and chunk under the last mouse press:
	 * "clickLine" and friends. */
	virtual std::string clickField() { return {}; }
	virtual std::string clickLine() { return {}; }
	virtual std::string clickText() { return {}; }
	virtual std::string clickChunk() { return {}; }
	/* Stack Templates' palette XCMD, and the window commands it uses. */
	virtual void showTemplatePalette(const std::string &top, const std::string &bottom,
		int x, int y) { (void)top; (void)bottom; (void)x; (void)y; }
	virtual void showGeneralPalette(const std::string &center, int x, int y) {
		(void)center; (void)x; (void)y;
	}
	/* `palette "Super Grouper"` and `palette "Window Mgr."`. */
	virtual bool showPowerPalette(const std::string &name) { (void)name; return false; }
	/* `palette name, point`: built-in palettes or a PLTE/PICT resource. */
	virtual bool showPalette(const std::string &name, int x, int y, bool hasPoint) {
		(void)x; (void)y; (void)hasPoint;
		return showPowerPalette(name);
	}
	/* AddColor selector and its comma-separated arguments.  The return
	 * value becomes HyperCard's `the result`. */
	virtual std::string addColor(const std::string &selector,
		const std::vector<std::string> &args) {
		(void)selector; (void)args;
		return {};
	}
	/* An XCMD or XFCN the interpreter did not handle itself.  `function`
	 * distinguishes a value-returning XFCN from an XCMD.  Return true when
	 * the host handled the call; set `error` to fail the script, or leave it
	 * empty and put an XFCN's value in `value`.  The default refuses, so an
	 * unknown command keeps HyperCard's "Can't understand" error. */
	virtual bool external(const std::string &name, const std::vector<std::string> &args,
		bool function, std::string &value, std::string &error) {
		(void)name; (void)args; (void)function; (void)value; (void)error;
		return false;
	}
	/* Whether an external with this name exists, so the Message Box can
	 * tell an XCMD command from an expression.  The host answers from the
	 * current stack's resources and its built-in table. */
	virtual bool hasExternal(const std::string &name, bool function) {
		(void)name; (void)function;
		return false;
	}
	/* "loc of cd window": the card window's screen position. */
	virtual std::string windowLocation() { return "0,0"; }
	virtual bool windowVisible(const std::string &name) { (void)name; return false; }
	virtual void showWindow(const std::string &name) { (void)name; }
	virtual void hideWindow(const std::string &name) { (void)name; }
	virtual void closeWindow(const std::string &name) { (void)name; }
	/* XCMD windows: send a message to one, or read/write one of its
	 * HyperCard window properties (controllerVisible, closeOnFinish, ...). */
	virtual bool sendWindowMessage(const std::string &window, const std::string &message,
		std::string &value, std::string &error) {
		(void)window; (void)message; (void)value; (void)error;
		return false;
	}
	virtual bool windowProperty(const std::string &window, const std::string &property,
		std::string &value) {
		(void)window; (void)property; (void)value;
		return false;
	}
	virtual bool setWindowProperty(const std::string &window, const std::string &property,
		const std::string &value, std::string &error) {
		(void)window; (void)property; (void)value; (void)error;
		return false;
	}
	/* `ask file`: a save path, in the colon form stacks use. */
	virtual bool askFile(const std::string &prompt, const std::string &initial,
		std::string &path) {
		(void)prompt; (void)initial; (void)path;
		return false;
	}
	/* `create stack <path> with this background`. */
	virtual bool createStackFromBackground(const std::string &path, int backgroundId) {
		(void)path; (void)backgroundId;
		return false;
	}
	/* FontExists(), an XFCN in Apple's Home stack. */
	virtual bool fontExists(const std::string &name, const std::string &size) {
		(void)name; (void)size;
		return true;
	}
	/* "set the checkMark/enabled of menuItem ... of menu ...". */
	virtual void setMenuItem(const std::string &menu, const std::string &item,
		const std::string &property, const std::string &value) {
		(void)menu; (void)item; (void)property; (void)value;
	}
	virtual void deleteMenuItem(const std::string &menu, const std::string &item) {
		(void)menu; (void)item;
	}
	/* "the checkmark/menumsg/enabled/commandchar of menuItem ... of menu ...". */
	virtual bool menuItemProperty(const std::string &menu, const std::string &item,
		const std::string &property, std::string &value) {
		(void)menu; (void)item; (void)property; (void)value;
		return false;
	}
	/* `edit script of object`: open the object's script editor. */
	virtual void editScript(const ObjectRef &object) { (void)object; }
	/* `type text [with commandKey]`: insert at the insertion point or run
	 * the command-key shortcut. */
	virtual void typeText(const std::string &text, bool commandKey) {
		(void)text; (void)commandKey;
	}
	/* HyperCard's `flash n` screen inversion command. */
	virtual void flash(int times) { (void)times; }
	/* `keyDown`, `arrowKey`, `enterInField`, etc. default actions. */
	virtual void keyCommand(const std::string &command, const std::string &arg) {
		(void)command; (void)arg;
	}
	/* Script debugging / watcher callbacks. */
	virtual bool tracingMessages() const { return false; }
	virtual bool tracingVariables() const { return false; }
	virtual void traceMessage(const ObjectRef &target, const std::string &message,
		const std::vector<std::string> &args, bool function, bool handled) {
		(void)target; (void)message; (void)args; (void)function; (void)handled;
	}
	virtual void traceVariable(const std::string &name, const std::string &value, bool global) {
		(void)name; (void)value; (void)global;
	}
	/* A debug checkpoint or debugger step. The host pauses (usually in a
	 * nested event loop) and returns the next action. */
	virtual DebugAction debugBreak(const ObjectRef &object, const std::string &handler,
		int line, const std::string &script, const std::string &reason) {
		(void)object; (void)handler; (void)line; (void)script; (void)reason;
		return DebugAction::Continue;
	}
	/* Visual transitions to use on the next card change. */
	virtual void setVisualEffects(const std::vector<VisualEffect> &effects) {
		(void)effects;
	}
	/* HyperCard's painting properties (`pattern`, `brush`, `lineSize`, ...). */
	virtual bool paintProperty(const std::string &name, std::string &value) {
		(void)name; (void)value;
		return false;
	}
	virtual bool setPaintProperty(const std::string &name, const std::string &value) {
		(void)name; (void)value;
		return false;
	}
	virtual void resetPaintProperties() {}
	/* HyperCard printing.  beginPrinting starts a job (`report` chooses report
	 * printing; `templateName` empty uses the saved/active template or dialog);
	 * the return value is the HyperTalk `the result`. printCard receives card
	 * coordinates for an optional clipped rectangle. endPrinting sends the
	 * queued pages to the printer and returns `the result`. */
	virtual std::string beginPrinting(bool report, bool withDialog,
		const std::string &templateName) {
		(void)report; (void)withDialog; (void)templateName;
		return "ZacCard can't print yet.";
	}
	virtual std::string endPrinting() { return {}; }
	virtual void printCard(const ObjectRef &card, bool hasRect,
		int left, int top, int right, int bottom) {
		(void)card; (void)hasRect; (void)left; (void)top; (void)right; (void)bottom;
	}
	virtual void printAllCards() {}
	virtual void printMarkedCards() {}
	virtual void printNextCards(int count) { (void)count; }
	virtual void printPart(const ObjectRef &part) { (void)part; }
	virtual void printText(const std::string &text) { (void)text; }
	virtual std::string printFileWithApp(const std::string &file, const std::string &app) {
		(void)file; (void)app;
		return "Couldn't open that application.";
	}
	virtual std::string copyTemplate(const std::string &name, const std::string &stackName) {
		(void)name; (void)stackName;
		return "ZacCard can't copy report templates yet.";
	}
	virtual bool printProperty(const std::string &name, std::string &value) {
		if (name == "printmargins") value = "0,0,0,0";
		else if (name == "printtextalign") value = "left";
		else if (name == "printtextfont") value = "Geneva";
		else if (name == "printtextheight") value = "13";
		else if (name == "printtextsize") value = "10";
		else if (name == "printtextstyle") value = "plain";
		else return false;
		return true;
	}
	virtual bool setPrintProperty(const std::string &name, const std::string &value,
		std::string &error) {
		(void)name; (void)value;
		error = "ZacCard can't set that printing property yet.";
		return false;
	}
	virtual void resetPrintProperties() {}
	/* `dial number [with modem [commands]]`. */
	virtual void dial(const std::string &number, bool modem,
			const std::string &modemCommands) {
		(void)number; (void)modem; (void)modemCommands;
	}
	/* MacPaint picture import/export; returns the HyperTalk result. */
	virtual std::string exportPaint(const std::string &fileName) {
		(void)fileName;
		return "ZacCard can't export paint yet.";
	}
	virtual std::string importPaint(const std::string &fileName) {
		(void)fileName;
		return "ZacCard can't import paint yet.";
	}
	/* `answer file`: the path, when one was chosen. */
	virtual bool answerFile(const std::string &prompt, const std::string &filter,
		std::string &path) {
		(void)prompt; (void)filter; (void)path;
		return false;
	}
	virtual bool answerFolder(const std::string &prompt, std::string &path) {
		(void)prompt; (void)path;
		return false;
	}
	virtual bool answerProgram(const std::string &prompt, const std::string &processType,
		std::string &path) {
		(void)prompt; (void)processType; (void)path;
		return false;
	}
	/* `open file` / `read from file` / `close file`: a text file stream.
	 * `error` becomes the HyperTalk `the result` on failure. */
	virtual bool openTextFile(const std::string &name, std::string &error) {
		(void)name;
		error = "Can't open that file.";
		return false;
	}
	virtual bool readTextFile(const std::string &name, const TextReadRequest &request,
			std::string &data, std::string &error) {
		(void)name; (void)request;
		data.clear();
		error = "File not open.";
		return false;
	}
	virtual bool writeTextFile(const std::string &name, const std::string &text,
			const TextWriteRequest &request, std::string &error) {
		(void)name; (void)text; (void)request;
		error = "File not open.";
		return false;
	}
	virtual bool closeTextFile(const std::string &name, std::string &error) {
		(void)name;
		error = "File not open.";
		return false;
	}
	/* `open <document>`: open a stack, picture, or other file. Returns the
	 * HyperTalk result (empty on success). */
	virtual std::string openDocument(const std::string &name, const std::string &withApp,
		bool stackOnly) {
		(void)name; (void)withApp; (void)stackOnly;
		return "ZacCard can't open that.";
	}
	/* The pointer, in card coordinates, for the mouse functions. */
	virtual void mousePosition(int &h, int &v) { h = 0; v = 0; }
	virtual bool mouseDown() { return false; }
	/* Whether shiftKey, optionKey or commandKey is held down. */
	virtual bool modifierDown(const std::string &key) { (void)key; return false; }
	/* A running count of mouse clicks, for "the mouseClick". */
	virtual unsigned long mouseClickCount() const { return 0; }
	/* The location of the last click, for "the clickLoc". */
	virtual void clickPosition(int &h, int &v) { mousePosition(h, v); }
	/* A scripted "click at" on a field selects the word under the point. */
	virtual std::string selectWordAt(int h, int v, ObjectRef &part) {
		(void)h; (void)v; (void)part;
		return {};
	}
	/* A scripted "click at" on a button presses it. False when there is no
	 * button there, so the caller falls back to selectWordAt. */
	virtual bool clickAt(int h, int v) {
		(void)h; (void)v;
		return false;
	}
	/* Scripted `drag from x,y to x,y` with the current tool. */
	virtual void drag(int fromH, int fromV, int toH, int toV, bool shiftKey,
			bool optionKey, bool commandKey) {
		(void)fromH; (void)fromV; (void)toH; (void)toV;
		(void)shiftKey; (void)optionKey; (void)commandKey;
	}
	/* `put ... after menu` / `before menu`: add one item to an existing
	 * menu without replacing its other items. */
	virtual void putMenu(const std::string &name, const std::string &item, int mode,
		const std::string &message) {
		(void)name; (void)item; (void)mode; (void)message;
	}
	/* HyperCard's sound playback commands. The default stays silent. */
	virtual void playSound(const std::string &name) { (void)name; }
	virtual void stopSound() {}
	/* The Select command changed the text selection in a field. */
	virtual void selectionChanged(const ObjectRef &part, int lineFrom, int lineTo) {
		(void)part; (void)lineFrom; (void)lineTo;
	}
	/* Select text offsets in a field (empty part clears/commits the editor). */
	virtual void selectFieldRange(const ObjectRef &part, int start, int end) {
		(void)part; (void)start; (void)end;
	}
	/* Select a button or field as an object. */
	virtual void selectPart(const ObjectRef &part) { (void)part; }
	/* `select empty` leaves list-field and pop-up-button highlights intact. */
	virtual bool preserveSelectionOnEmpty(const ObjectRef &part) {
		(void)part;
		return false;
	}
	/* `select line N of popupButton`: set its selected menu line. */
	virtual bool selectPartLine(const ObjectRef &part, int lineFrom, int lineTo) {
		(void)part; (void)lineFrom; (void)lineTo;
		return false;
	}
	/* `delete button` / `delete field`: remove a part from the current card
	 * or background. Returns false with an error when it can't be removed. */
	virtual bool deletePart(const ObjectRef &part, std::string &error) {
		(void)part;
		error = "ZacCard can't delete parts yet.";
		return false;
	}
	/* The Picture command: display `file` in a window named after the
	 * file's short name. Returns an error message, or empty on success. */
	virtual std::string showPicture(const std::string &file, const std::string &source,
		const std::string &style, bool visible, int depth, bool floating) {
		(void)file; (void)source; (void)style; (void)visible; (void)depth; (void)floating;
		return {};
	}
	/* "the diskSpace", used by Apple's Help stack. */
	virtual long long freeDiskSpace() { return 1024LL * 1024 * 1024; }
	/* `choose browse tool` and its relatives. */
	virtual void chooseTool(const std::string &name) { (void)name; }
	virtual std::string currentToolName() const { return "Browse Tool"; }
	/* Let the window handle pending input during repeat loops, so
	 * "repeat until the mouse is up" can see the release. */
	virtual void pumpEvents() {}
	/* `go home` and `go help`. */
	virtual void showHome() {}
	virtual void showHelp() {}
	virtual void closeStack() {}
	/* `go stack "name"` to another stack file. */
	virtual bool openStack(const std::string &name) { (void)name; return false; }
	/* The Home stack's own menu: create menu "Home", then put the item
	 * and message lists into it. */
	virtual void createMenu(const std::string &name) { (void)name; }
	virtual void deleteMenu(const std::string &name) { (void)name; }
	virtual void setMenu(const std::string &name, const std::string &items,
		const std::string &messages) {
		(void)name; (void)items; (void)messages;
	}
	virtual void doMenu(const std::string &item) { (void)item; }
};

struct Result {
	bool ok = true;
	bool handled = false;   /* some handler took the message */
	std::string error;      /* HyperCard-style: "Can't understand "frob"." */
	std::string errorObject;
	int errorLine = 0;
	std::string value;      /* a function's return value; the message box's */
};

class Engine {
public:
	explicit Engine(Host &host);
	~Engine();

	/* Send a message to an object and up its path. A message nobody handles
	 * is not an error: HyperCard ignored unhandled mouseUps and openCards. */
	Result send(const ObjectRef &target, const std::string &message,
		const std::vector<std::string> &args = {});
	/* A line typed into the Message Box: a command, or an expression whose
	 * value goes back into the box. Runs in the context of the current card. */
	Result runMessageBox(const std::string &line);
	/* Send a raw HyperCard message string (e.g. an XCMD callback's
	 * "WinCommand G024") to the current card and up its message path. */
	Result sendTextMessage(const std::string &message);
	/* Compile a script without running it; empty when it parses. */
	std::string check(const std::string &script) const;
	/* Evaluate an expression with no handler around it (for tests). */
	Result evaluate(const std::string &expression);

	/* lockMessages: system messages (openCard and the rest) aren't sent.
	 * HyperCard's lockMessages property is application-wide, so it also
	 * covers a card in another open stack reached while locked. */
	static bool messagesLocked();
	static void setMessagesLocked(bool locked);
	/* The current handler's `it` variable while an external runs; XCMDs
	 * ask HyperCard to evaluate expressions such as "item 1 of It". */
	const std::string &externalIt() const { return m_externalIt; }
	/* Statements run per top-level message before it is stopped. */
	void setStepLimit(long steps) { m_stepLimit = steps; }
	/* Forget compiled scripts (after a script changed). */
	void clearCache() { m_scripts.clear(); }

	struct Impl;

private:
	Host &m_host;
	std::map<std::string, std::pair<std::string, std::shared_ptr<Script>>> m_scripts;
	std::string m_result;
	std::string m_itemDelimiter = ",";
	std::string m_externalIt;
	/* HyperCard's user settings, read by the Home stack's Preferences card
	 * (handbook pages 484-492).  They are per-stack in ZacCard. */
	int m_userLevel = 5;
	bool m_blindTyping = false;
	bool m_powerKeys = false;
	bool m_textArrows = false;
	std::string m_debugger = "ScriptEditor";
	std::string m_messageWatcher = "MessageWatcher";
	std::string m_variableWatcher = "VariableWatcher";
	int m_traceDelay = 0;
	/* The last Select command's field, line and text (handbook p. 752). */
	ObjectRef m_selectionPart;
	int m_selectionLine = 0;
	std::string m_selectionText;
	std::string m_selectionChunk;
	long m_steps = 0;
	long m_stepLimit = 2000000;
	int m_depth = 0;
	bool m_debugStepping = false;
	bool m_debugTrace = false;
	int m_debugStepDepth = 0;
	friend struct Impl;
};

/* HyperTalk's number format (0.######) and its idea of a number. */
std::string formatNumber(double value);
bool toNumber(const std::string &text, double &value);

/* Chunks, 1-based, as HyperTalk counts them. */
enum class ChunkType { Char, Word, Item, Line };
int chunkCount(const std::string &text, ChunkType type, char itemDelimiter = ',');
std::string chunkGet(const std::string &text, ChunkType type, int from, int to, char itemDelimiter = ',');
/* mode: 0 into, 1 after, 2 before. */
std::string chunkPut(const std::string &text, ChunkType type, int from, int to,
	const std::string &value, int mode, char itemDelimiter = ',');
/* Delete a chunk as HyperCard does: words/items/lines take one adjacent
 * delimiter with them ("delete word 1" of `stack "path"` leaves `"path"`,
 * and deleting a last item leaves no trailing delimiter). */
std::string chunkDelete(const std::string &text, ChunkType type, int from, int to,
	char itemDelimiter = ',');

} // namespace zaccard::hypertalk
