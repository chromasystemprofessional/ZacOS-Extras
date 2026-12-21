#pragma once

/*
 * A stack window: the card, HyperCard's menus, and the HyperTalk host the
 * stack's scripts talk to. Stacks open read-only: scripts can change text
 * and properties in memory, and nothing is ever written back.
 */

#include "cardrenderer.h"
#include "hypertalk.h"
#include "macfile.h"
#include "stack.h"
#include "xcmdclient.h"

#include <QColor>
#include <QMainWindow>
#include <QPointer>
#include <QTimer>
#include <map>
#include <memory>
#include <utility>
#include <vector>

class QAction;
class QEventLoop;
class QLabel;
class QListWidget;
class QMenu;
class CardView;
class AudioOutput;

/* A window created by HyperTalk's `picture` command. `rect` style windows
 * are drawn over the card; the others open a separate viewer window. */
struct ZacPictureWindow {
	int id = 0;
	std::string name;      /* MacRoman title, and the name scripts use */
	QString title;
	QString path;
	QImage image;
	std::string style;     /* lowercased: rect, zoom, plain, document... */
	std::string rect;      /* "left,top,right,bottom", local to the card */
	bool rectSet = false;
	bool visible = false;
	bool floating = false;
	bool dithering = false;
	int depth = 32;
	int scrollX = 0;
	int scrollY = 0;
	int scale = 0;
	bool zoomed = false;
	std::string error;
	QPointer<QWidget> widget; /* separate viewer for non-rect styles */
};

class ZacCardWindow : public QMainWindow, public zaccard::hypertalk::Host {
public:
	/* Open a stack in a new window; on failure tells the user and returns null.
	 * A library stack (`library`) opens hidden without taking the active slot
	 * and is registered as a start-using stack before its open messages run. */
	static ZacCardWindow *open(const QString &path, bool show = true, bool library = false,
		const QString &password = QString());
	/* A blank stack in a new window; asks for its size. */
	static ZacCardWindow *createBlank(int width = 512, int height = 342);
	static void newStackDialog(QWidget *parent);
	/* The Open Stack dialog. */
	static void openDialog(QWidget *parent);
	bool save();
	bool saveAs();
	/* Write to `path` without asking (Save As uses this); tests use it too. */
	bool saveTo(const QString &path);
	bool modified() const { return m_modified; }
	void touch();
	/* The stack window in front, for the Message Box and the tools. */
	static ZacCardWindow *active();
	static zaccard::Tool tool();
	static void setTool(zaccard::Tool tool);
	static bool scriptsEnabled;

	ZacCardWindow(const QString &path, std::unique_ptr<zaccard::Stack> stack, const zaccard::MacFile &info);
	~ZacCardWindow() override;

	zaccard::Stack &stack() { return *m_stack; }
	zaccard::CardRenderer &renderer() { return m_renderer; }
	zaccard::RenderState &renderState() { return m_state; }
	int currentCard() const { return m_current; }
	const zaccard::Card &card() const { return m_stack->cards[size_t(m_current)]; }
	zaccard::Card &card() { return m_stack->cards[size_t(m_current)]; }
	CardView *cardView() const { return m_view; }
	const zaccard::Background &background() const { return *m_stack->background(card().backgroundId); }
	QString stackName() const;
	/* The stack's name without the .stack/.stak suffix, as HyperCard's
	 * "short name" has it (and as "go to stack" names a stack). */
	QString shortStackName() const;

	/* Go to a card by index, sending closeCard/openCard and the rest. */
	void goToCard(int index, bool remember = true, bool closePrevious = true);
	/* Send a message through the scripts, reporting any script error. */
	zaccard::hypertalk::Result sendMessage(const zaccard::hypertalk::ObjectRef &target,
		const std::string &message, const std::vector<std::string> &args = {}, bool system = false);
	zaccard::hypertalk::Result runMessageBox(const std::string &line);
	zaccard::hypertalk::ObjectRef partRef(const zaccard::Part &part, bool background) const;
	void refresh();
	/* The field under the last Browse-tool press, for clickLine et al. */
	void setClickLocation(const zaccard::hypertalk::ObjectRef &part, QPoint at);
	void setClickPoint(QPoint at);
	const std::vector<std::unique_ptr<ZacPictureWindow>> &pictureWindows() const {
		return m_pictureWindows;
	}
	QString resolveMacFile(const QString &name) const;
	/* Super Grouper: pick parts on this card and act on the group. */
	bool groupSelecting() const { return m_groupSelecting; }
	void toggleGroupPart(const zaccard::hypertalk::ObjectRef &part);
	std::vector<QRect> groupOutlines();
	/* AddColor: the worker in Color Tools catches card clicks. */
	bool addColorActive() const { return m_addColorActive; }
	void addColorClick(QPoint at);
	void addColorPress(QPoint at);
	void addColorDragMove(QPoint at);
	void addColorDragRelease(QPoint at);
	void addColorDoubleClick(QPoint at);
	QRect addColorSelectionRect();
	void finishGroupSelection();
	void showInfo(bool background, int partId);
	void showCardInfo();
	void showBackgroundInfo();
	void showStackInfo();
	void showPartInfo(bool background, zaccard::Layer &layer, zaccard::Card &context,
		int partId);
	void showCardInfoFor(int index);
	void showBackgroundInfoFor(int backgroundId);
	void newCard();
	void deleteCard();
	void newBackground();
	void newPart(bool button);
	void movePart(bool closer);
	void copyPart(bool cut);
	void pastePart();
	/* Pixels were copied: the next Paste is the pixel clipboard. */
	void forgetPartClipboard();
	void clearPart();
	void copyCard(bool cut);
	void pasteCard();
	void compactStack();
	void protectStack();
	void deleteStack();
	void printCards(bool all);
	/* One snapshot of the stack before an authoring change. Painting and
	 * part edits keep the last twenty. */
	void beginUndo(const QString &label);
	void undo();
	void redo();
	void updateUndoActions();

	/* hypertalk::Host */
	zaccard::hypertalk::ObjectRef parent(const zaccard::hypertalk::ObjectRef &object) override;
	int hostWindowId() const override { return m_windowId; }
	std::string script(const zaccard::hypertalk::ObjectRef &object) override;
	zaccard::hypertalk::ObjectRef thisCard() override;
	bool resolve(const zaccard::hypertalk::ObjectSpec &spec, zaccard::hypertalk::ObjectRef &out) override;
	bool property(const zaccard::hypertalk::ObjectRef &object, const std::string &name, std::string &value) override;
	bool setProperty(const zaccard::hypertalk::ObjectRef &object, const std::string &name,
		const std::string &value, std::string &error) override;
	std::string text(const zaccard::hypertalk::ObjectRef &part) override;
	void setText(const zaccard::hypertalk::ObjectRef &part, const std::string &text) override;
	bool chunkProperty(const zaccard::hypertalk::ObjectRef &field, int start, int end,
		const std::string &property, std::string &value) override;
	bool setChunkProperty(const zaccard::hypertalk::ObjectRef &field, int start, int end,
		const std::string &property, const std::string &value, std::string &error) override;
	bool goTo(const zaccard::hypertalk::ObjectRef &card) override;
	bool goBack() override;
	bool goForth() override;
	int count(zaccard::hypertalk::ObjectSpec::Type type, zaccard::hypertalk::ObjectSpec::Layer layer) override;
	int countCardsInBackground(const zaccard::hypertalk::ObjectRef &background) override;
	std::string selectedButton(int family, bool isBackground) override;
	std::string destination() override;
	std::string answer(const std::string &prompt, const std::vector<std::string> &buttons) override;
	bool ask(const std::string &prompt, const std::string &initial, std::string &reply) override;
	void beep() override;
	std::string messageBox() override;
	void setMessageBox(const std::string &text) override;
	void showMessageBox(bool show) override;
	bool messageBoxVisible() override;
	void wait(int ticks) override;
	bool findText(const std::string &text, const std::string &field, bool whole) override;
	void sortCards(const std::string &field, bool ascending, bool numeric = false,
		int backgroundId = 0) override;
	bool saveStack() override;
	void markCard(bool marked) override;
	std::string openStacks() override;
	std::string openWindows() override;
	bool startUsingStack(const std::string &name, bool thisStack, std::string &error) override;
	bool stopUsingStack(const std::string &name, bool thisStack) override;
	std::string stacksInUse() override;
	std::vector<zaccard::hypertalk::ObjectRef> usedStacks() override;
	std::string menuNames() override;
	bool hasMenu(const std::string &name) override;
	int menuItemCount(const std::string &name) override;
	bool hasMenuItem(const std::string &menu, const std::string &item) override;
	std::string menuItems(const std::string &name) override;
	std::string resolveWindowName(const std::string &name);
	bool hasWindow(const std::string &name) override;
	std::string stackScript(const std::string &name) override;
	std::string clickField() override;
	std::string clickLine() override;
	std::string clickText() override;
	std::string clickChunk() override;
	void showTemplatePalette(const std::string &top, const std::string &bottom,
		int x, int y) override;
	void showGeneralPalette(const std::string &center, int x, int y) override;
	bool showPowerPalette(const std::string &name) override;
	bool showPalette(const std::string &name, int x, int y, bool hasPoint) override;
	std::string addColor(const std::string &selector,
		const std::vector<std::string> &args) override;
	bool hasExternal(const std::string &name, bool function) override;
	bool sendWindowMessage(const std::string &window, const std::string &message,
		std::string &value, std::string &error) override;
	/* Native Qt printing for an XCMD window's content pixmap. */
	bool printXcmdWindow(const std::string &window, std::string &error);
	bool windowProperty(const std::string &window, const std::string &property,
		std::string &value) override;
	bool setWindowProperty(const std::string &window, const std::string &property,
		const std::string &value, std::string &error) override;
	bool external(const std::string &name, const std::vector<std::string> &args,
		bool function, std::string &value, std::string &error) override;
	/* Queue a classic Mac EventRecord event for the persistent XCMD helper. */
	void postXcmdEvent(int16_t what, uint32_t message, int16_t h, int16_t v, uint16_t modifiers);
	/* Route a mouse/key event to an XCMD-owned window (or hit-test one when
	 * `title` is empty).  Returns true when a window captured the event, and
	 * dispatches any WinCommand-style messages the XCMD sent back. */
	bool forwardXcmdWindowEvent(const std::string &title, int16_t what, uint32_t message,
		uint32_t when, int16_t h, int16_t v, uint16_t modifiers, std::string &hitTitle);
	/* True while an external call is running and pumping Qt input into it. */
	bool xcmdBusy() const { return m_xcmdBusy; }
	/* CardView counts each left-button press for `the mouseClick`. */
	void noteMouseClick() { m_mouseClickCount++; }
	std::string windowLocation() override;
	bool windowVisible(const std::string &name) override;
	void showWindow(const std::string &name) override;
	void hideWindow(const std::string &name) override;
	void closeWindow(const std::string &name) override;
	bool askFile(const std::string &prompt, const std::string &initial,
		std::string &path) override;
	bool createStackFromBackground(const std::string &path, int backgroundId) override;
	bool fontExists(const std::string &name, const std::string &size) override;
	void setMenuItem(const std::string &menu, const std::string &item,
		const std::string &property, const std::string &value) override;
	void deleteMenuItem(const std::string &menu, const std::string &item) override;
	bool menuItemProperty(const std::string &menu, const std::string &item,
		const std::string &property, std::string &value) override;
	bool answerFile(const std::string &prompt, const std::string &filter,
		std::string &path) override;
	bool answerFolder(const std::string &prompt, std::string &path) override;
	bool answerProgram(const std::string &prompt, const std::string &processType,
		std::string &path) override;
	bool askPassword(const std::string &prompt, const std::string &initial,
		std::string &reply) override;
	bool openTextFile(const std::string &name, std::string &error) override;
	bool readTextFile(const std::string &name, const zaccard::hypertalk::TextReadRequest &request,
		std::string &data, std::string &error) override;
	bool writeTextFile(const std::string &name, const std::string &text,
		const zaccard::hypertalk::TextWriteRequest &request, std::string &error) override;
	bool closeTextFile(const std::string &name, std::string &error) override;
	void editScript(const zaccard::hypertalk::ObjectRef &object) override;
	void typeText(const std::string &text, bool commandKey) override;
	void flash(int times) override;
	void keyCommand(const std::string &command, const std::string &arg) override;
	bool tracingMessages() const override { return m_messageWatcher != nullptr; }
	bool tracingVariables() const override { return true; }
	void traceMessage(const zaccard::hypertalk::ObjectRef &target,
		const std::string &message, const std::vector<std::string> &args,
		bool function, bool handled) override;
	void traceVariable(const std::string &name, const std::string &value, bool global) override;
	zaccard::hypertalk::DebugAction debugBreak(const zaccard::hypertalk::ObjectRef &object,
		const std::string &handler, int line, const std::string &script,
		const std::string &reason) override;
	std::string beginPrinting(bool report, bool withDialog,
		const std::string &templateName) override;
	std::string endPrinting() override;
	void printCard(const zaccard::hypertalk::ObjectRef &card, bool hasRect,
		int left, int top, int right, int bottom) override;
	void printAllCards() override;
	void printMarkedCards() override;
	void printNextCards(int count) override;
	void printPart(const zaccard::hypertalk::ObjectRef &part) override;
	void printText(const std::string &text) override;
	std::string printFileWithApp(const std::string &file, const std::string &app) override;
	std::string copyTemplate(const std::string &name, const std::string &stackName) override;
	bool printProperty(const std::string &name, std::string &value) override;
	bool setPrintProperty(const std::string &name, const std::string &value,
		std::string &error) override;
	void resetPrintProperties() override;
	void setVisualEffects(const std::vector<zaccard::hypertalk::VisualEffect> &effects) override;
	bool paintProperty(const std::string &name, std::string &value) override;
	bool setPaintProperty(const std::string &name, const std::string &value) override;
	void resetPaintProperties() override;
	void dial(const std::string &number, bool modem,
		const std::string &modemCommands) override;
	std::string exportPaint(const std::string &fileName) override;
	std::string importPaint(const std::string &fileName) override;
	std::string openDocument(const std::string &name, const std::string &withApp,
		bool stackOnly) override;
	void mousePosition(int &h, int &v) override;
	bool modifierDown(const std::string &key) override;
	void clickPosition(int &h, int &v) override;
	bool clickAt(int h, int v) override;
	void drag(int fromH, int fromV, int toH, int toV, bool shiftKey,
		bool optionKey, bool commandKey) override;
	std::string selectWordAt(int h, int v, zaccard::hypertalk::ObjectRef &part) override;
	void selectionChanged(const zaccard::hypertalk::ObjectRef &part, int lineFrom,
		int lineTo) override;
	void selectFieldRange(const zaccard::hypertalk::ObjectRef &part, int start, int end) override;
	void selectPart(const zaccard::hypertalk::ObjectRef &part) override;
	bool preserveSelectionOnEmpty(const zaccard::hypertalk::ObjectRef &part) override;
	bool selectPartLine(const zaccard::hypertalk::ObjectRef &part, int lineFrom, int lineTo) override;
	bool deletePart(const zaccard::hypertalk::ObjectRef &part, std::string &error) override;
	void playSound(const std::string &name) override;
	void stopSound() override;
	bool mouseDown() override;
	unsigned long mouseClickCount() const override { return m_mouseClickCount; }
	std::string showPicture(const std::string &file, const std::string &source,
		const std::string &style, bool visible, int depth, bool floating) override;
	long long freeDiskSpace() override;
	void chooseTool(const std::string &name) override;
	std::string currentToolName() const override;
	void pumpEvents() override;
	void showHome() override;
	void showHelp() override;
	void closeStack() override;
	bool openStack(const std::string &name) override;
	void createMenu(const std::string &name) override;
	void deleteMenu(const std::string &name) override;
	void setMenu(const std::string &name, const std::string &items,
		const std::string &messages) override;
	void putMenu(const std::string &name, const std::string &item, int mode,
		const std::string &message) override;
	void doMenu(const std::string &item) override;

protected:
	void closeEvent(QCloseEvent *event) override;
	void changeEvent(QEvent *event) override;

private:
	bool ensureXcmd(std::string &error);
	bool refreshXcmdSurface();
	void buildMenus();
	void updateMenus();
	void updateTitle();
	void triggerMenuShortcut(const std::string &key);
	void scheduleAutoSave();
	void autoSave();
	bool resolveIn(const zaccard::hypertalk::ObjectSpec &spec,
		const zaccard::hypertalk::ObjectRef *owner, zaccard::hypertalk::ObjectRef &out);
	std::string selectedButtonIn(const zaccard::Card &context, const zaccard::Layer &layer,
		int family, bool isBackground) const;
	zaccard::Part *findPart(const zaccard::hypertalk::ObjectRef &ref, zaccard::Layer **layer = nullptr);
	/* The card whose background-field contents an object reference means. */
	const zaccard::Card &cardForRef(const zaccard::hypertalk::ObjectRef &ref) const;
	zaccard::Card &cardForRef(const zaccard::hypertalk::ObjectRef &ref);
	void reportError(const zaccard::hypertalk::Result &result, bool quiet = false);
	/* A stack file named `name` in this stack's folder or a search folder. */
	QString findStackFile(const QString &name) const;
	/* A text file for `open file`/`read from file`/`close file`. */
	QString resolveTextFile(const QString &name, bool create) const;
	/* Picture-command windows: lookup by script name (the oldest match),
	 * creation, updating and removal. */
	ZacPictureWindow *findPictureWindow(const std::string &name);
	const ZacPictureWindow *findPictureWindow(const std::string &name) const;
	ZacPictureWindow *newPictureWindow(const std::string &name);
	void syncPictureWindow(ZacPictureWindow &pw);
	void closePictureViewer(ZacPictureWindow &pw, bool notify);
	void removePictureWindow(int id);
	void closeAllPictureWindows();
	void armMenuItem(QAction *action, const std::string &message);

	QString m_path;
	std::string m_destination; /* stack being left for during close messages */
	int m_windowId = 0;
	struct OpenTextFile {
		qint64 readPosition = 0;
		qint64 writePosition = 0;
		bool written = false;
		bool readOnly = false;
	};
	std::map<QString, OpenTextFile> m_textFiles;
	bool m_modified = false;
	std::unique_ptr<zaccard::XcmdClient> m_xcmd;
	std::unique_ptr<AudioOutput> m_audio;
	bool m_xcmdBusy = false;
	unsigned long m_mouseClickCount = 0;
	std::vector<std::unique_ptr<ZacPictureWindow>> m_pictureWindows;
	int m_nextPictureId = 1;
	bool m_closing = false;
	bool m_colorDirty = false;
	bool m_autoLibrary = false; /* opened hidden by start using stack */
	QTimer m_autoSave;
	QTimer m_xcmdTimer;
	std::unique_ptr<zaccard::Stack> m_stack;
	zaccard::MacFile m_info;
	zaccard::CardRenderer m_renderer;
	zaccard::hypertalk::Engine m_engine;
	zaccard::RenderState m_state;
	int m_current = 0;
	std::vector<int> m_history; /* card IDs, for Back */
	std::vector<int> m_forward; /* card IDs, for Forth */
	CardView *m_view = nullptr;
	QMenu *m_stackMenu = nullptr; /* the Home stack's own menu, when it makes one */
	QAction *m_prev = nullptr, *m_next = nullptr, *m_first = nullptr, *m_last = nullptr;
	QAction *m_back = nullptr;
	QAction *m_undoAction = nullptr, *m_redoAction = nullptr;
	std::vector<std::pair<QString, zaccard::Stack>> m_undo, m_redo;
	bool m_restoring = false;
	zaccard::hypertalk::ObjectRef m_clickPart;
	QPoint m_clickAt;
	QWidget *m_templatePalette = nullptr;
	QWidget *m_generalPalette = nullptr;
	QWidget *m_superGrouper = nullptr;
	QWidget *m_windowManager = nullptr;
	QWidget *m_addColorPalette = nullptr;
	QWidget *m_patternsPalette = nullptr;
public:
	struct CustomPaletteButton {
		QRect rect;
		std::string message;
	};
private:
	struct CustomPalette {
		std::string name;
		int windowId = 0;
		int type = 0;
		int hiliteMode = 0;
		int pictId = 0;
		QImage image;
		std::vector<CustomPaletteButton> buttons;
		int hilitedButton = 0;
		QPoint lastLoc = QPoint(10, 20);
		QPointer<QWidget> widget;
	};
	std::map<std::string, CustomPalette> m_customPalettes;
	CustomPalette *findCustomPalette(const std::string &name);
	bool showCustomPalette(const std::string &name, int x, int y, bool hasPoint);
	void createCustomPaletteWidget(CustomPalette &palette);
	void closeCustomPalette(const std::string &key);
	bool customPaletteProperty(const std::string &name, const std::string &prop,
		std::string &value);
	bool setCustomPaletteProperty(const std::string &name, const std::string &prop,
		const std::string &value, std::string &error);
	void ensurePatternsPalette();
	void updatePatternsPalette();
	void editPattern(int pattern);
	struct MessageTraceEntry {
		std::string text;
		bool idle = false;
		bool handled = true;
	};
	QWidget *m_messageWatcher = nullptr;
	QListWidget *m_messageList = nullptr;
	QWidget *m_variableWatcher = nullptr;
	QListWidget *m_variableList = nullptr;
	std::vector<MessageTraceEntry> m_messageTrace;
	std::map<std::string, std::string> m_watchedVariables;
	bool m_watcherHideIdle = false;
	bool m_watcherHideUnused = false;
	int m_watcherHBarLoc = 0, m_watcherVBarLoc = 0;
	std::string m_messageWatcherRect, m_variableWatcherRect;
	void ensureMessageWatcher();
	void ensureVariableWatcher();
	void rebuildMessageWatcher();
	void rebuildVariableWatcher();
	bool watcherWindowProperty(const std::string &name, const std::string &prop,
		std::string &value);
	bool setWatcherWindowProperty(const std::string &name, const std::string &prop,
		const std::string &value, std::string &error);
	QPointer<QWidget> m_debugger;
	QListWidget *m_debuggerList = nullptr;
	QLabel *m_debuggerStatus = nullptr;
	QEventLoop *m_debuggerLoop = nullptr;
	zaccard::hypertalk::DebugAction m_debuggerAction =
		zaccard::hypertalk::DebugAction::Continue;
	bool m_debuggerPaused = false;
	void ensureDebugger();
	void finishDebugBreak(zaccard::hypertalk::DebugAction action);
	bool m_addColorActive = false;
	int m_addColorMode = 1;
	QLabel *m_groupStatus = nullptr;
	QListWidget *m_windowList = nullptr;
	std::vector<zaccard::hypertalk::ObjectRef> m_group;
	bool m_groupSelecting = false;
	/* Character range of the current field selection, by (background, part ID). */
	std::map<std::pair<bool, int>, std::pair<int, int>> m_fieldSelection;

	void showSuperGrouper();
	void showWindowManager();
	void showAddColorPalette();
	void updateAddColorPalette();
	void installColorTools(bool install);
	zaccard::hypertalk::ObjectRef m_addColorTarget;
	struct AddColorObjectSelection {
		bool active = false;
		bool background = false;
		int layerId = 0;
		int index = -1;
	} m_addColorObject;
	QColor m_addColorCurrent = QColor(0, 0, 0);
	QLabel *m_addColorHint = nullptr;
	QLabel *m_addColorStatus = nullptr;
	std::vector<zaccard::ColorObject> *addColorObjects(bool background, int layerId);
	zaccard::ColorObject *selectedAddColorObject();
	void clearAddColorSelection();
	void applyAddColorPaletteColor(const QColor &color);
	void newAddColorRectangle();
	void placeAddColorPictureDialog();
	bool placeAddColorPicture(const std::string &name, bool file);
	void deleteAddColorSelection();
	void moveAddColorSelection(const std::string &selector);
	void editAddColorSelectionInfo();
	void openPictEditor();
	struct AddColorDragState {
		enum class Mode { None, Move, Left, Right, Top, Bottom, TopLeft, TopRight, BottomLeft, BottomRight };
		bool active = false;
		Mode mode = Mode::None;
		QPoint start;
		QRect originalRect;
		bool undoStarted = false;
		bool isPart = false;
		bool background = false;
		bool partBackground = false;
		int layerId = 0;
		int index = -1;
		int partId = 0;
	} m_addColorDrag;
	std::map<int, std::vector<zaccard::ColorObject>> m_colorCardPreviews;
	std::map<int, std::vector<zaccard::ColorObject>> m_colorBackgroundPreviews;
	int m_addColorDepth = 8;
	bool m_addColorEnabled = true;
	void syncColorState();
	QImage resolveColorPicture(const zaccard::ColorObject &object, bool *isResource = nullptr) const;
	struct PrintStyleState {
		std::string margins = "0,0,0,0";
		std::string textAlign = "left";
		std::string textFont = "Geneva";
		int textSize = 10;
		int textHeight = 13;
		uint8_t textStyle = 0;
	};
	struct PrintJobEntry {
		enum class Kind { Card, Part, Text } kind = Kind::Text;
		int cardIndex = -1;
		bool hasRect = false;
		int left = 0, top = 0, right = 0, bottom = 0;
		std::string text;
		int fontId = 0;
		std::string fontName;
		int textSize = 10;
		int textHeight = 13;
		uint8_t textStyle = 0;
		int align = 0; /* 0 left, 1 center, 2 right */
	};
	struct PrintJob {
		bool active = false;
		bool report = false;
		bool withDialog = false;
		std::string templateName;
		std::vector<PrintJobEntry> entries;
	};
	PrintStyleState m_printStyle;
	PrintJob m_printJob;
	std::string m_lastReportTemplate;
	void appendPrintEntry(PrintJobEntry entry);
	std::vector<QImage> buildPrintPages();
	void updateGroupPalette();
	void refreshWindowList();
	ZacCardWindow *selectedWindow();
	void groupMove();
	void groupAlign();
	void groupSpace();
	void groupDuplicate();
	void groupDelete();
	std::unique_ptr<zaccard::Part> m_clipboard;
	std::string m_clipboardText;
	std::unique_ptr<zaccard::Card> m_cardClipboard;
	int m_errorsShown = 0;
	Qt::KeyboardModifiers m_syntheticModifiers = Qt::NoModifier;
	std::vector<zaccard::hypertalk::VisualEffect> m_visualEffects;
};
