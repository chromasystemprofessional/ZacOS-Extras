#include "zaccardwindow.h"

#include "alert.h"
#include "audiooutput.h"
#include "cardview.h"
#include "palettes.h"
#include "pictimage.h"
#include "snd.h"
#include "xcmd.h"

#include <QApplication>
#include <QBuffer>
#include <QCheckBox>
#include <QClipboard>
#include <QColorDialog>
#include <QCloseEvent>
#include <QCursor>
#include <QDebug>
#include <QFontDatabase>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDir>
#include <QDirIterator>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QGridLayout>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QInputDialog>
#include <QLabel>
#include <QLayout>
#include <QLineEdit>
#include <QListWidget>
#include <QMenuBar>
#include <QMouseEvent>
#include <QPainter>
#include <QPlainTextEdit>
#include <QPrintDialog>
#include <QScrollArea>
#include <QScrollBar>
#include <QPrinter>
#include <QPushButton>
#include <QSaveFile>
#include <QScreen>
#include <QSpinBox>
#include <QStandardPaths>
#include <QStorageInfo>
#include <QTextLayout>
#include <QTextOption>
#include <QVBoxLayout>
#include <thread>
#include <chrono>
#include <QDate>
#include <QTime>
#include <QWindow>
#include <algorithm>
#include <cctype>
#include <cerrno>
#ifdef Q_OS_LINUX
#include <sys/xattr.h>
#endif
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <random>

#include "stackwriter.h"

using namespace zaccard;
using namespace zaccard::hypertalk;

namespace {

std::vector<ZacCardWindow *> s_windows;
std::vector<ZacCardWindow *> s_inUse; /* start-using libraries, receive order */
QPointer<ZacCardWindow> s_active;
Tool s_tool = Tool::Browse;
bool s_homeStarted = false; /* HyperCard's startUp goes to Home once */

std::string lowerAscii(std::string s) {
	for (char &c : s) c = char(std::tolower(uint8_t(c)));
	return s;
}

std::string trimmedAscii(std::string s) {
	while (!s.empty() && std::isspace(uint8_t(s.front()))) s.erase(s.begin());
	while (!s.empty() && std::isspace(uint8_t(s.back()))) s.pop_back();
	return s;
}

/* "start using" takes a stack name, path, or an expression such as
 * "stack \"Name\"" / the long name of this stack. */
std::string stackReferenceName(std::string value) {
	value = trimmedAscii(std::move(value));
	if (value.size() > 6 && lowerAscii(value.substr(0, 6)) == "stack ") {
		value = trimmedAscii(value.substr(6));
	}
	if (value.size() >= 2 && ((value.front() == '"' && value.back() == '"')
			|| (value.front() == '\'' && value.back() == '\''))) {
		value = value.substr(1, value.size() - 2);
	}
	return trimmedAscii(std::move(value));
}

bool containsText(const Bytes &data, const char *needle) {
	const size_t length = std::strlen(needle);
	if (length == 0) return true;
	if (data.size() < length) return false;
	for (size_t i = 0; i + length <= data.size(); i++) {
		if (std::memcmp(data.data() + i, needle, length) == 0) return true;
	}
	return false;
}

/* HyperCard script paths use HFS colons; Unix paths use slashes. */
std::string macPath(const QString &path) {
	return fromQString(QString(path).replace('/', ':'));
}

std::string quote(const std::string &s) {
	return "\"" + s + "\"";
}

/* Where "go to stack" and Go > Home look for a stack by name: the open
 * stack's own folder first, then a caller's search path, then the usual
 * Classic/HyperCard places. */
QStringList stackSearchDirs(const QString &currentPath) {
	QStringList dirs;
	if (!currentPath.isEmpty()) {
		dirs << QFileInfo(currentPath).absolutePath();
	}
	const QString env = QString::fromLocal8Bit(qgetenv("ZACCARD_STACK_PATH"));
	for (const QString &dir : env.split(':', Qt::SkipEmptyParts)) {
		dirs << dir;
	}
	dirs << QDir::homePath() + "/.local/share/zacos9/hypercard2/stacks"
		<< QDir::homePath() + "/Classic"
		<< QDir::homePath() + "/Classic/Stacks"
		<< QDir::homePath() + "/Classic/HyperCard Stacks"
		<< QDir::homePath() + "/Documents";
	dirs.removeDuplicates();
	return dirs;
}

bool parseBool(const std::string &v, bool &out) {
	const std::string l = lowerAscii(v);
	if (l == "true") { out = true; return true; }
	if (l == "false") { out = false; return true; }
	return false;
}

std::string rectString(const Rect &r) {
	return std::to_string(r.left) + "," + std::to_string(r.top) + "," + std::to_string(r.right) + ","
		+ std::to_string(r.bottom);
}

bool parseInts(const std::string &v, std::vector<int> &out) {
	out.clear();
	size_t start = 0;
	for (size_t i = 0; i <= v.size(); i++) {
		if (i == v.size() || v[i] == ',') {
			double n;
			if (!toNumber(v.substr(start, i - start), n)) return false;
			out.push_back(int(n));
			start = i + 1;
		}
	}
	return true;
}

QStringList menuMessageList(const std::string &messages) {
	QString text = toQString(messages);
	if (text.contains('\r') || text.contains('\n')) {
		text.replace("\r\n", "\n");
		text.replace('\r', '\n');
		return text.split('\n', Qt::KeepEmptyParts);
	}
	return text.split(',', Qt::KeepEmptyParts);
}

/* HyperCard's "put items into menu" takes one item per line, while compact
 * forms use commas; match whichever the script supplied. */
QStringList menuItemList(const std::string &items) {
	QString text = toQString(items);
	if (text.contains('\r') || text.contains('\n')) {
		text.replace("\r\n", "\n");
		text.replace('\r', '\n');
		return text.split('\n', Qt::KeepEmptyParts);
	}
	return text.split(',', Qt::KeepEmptyParts);
}

/* HyperTalk window rectangles are left,top,right,bottom. */
bool parsePictureRect(const std::string &text, QRect &out) {
	std::vector<int> v;
	if (!parseInts(text, v) || v.size() < 4) return false;
	const QRect r(v[0], v[1], v[2] - v[0], v[3] - v[1]);
	out = r.normalized();
	return out.width() > 0 && out.height() > 0;
}

const char *const kAlign[] = { "left", "center", "right" };

std::string styleString(uint8_t bits) {
	static const char *names[] = { "bold", "italic", "underline", "outline", "shadow", "condense", "extend", "group" };
	std::string s;
	for (int i = 0; i < 8; i++) {
		if (bits & (1 << i)) s += (s.empty() ? "" : ",") + std::string(names[i]);
	}
	return s.empty() ? "plain" : s;
}

uint8_t parseStyleBits(const std::string &value) {
	const std::string l = lowerAscii(value);
	if (l.empty() || l == "plain") return 0;
	uint8_t bits = 0;
	if (l.find("bold") != std::string::npos) bits |= StyleBold;
	if (l.find("italic") != std::string::npos) bits |= StyleItalic;
	if (l.find("underline") != std::string::npos) bits |= StyleUnderline;
	if (l.find("outline") != std::string::npos) bits |= StyleOutline;
	if (l.find("shadow") != std::string::npos) bits |= StyleShadow;
	if (l.find("condense") != std::string::npos) bits |= StyleCondense;
	if (l.find("extend") != std::string::npos) bits |= StyleExtend;
	return bits;
}

/* Print pages are laid out at 72 dpi in points (US Letter). */
constexpr int kPrintPageWidth = 612, kPrintPageHeight = 792;

QRect printAreaForMargins(const std::string &margins) {
	std::vector<int> v;
	if (parseInts(margins, v) && v.size() == 4) {
		const int w = std::max(1, kPrintPageWidth - v[0] - v[2]);
		const int h = std::max(1, kPrintPageHeight - v[1] - v[3]);
		return QRect(std::max(0, v[0]), std::max(0, v[1]), w, h);
	}
	return QRect(0, 0, kPrintPageWidth, kPrintPageHeight);
}

void drawPrintText(QPainter &p, const QRect &area, const std::string &text,
		const QFont &font, int lineHeight, int align) {
	if (area.width() <= 0 || area.height() <= 0 || text.empty()) return;
	QString s = toQString(text);
	s.replace('\r', '\n');
	QTextLayout layout(s, font);
	QTextOption option;
	option.setWrapMode(QTextOption::WrapAtWordBoundaryOrAnywhere);
	option.setAlignment(align == 1 ? Qt::AlignHCenter : align == 2 ? Qt::AlignRight : Qt::AlignLeft);
	layout.setTextOption(option);
	layout.beginLayout();
	const int step = std::max(1, lineHeight);
	qreal y = area.top();
	while (true) {
		QTextLine line = layout.createLine();
		if (!line.isValid()) break;
		line.setLineWidth(area.width());
		line.setPosition(QPointF(area.left(), y));
		y += step;
		if (y > area.bottom() + step) break;
	}
	layout.endLayout();
	layout.draw(&p, QPointF(0, 0));
}

void erasePart(Stack &stack, Layer &layer, int id, bool background) {
	layer.parts.erase(std::remove_if(layer.parts.begin(), layer.parts.end(),
		[id](const Part &part) { return part.id == id; }), layer.parts.end());
	layer.contents.erase(std::remove_if(layer.contents.begin(), layer.contents.end(),
		[id, background](const PartContent &content) {
			return content.partId == id && content.cardPart != background;
		}), layer.contents.end());
	if (background) {
		for (Card &card : stack.cards) {
			if (card.backgroundId != layer.id) continue;
			card.contents.erase(std::remove_if(card.contents.begin(), card.contents.end(),
				[id](const PartContent &content) { return !content.cardPart && content.partId == id; }),
				card.contents.end());
		}
	}
}

/* A separate window for `picture ...,zoom` (and the other framed styles).
 * The scroll area shows the picture at 1:1 when smaller, with scroll bars
 * when the window is smaller than the picture. */
class PictureViewer : public QWidget {
public:
	PictureViewer(const QString &title, const QImage &image, std::function<void()> onClose)
		: QWidget(nullptr, Qt::Window), m_onClose(std::move(onClose)) {
		setWindowTitle(title);
		setAttribute(Qt::WA_DeleteOnClose, true);
		auto *layout = new QVBoxLayout(this);
		layout->setContentsMargins(0, 0, 0, 0);
		layout->setSpacing(0);
		m_scroll = new QScrollArea(this);
		m_scroll->setFrameShape(QFrame::NoFrame);
		m_scroll->setWidgetResizable(false);
		m_scroll->setAlignment(Qt::AlignLeft | Qt::AlignTop);
		m_label = new QLabel;
		m_label->setScaledContents(false);
		m_label->setPixmap(QPixmap::fromImage(image));
		m_label->resize(image.size());
		m_scroll->setWidget(m_label);
		layout->addWidget(m_scroll);
	}
	void updateImage(const QImage &image) {
		if (!m_label) return;
		m_label->setPixmap(QPixmap::fromImage(image));
		m_label->resize(image.size());
	}
	void updateView(const QImage &image, int scale, int scrollX, int scrollY) {
		if (!m_label) return;
		const double factor = std::pow(2.0, scale);
		const QSize size(std::max(1, int(std::lround(image.width() * factor))),
			std::max(1, int(std::lround(image.height() * factor))));
		QImage shown = image;
		if (scale != 0) shown = image.scaled(size, Qt::IgnoreAspectRatio, Qt::FastTransformation);
		m_label->setPixmap(QPixmap::fromImage(shown));
		m_label->resize(shown.size());
		m_scroll->horizontalScrollBar()->setValue(scrollX);
		m_scroll->verticalScrollBar()->setValue(scrollY);
	}
protected:
	void closeEvent(QCloseEvent *event) override {
		if (!m_closing) {
			m_closing = true;
			if (m_onClose) m_onClose();
		}
		QWidget::closeEvent(event);
	}
private:
	QScrollArea *m_scroll = nullptr;
	QLabel *m_label = nullptr;
	std::function<void()> m_onClose;
	bool m_closing = false;
};

QString hostDestinationPath(const QString &name) {
	if (name.startsWith('/')) return name;
	if (name.startsWith(':')) {
		QString path = name;
		path.replace(':', '/');
		return path;
	}
	if (name.contains('/')) return name;
	return {};
}

} // namespace

static std::string xcmdVolumeRoot(const QString &path);
static QAction *findMenuItemAction(QMenuBar *bar, const std::string &menuName,
	const std::string &item);

bool ZacCardWindow::scriptsEnabled = true;

ZacCardWindow *ZacCardWindow::active() {
	if (s_active) return s_active;
	return s_windows.empty() ? nullptr : s_windows.back();
}

Tool ZacCardWindow::tool() {
	return s_tool;
}

void ZacCardWindow::setTool(Tool tool) {
	s_tool = tool;
	for (ZacCardWindow *w : s_windows) {
		w->m_state.tool = tool;
		w->m_state.selectedPart = 0;
		w->refresh();
	}
	ToolsPalette::instance()->update();
}

static bool isHomeStackPath(const QString &path) {
	const QFileInfo fi(path);
	if (fi.isDir()) return false;
	const QString suffix = fi.suffix().toLower();
	if (suffix == "rsrc" || suffix == "finf") return false;
	return fi.fileName().compare("Home", Qt::CaseInsensitive) == 0
		|| fi.completeBaseName().compare("Home", Qt::CaseInsensitive) == 0;
}

static QString siblingHomePath(const QString &path) {
	const QFileInfo fi(path);
	QDir dir = fi.absoluteDir();
	const QFileInfoList entries = dir.entryInfoList(QDir::Files, QDir::Name);
	for (const QFileInfo &entry : entries) {
		if (entry.fileName().startsWith('.')) continue;
		const QString suffix = entry.suffix().toLower();
		if (suffix == "rsrc" || suffix == "finf") continue;
		if (entry.fileName().compare("Home", Qt::CaseInsensitive) == 0
				|| entry.completeBaseName().compare("Home", Qt::CaseInsensitive) == 0) {
			return entry.absoluteFilePath();
		}
	}
	return {};
}

ZacCardWindow *ZacCardWindow::open(const QString &path, bool show, bool library,
		const QString &password) {
	/* Already open: bring it forward, as HyperCard did.  A library load
	 * reuses an open stack without disturbing which window is in front. */
	const QString canonical = QFileInfo(path).canonicalFilePath();
	for (ZacCardWindow *w : s_windows) {
		if (QFileInfo(w->m_path).canonicalFilePath() == canonical) {
			if (!library) {
				w->raise();
				w->activateWindow();
			}
			return w;
		}
	}
	MacFile info;
	std::string error;
	std::unique_ptr<Stack> stack;
	std::string supplied = fromQString(password);
	bool havePassword = !password.isEmpty();
	const bool suppliedByCaller = havePassword;
	int promptCount = 0;
	for (;;) {
		stack = openStackFile(QFile::encodeName(path).toStdString(), info, error,
			havePassword ? &supplied : nullptr);
		if (stack) break;
		const bool needsPassword = error.find("password") != std::string::npos
			|| error.find("Password") != std::string::npos;
		if (!needsPassword) break;
		if (havePassword) {
			if (suppliedByCaller) break;
			if (!library) Alert::ask("The password wasn't correct.", "OK", QString());
			havePassword = false;
			if (++promptCount >= 3) break;
		}
		if (library) break;
		bool ok = false;
		const QString entered = QInputDialog::getText(QApplication::activeWindow(), "Password",
			"This stack is password-protected. Enter its password:", QLineEdit::Password,
			QString(), &ok);
		if (!ok) {
			error = "Password entry was cancelled.";
			stack.reset();
			break;
		}
		supplied = fromQString(entered);
		havePassword = true;
	}
	if (!stack) {
		if (!library && error != "Password entry was cancelled.") {
			Alert::ask(QString("The stack “%1” couldn't be opened. %2")
				.arg(QFileInfo(path).fileName(), QString::fromStdString(error)), "OK", QString());
		}
		return nullptr;
	}
	/* The first stack the user sees at launch receives HyperCard's startUp
	 * message (Click Me uses it to initialise globals such as `showing` and
	 * check memory/QuickTime).  Hidden helper stacks opened below do not. */
	bool firstVisible = false;
	if (show) {
		firstVisible = true;
		for (ZacCardWindow *open : s_windows) {
			if (open->isVisible()) {
				firstVisible = false;
				break;
			}
		}
	}
	/* HyperCard keeps its Home stack loaded behind whatever stack the user
	 * opens: Click Me's openCard calls PlayMovie, whose XCMD lives in Home.
	 * Load a sibling Home hidden before running the opened stack's messages,
	 * unless Home itself is being opened or already exists. */
	if (show && !library && !isHomeStackPath(path)) {
		const QString home = siblingHomePath(path);
		if (!home.isEmpty()) {
			const QString homeCanonical = QFileInfo(home).canonicalFilePath();
			bool alreadyOpen = false;
			for (ZacCardWindow *open : s_windows) {
				if (!open->m_path.isEmpty()
						&& QFileInfo(open->m_path).canonicalFilePath() == homeCanonical) {
					alreadyOpen = true;
					break;
				}
			}
			if (!alreadyOpen) ZacCardWindow::open(home, false);
		}
	}
	QPointer<ZacCardWindow> previousActive = s_active;
	auto *w = new ZacCardWindow(path, std::move(stack), info);
	/* A Home stack opened alongside another stack can be the shared handler/
	 * resource library; its window stays out of the way until a script
	 * actually navigates to one of its cards. */
	if (show) w->show();
	if (library) {
		/* Register before openStack: NLU's own openStack checks the
		 * stacksInUse before starting to use itself. */
		w->m_autoLibrary = true;
		s_inUse.insert(s_inUse.begin(), w);
		if (previousActive) s_active = previousActive;
	}
	/* HyperCard's opening messages, in order. */
	if (!w->m_engine.messagesLocked()) {
		w->sendMessage(ObjectRef{ ObjectRef::Kind::Stack }, "openStack", {}, true);
		w->sendMessage(w->thisCard(), "openBackground", {}, true);
		w->sendMessage(w->thisCard(), "openCard", {}, true);
		if (!s_homeStarted && show && firstVisible) {
			s_homeStarted = true;
			w->sendMessage(w->thisCard(), "startUp", {}, true);
		}
	}
	return w;
}

void ZacCardWindow::openDialog(QWidget *parent) {
	const QString path = QFileDialog::getOpenFileName(parent, "Open Stack");
	if (!path.isEmpty()) {
		open(path);
	}
}

ZacCardWindow::ZacCardWindow(const QString &path, std::unique_ptr<Stack> stack, const MacFile &info)
	: m_path(path), m_stack(std::move(stack)), m_info(info), m_renderer(*m_stack), m_engine(*this) {
	static int nextWindowId = 1;
	m_windowId = nextWindowId++;
	setAttribute(Qt::WA_DeleteOnClose);
	updateTitle();
	m_view = new CardView(this);
	m_view->setObjectName("cardView");
	setCentralWidget(m_view);
	buildMenus();
	updateMenus();
	m_autoSave.setSingleShot(true);
	m_autoSave.setInterval(2000);
	QObject::connect(&m_autoSave, &QTimer::timeout, this, [this] { autoSave(); });
	/* QuickTime movies and other long-running XCMDs draw into the helper's
	 * screen; poll it while the helper is alive so playback advances. */
	m_xcmdTimer.setInterval(33);
	QObject::connect(&m_xcmdTimer, &QTimer::timeout, this, [this] {
		if (!m_xcmd || !m_xcmd->running() || m_xcmdBusy) return;
		if (refreshXcmdSurface()) refresh();
	});
	m_xcmdTimer.start();
	/* HyperCard's card window is exactly the card: no resizing, no zooming past it */
	layout()->setSizeConstraint(QLayout::SetFixedSize);
	m_view->setFocus();
	s_windows.push_back(this);
	s_active = this;
	if (s_windows.size() == 1) {
		ToolsPalette *palette = ToolsPalette::instance();
		if (QScreen *screen = QGuiApplication::primaryScreen()) {
			const QRect area = screen->availableGeometry();
			palette->move(area.right() - palette->width() - 20, area.top() + 40);
		}
		palette->show();
		palette->raise();
	}
}

ZacCardWindow::~ZacCardWindow() {
	/* Palette widgets are QObject children and are deleted by QWidget after
	 * this object's members; disconnect their destroyed callbacks first so
	 * they don't look in m_customPalettes after it is gone. */
	for (auto &entry : m_customPalettes) {
		if (entry.second.widget) {
			QObject::disconnect(entry.second.widget, nullptr, this, nullptr);
		}
	}
	closeAllPictureWindows();
	s_windows.erase(std::remove(s_windows.begin(), s_windows.end(), this), s_windows.end());
	s_inUse.erase(std::remove(s_inUse.begin(), s_inUse.end(), this), s_inUse.end());
}

QString ZacCardWindow::stackName() const {
	return m_path.isEmpty() ? QString("Untitled") : QFileInfo(m_path).fileName();
}

QString ZacCardWindow::shortStackName() const {
	if (m_path.isEmpty()) return "Untitled";
	const QFileInfo info(m_path);
	const QString base = info.completeBaseName();
	return base.isEmpty() ? info.fileName() : base;
}

void ZacCardWindow::updateTitle() {
	setWindowTitle(stackName() + (m_modified ? " *" : ""));
}

void ZacCardWindow::touch() {
	if (!m_modified) {
		m_modified = true;
		updateTitle();
	}
	scheduleAutoSave();
}

/* HyperCard wrote a stack back without asking.  Save a little after the
 * last change, but never while a field editor is open: its text is committed
 * on the next card change or close. */
void ZacCardWindow::scheduleAutoSave() {
	if (m_path.isEmpty() || m_stack->cantModify || !QFileInfo(m_path).isWritable()) return;
	m_autoSave.start();
}

void ZacCardWindow::autoSave() {
	if (!m_modified || m_path.isEmpty() || m_stack->cantModify
			|| !QFileInfo(m_path).isWritable()) {
		return;
	}
	if (m_view && m_view->editingField()) {
		m_autoSave.start();
		return;
	}
	if (!saveTo(m_path)) m_autoSave.stop();
}

ZacCardWindow *ZacCardWindow::createBlank(int width, int height) {
	auto stack = newStack(width, height);
	MacFile info;
	info.type = fourCC("STAK");
	info.creator = fourCC("WILD");
	auto *w = new ZacCardWindow(QString(), std::move(stack), info);
	w->show();
	return w;
}

void ZacCardWindow::newStackDialog(QWidget *parent) {
	QDialog dialog(parent);
	dialog.setWindowTitle("New Stack");
	auto *form = new QFormLayout(&dialog);
	auto *width = new QSpinBox(&dialog);
	width->setRange(64, 4096);
	width->setValue(512);
	auto *height = new QSpinBox(&dialog);
	height->setRange(64, 4096);
	height->setValue(342);
	form->addRow("Card width:", width);
	form->addRow("Card height:", height);
	auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dialog);
	QObject::connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
	QObject::connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
	form->addRow(buttons);
	if (dialog.exec() == QDialog::Accepted) {
		createBlank(width->value(), height->value());
	}
}

bool ZacCardWindow::save() {
	if (m_path.isEmpty()) {
		return saveAs();
	}
	return saveTo(m_path);
}

bool ZacCardWindow::saveTo(const QString &path) {
	if (m_view) {
		m_view->commitFieldEdit();
	}
	std::string error;
	const Bytes data = writeStack(*m_stack, error);
	if (data.empty()) {
		Alert::ask(QString("The stack couldn’t be written. %1").arg(toQString(error)), "OK", QString());
		return false;
	}
	if (m_colorDirty) {
		m_stack->syncColorResources();
		std::string resourceError;
		Bytes fork = m_stack->resources.serialize(resourceError);
		if (fork.empty()) {
			Alert::ask(QString("The color resources couldn’t be written. %1")
				.arg(toQString(resourceError)), "OK", QString());
			return false;
		}
		m_info.resourceFork = std::move(fork);
	}
	const QFileInfo info(path);
	const bool macBinary = m_info.container == "MacBinary";
	const bool appleSingle = m_info.container == "AppleSingle" || m_info.container == "AppleDouble";
	Bytes fileBytes = data;
	if (macBinary) {
		fileBytes = wrapMacBinary(data, m_info.resourceFork,
			info.fileName().toStdString(), fourCC("STAK"), fourCC("WILD"));
	} else if (appleSingle) {
		fileBytes = wrapAppleSingle(data, m_info.resourceFork, fourCC("STAK"), fourCC("WILD"));
	}
	QSaveFile file(path);
	if (!file.open(QIODevice::WriteOnly) ||
			file.write(reinterpret_cast<const char *>(fileBytes.data()), qint64(fileBytes.size())) !=
				qint64(fileBytes.size()) ||
			!file.commit()) {
		Alert::ask(QString("“%1” couldn’t be saved.").arg(info.fileName()), "OK", QString());
		return false;
	}
#ifdef Q_OS_LINUX
	/* The Sniffer shows a document's icon as a page with the default
	 * application's icon on it.  A stack is its own document icon, so give
	 * it the blank-card icon the HyperCard workspace installs; the Finder
	 * then shows the stack alone.  A custom icon the user chose wins. */
	const QString stackIcon = QStandardPaths::locate(QStandardPaths::GenericDataLocation,
		"icons/hicolor/32x32/apps/hypercard2-stack.png");
	if (!stackIcon.isEmpty()) {
		QFile icon(stackIcon);
		if (icon.open(QIODevice::ReadOnly)) {
			const QByteArray png = icon.readAll();
			const QByteArray name = QFile::encodeName(path);
			if (!png.isEmpty() && getxattr(name.constData(), "user.zacos9.custom-icon",
					nullptr, 0) < 0 && errno == ENODATA) {
				setxattr(name.constData(), "user.zacos9.custom-icon",
					png.constData(), size_t(png.size()), 0);
			}
		}
	}
#endif
	if (!macBinary && !appleSingle && !m_info.resourceFork.empty()) {
		const QString stem = info.completeBaseName();
		const QString sidecar = info.absolutePath() + "/" + stem + ".rsrc";
		QSaveFile rsrc(sidecar);
		if (rsrc.open(QIODevice::WriteOnly) &&
				rsrc.write(reinterpret_cast<const char *>(m_info.resourceFork.data()),
					qint64(m_info.resourceFork.size())) == qint64(m_info.resourceFork.size()) &&
				rsrc.commit()) {
			m_info.resourceForkSource = sidecar.toStdString();
		} else {
			qWarning() << "The resource fork couldn't be saved:" << sidecar;
		}
	}
	m_path = path;
	m_modified = false;
	m_colorDirty = false;
	updateTitle();
	return true;
}

bool ZacCardWindow::saveAs() {
	const QString path = QFileDialog::getSaveFileName(this, "Save Stack As", m_path,
		"HyperCard stacks (*.stack);;All files (*)");
	if (path.isEmpty()) {
		return false;
	}
	return saveTo(path);
}

void ZacCardWindow::buildMenus() {
	QMenu *file = menuBar()->addMenu("File");
	auto disabled = [](QMenu *menu, const QString &title, const QKeySequence &key = {}) {
		QAction *a = menu->addAction(title);
		a->setShortcut(key);
		a->setEnabled(false);
		return a;
	};
	file->addAction("New Stack…", QKeySequence("Ctrl+Shift+N"), this, [this] { newStackDialog(this); });
	file->addAction("Open Stack…", QKeySequence("Ctrl+O"), this, [this] { openDialog(this); });
	file->addAction("Close Stack", QKeySequence("Ctrl+W"), this, [this] { close(); });
	file->addAction("Save", QKeySequence("Ctrl+S"), this, [this] { save(); });
	file->addAction("Save As…", QKeySequence("Ctrl+Shift+S"), this, [this] { saveAs(); });
	file->addSeparator();
	file->addAction("Compact Stack", this, [this] { compactStack(); });
	file->addAction("Protect Stack…", this, [this] { protectStack(); });
	file->addAction("Delete Stack…", this, [this] { deleteStack(); });
	file->addSeparator();
	QAction *scripts = file->addAction("Run Stack Scripts");
	scripts->setCheckable(true);
	scripts->setChecked(scriptsEnabled);
	connect(scripts, &QAction::toggled, this, [](bool on) { scriptsEnabled = on; });
	file->addSeparator();
	disabled(file, "Page Setup…");
	file->addAction("Print Card", QKeySequence("Ctrl+P"), this, [this] { printCards(false); });
	file->addAction("Print Stack…", this, [this] { printCards(true); });
	disabled(file, "Print Report…");
	file->addSeparator();
	file->addAction("Quit ZacCard", QKeySequence("Ctrl+Q"), qApp, [] {
		for (ZacCardWindow *w : std::vector<ZacCardWindow *>(s_windows)) w->close();
		qApp->quit();
	});

	QMenu *edit = menuBar()->addMenu("Edit");
	m_undoAction = edit->addAction("Undo", QKeySequence("Ctrl+Z"), this, [this] { undo(); });
	m_undoAction->setEnabled(false);
	m_redoAction = edit->addAction("Redo", QKeySequence("Ctrl+Shift+Z"), this, [this] { redo(); });
	m_redoAction->setEnabled(false);
	edit->addSeparator();
	edit->addAction("Cut", QKeySequence("Ctrl+X"), this, [this] {
		if (m_view->hasPixelSelection()) m_view->copySelection(true);
		else copyPart(true);
	});
	edit->addAction("Copy", QKeySequence("Ctrl+C"), this, [this] {
		if (m_view->hasPixelSelection()) m_view->copySelection(false);
		else copyPart(false);
	});
	edit->addAction("Paste", QKeySequence("Ctrl+V"), this, [this] {
		if (m_view->hasPixelClipboard()) m_view->pasteSelection();
		else pastePart();
	});
	edit->addAction("Clear", QKeySequence("Delete"), this, [this] {
		if (m_view->hasPixelSelection()) m_view->clearPixelSelection();
		else clearPart();
	});
	edit->addSeparator();
	edit->addAction("New Card", QKeySequence("Ctrl+N"), this, [this] { newCard(); });
	edit->addAction("Delete Card", this, [this] { deleteCard(); });
	edit->addAction("Cut Card", this, [this] { copyCard(true); });
	edit->addAction("Copy Card", this, [this] { copyCard(false); });
	edit->addAction("Paste Card", this, [this] { pasteCard(); });
	edit->addSeparator();
	edit->addAction("Text Style…", QKeySequence("Ctrl+T"), this, [this] {
		const bool background = m_state.selectedOnBackground;
		if (!m_state.selectedPart) {
			QApplication::beep();
			return;
		}
		Layer &layer = background
			? static_cast<Layer &>(*m_stack->background(card().backgroundId))
			: static_cast<Layer &>(card());
		Part *part = const_cast<Part *>(layer.part(m_state.selectedPart));
		if (!part) return;
		Part edited = *part;
		if (!editTextStyleDialog(this, (edited.isButton ? "Button" : "Field") + QString(" Text Style"),
				edited, m_stack->fonts)) {
			return;
		}
		if (m_view->applyTextStyle(edited)) {
			touch();
			return;
		}
		beginUndo("Text Style");
		*part = edited;
		if (!part->isButton) {
			if (const PartContent *content = partText(*m_stack, card(), *part, background)) {
				/* The whole part's style replaces any imported character runs. */
				const std::string text = content->text;
				setPartText(*m_stack, card(), *part, background, text);
			}
		}
		touch();
		refresh();
	});
	QAction *background = edit->addAction("Background", QKeySequence("Ctrl+B"));
	background->setCheckable(true);
	background->setChecked(m_state.editBackground);
	connect(background, &QAction::toggled, this, [this](bool on) {
		m_state.editBackground = on;
		refresh();
	});
	disabled(edit, "Icon…");

	QMenu *go = menuBar()->addMenu("Go");
	m_back = go->addAction("Back", QKeySequence("Ctrl+`"), this, [this] { goBack(); });
	go->addAction("Home", QKeySequence("Ctrl+H"), this, [this] { showHome(); });
	go->addAction("Help", QKeySequence("Ctrl+?"), this, [this] { showHelp(); });
	disabled(go, "Recent", QKeySequence("Ctrl+R"));
	go->addSeparator();
	const int n = int(m_stack->cards.size());
	m_first = go->addAction("First", QKeySequence("Ctrl+1"), this, [this] { goToCard(0); });
	m_prev = go->addAction("Prev", QKeySequence("Ctrl+2"), this, [this, n] { goToCard((m_current + n - 1) % n); });
	m_next = go->addAction("Next", QKeySequence("Ctrl+3"), this, [this, n] { goToCard((m_current + 1) % n); });
	m_last = go->addAction("Last", QKeySequence("Ctrl+4"), this, [this, n] { goToCard(n - 1); });
	go->addSeparator();
	disabled(go, "Find…", QKeySequence("Ctrl+F"));
	go->addAction("Message", QKeySequence("Ctrl+M"), this, [] { MessageBox::instance()->toggle(); });
	disabled(go, "Scroll", QKeySequence("Ctrl+E"));
	disabled(go, "Next Window", QKeySequence("Ctrl+L"));

	auto *browseShortcut = new QAction(this);
	browseShortcut->setShortcut(QKeySequence("Ctrl+Tab"));
	connect(browseShortcut, &QAction::triggered, this, [] { setTool(Tool::Browse); });
	addAction(browseShortcut);
	auto *toolsShortcut = new QAction(this);
	toolsShortcut->setShortcut(QKeySequence("Ctrl+Shift+T"));
	connect(toolsShortcut, &QAction::triggered, this, [] {
		ToolsPalette *palette = ToolsPalette::instance();
		if (palette->isVisible()) {
			palette->hide();
		} else {
			palette->show();
			palette->raise();
		}
	});
	addAction(toolsShortcut);

	QMenu *objects = menuBar()->addMenu("Objects");
	objects->addAction("Button Info…", this, [this] {
		if (s_tool == Tool::Button && m_state.selectedPart) showInfo(false, m_state.selectedPart);
		else Alert::ask("Choose the Button tool and select a button first.", "OK", QString());
	});
	objects->addAction("Field Info…", this, [this] {
		if (s_tool == Tool::Field && m_state.selectedPart) showInfo(false, m_state.selectedPart);
		else Alert::ask("Choose the Field tool and select a field first.", "OK", QString());
	});
	objects->addAction("Card Info…", this, [this] { showCardInfo(); });
	objects->addAction("Bkgnd Info…", this, [this] { showBackgroundInfo(); });
	objects->addAction("Stack Info…", this, [this] { showStackInfo(); });
	objects->addSeparator();
	objects->addAction("Bring Closer", this, [this] { movePart(true); });
	objects->addAction("Send Farther", this, [this] { movePart(false); });
	objects->addAction("New Button", this, [this] { newPart(true); });
	objects->addAction("New Field", this, [this] { newPart(false); });
	objects->addAction("New Background", this, [this] { newBackground(); });
	objects->addSeparator();
	objects->addAction("Patterns", QKeySequence("Shift+Tab"), this, [this] {
		if (m_patternsPalette && m_patternsPalette->isVisible()) {
			m_patternsPalette->hide();
		} else {
			ensurePatternsPalette();
			updatePatternsPalette();
			m_patternsPalette->show();
			m_patternsPalette->raise();
		}
	});
	objects->addAction("Edit Pattern…", this, [this] { editPattern(m_state.pattern); });

	QMenu *color = menuBar()->addMenu("Color");
	color->addAction("Open Color Tools", this, [this] { showAddColorPalette(); });
	color->addAction("Close Color Tools", this, [this] {
		if (m_addColorPalette) m_addColorPalette->hide();
		m_addColorActive = false;
		m_addColorTarget = ObjectRef();
		m_addColorObject = {};
		updateAddColorPalette();
	});
	QAction *overlay = color->addAction("Color Overlay");
	overlay->setCheckable(true);
	overlay->setChecked(true);
	connect(overlay, &QAction::toggled, this, [this](bool on) {
		m_state.color = on;
		refresh();
	});
	color->addSeparator();
	color->addAction("Install Color Tools in Home", this, [this] { installColorTools(true); });
	color->addAction("Remove Color Tools from Home", this, [this] { installColorTools(false); });
}

void ZacCardWindow::updateMenus() {
	const bool many = m_stack->cards.size() > 1;
	m_first->setEnabled(many);
	m_prev->setEnabled(many);
	m_next->setEnabled(many);
	m_last->setEnabled(many);
	m_back->setEnabled(!m_history.empty());
	updateUndoActions();
}

void ZacCardWindow::beginUndo(const QString &label) {
	if (m_restoring) return;
	m_undo.emplace_back(label, *m_stack);
	if (m_undo.size() > 20) {
		m_undo.erase(m_undo.begin());
	}
	m_redo.clear();
	updateUndoActions();
}

void ZacCardWindow::undo() {
	if (m_undo.empty()) return;
	std::pair<QString, Stack> entry = std::move(m_undo.back());
	m_undo.pop_back();
	m_redo.emplace_back(entry.first, *m_stack);
	if (m_redo.size() > 20) {
		m_redo.erase(m_redo.begin());
	}
	m_restoring = true;
	*m_stack = std::move(entry.second);
	m_restoring = false;
	if (m_current >= int(m_stack->cards.size())) {
		m_current = std::max(0, int(m_stack->cards.size()) - 1);
	}
	m_renderer.clearCache();
	m_addColorTarget = ObjectRef();
	m_addColorObject = {};
	updateAddColorPalette();
	m_state.selectedPart = 0;
	m_state.fieldScroll.clear();
	touch();
	updateMenus();
	refresh();
}

void ZacCardWindow::redo() {
	if (m_redo.empty()) return;
	std::pair<QString, Stack> entry = std::move(m_redo.back());
	m_redo.pop_back();
	m_undo.emplace_back(entry.first, *m_stack);
	if (m_undo.size() > 20) {
		m_undo.erase(m_undo.begin());
	}
	m_restoring = true;
	*m_stack = std::move(entry.second);
	m_restoring = false;
	if (m_current >= int(m_stack->cards.size())) {
		m_current = std::max(0, int(m_stack->cards.size()) - 1);
	}
	m_renderer.clearCache();
	m_addColorTarget = ObjectRef();
	m_addColorObject = {};
	updateAddColorPalette();
	m_state.selectedPart = 0;
	m_state.fieldScroll.clear();
	touch();
	updateMenus();
	refresh();
}

void ZacCardWindow::updateUndoActions() {
	if (m_undoAction) {
		m_undoAction->setEnabled(!m_undo.empty());
		m_undoAction->setText(m_undo.empty() ? "Undo" : QString("Undo ") + m_undo.back().first);
	}
	if (m_redoAction) {
		m_redoAction->setEnabled(!m_redo.empty());
		m_redoAction->setText(m_redo.empty() ? "Redo" : QString("Redo ") + m_redo.back().first);
	}
}

void ZacCardWindow::newCard() {
	beginUndo("New Card");
	Card fresh;
	int maxId = 0;
	for (const Card &card : m_stack->cards) {
		maxId = std::max(maxId, card.id);
	}
	fresh.id = maxId + 1;
	fresh.backgroundId = card().backgroundId;
	fresh.nextPartId = 1;
	m_stack->cards.insert(m_stack->cards.begin() + m_current + 1, std::move(fresh));
	m_current++;
	touch();
	updateMenus();
	sendMessage(thisCard(), "newCard", {}, true);
	refresh();
}

void ZacCardWindow::deleteCard() {
	if (m_stack->cards.size() <= 1) {
		Alert::ask("A stack needs at least one card.", "OK", QString());
		return;
	}
	beginUndo("Delete Card");
	m_stack->cards.erase(m_stack->cards.begin() + m_current);
	if (m_current >= int(m_stack->cards.size())) {
		m_current = int(m_stack->cards.size()) - 1;
	}
	touch();
	updateMenus();
	refresh();
}

void ZacCardWindow::newBackground() {
	beginUndo("New Background");
	Background fresh;
	int maxBg = 0;
	for (const Background &background : m_stack->backgrounds) {
		maxBg = std::max(maxBg, background.id);
	}
	fresh.id = maxBg + 1;
	fresh.bitmapId = m_stack->nextBitmapId();
	fresh.name = "Background";
	fresh.nextPartId = 1;
	fresh.cardCount = 1;
	MaskedBitmap white;
	white.width = m_stack->width;
	white.height = m_stack->height;
	white.image.assign(size_t(white.width) * size_t(white.height), 0);
	white.mask.assign(white.image.size(), 1);
	m_stack->bitmaps[fresh.bitmapId] = std::move(white);
	Card freshCard;
	int maxCard = 0;
	for (const Card &card : m_stack->cards) {
		maxCard = std::max(maxCard, card.id);
	}
	freshCard.id = maxCard + 1;
	freshCard.backgroundId = fresh.id;
	freshCard.nextPartId = 1;
	m_stack->backgrounds.push_back(std::move(fresh));
	m_stack->cards.push_back(std::move(freshCard));
	m_current = int(m_stack->cards.size()) - 1;
	touch();
	updateMenus();
	refresh();
}

void ZacCardWindow::newPart(bool button) {
	beginUndo(button ? "New Button" : "New Field");
	Layer &layer = m_state.editBackground
		? static_cast<Layer &>(*m_stack->background(card().backgroundId))
		: static_cast<Layer &>(card());
	Part fresh;
	int maxId = 0;
	for (const Part &part : layer.parts) {
		maxId = std::max(maxId, part.id);
	}
	fresh.id = std::max(layer.nextPartId, maxId + 1);
	layer.nextPartId = fresh.id + 1;
	fresh.isButton = button;
	fresh.rect = button ? Rect{ 30, 30, 50, 130 } : Rect{ 70, 30, 170, 230 };
	fresh.style = button ? PartStyle::Standard : PartStyle::Rectangle;
	fresh.fontId = 3;
	fresh.textSize = 12;
	fresh.lineHeight = 16;
	fresh.name = button ? "Button" : "Field";
	fresh.showName = button;
	fresh.multipleLines = !button;
	layer.parts.push_back(fresh);
	setTool(button ? Tool::Button : Tool::Field);
	m_state.selectedPart = fresh.id;
	m_state.selectedOnBackground = m_state.editBackground;
	touch();
	refresh();
}

void ZacCardWindow::movePart(bool closer) {
	if (!m_state.selectedPart) return;
	Layer &layer = m_state.selectedOnBackground
		? static_cast<Layer &>(*m_stack->background(card().backgroundId))
		: static_cast<Layer &>(card());
	for (size_t i = 0; i < layer.parts.size(); i++) {
		if (layer.parts[i].id != m_state.selectedPart) continue;
		beginUndo("Move Part");
		if (closer && i + 1 < layer.parts.size()) {
			std::iter_swap(layer.parts.begin() + ptrdiff_t(i), layer.parts.begin() + ptrdiff_t(i + 1));
		} else if (!closer && i > 0) {
			std::iter_swap(layer.parts.begin() + ptrdiff_t(i), layer.parts.begin() + ptrdiff_t(i - 1));
		}
		touch();
		refresh();
		return;
	}
}

void ZacCardWindow::copyPart(bool cut) {
	const bool background = m_state.selectedOnBackground;
	if (!m_state.selectedPart) {
		QApplication::beep();
		return;
	}
	Layer &layer = background
		? static_cast<Layer &>(*m_stack->background(card().backgroundId))
		: static_cast<Layer &>(card());
	const Part *part = layer.part(m_state.selectedPart);
	if (!part) {
		QApplication::beep();
		return;
	}
	m_clipboard = std::make_unique<Part>(*part);
	m_clipboardText.clear();
	if (const PartContent *content = partText(*m_stack, card(), *part, background)) {
		m_clipboardText = content->text;
	}
	CardView::forgetPixelClipboard();
	if (cut) {
		beginUndo("Cut Part");
		erasePart(*m_stack, layer, part->id, background);
		m_state.selectedPart = 0;
		touch();
		refresh();
	}
}

void ZacCardWindow::forgetPartClipboard() {
	m_clipboard.reset();
	m_clipboardText.clear();
}

void ZacCardWindow::pastePart() {
	if (!m_clipboard) {
		QApplication::beep();
		return;
	}
	beginUndo("Paste Part");
	const bool background = m_state.selectedOnBackground;
	Layer &layer = background
		? static_cast<Layer &>(*m_stack->background(card().backgroundId))
		: static_cast<Layer &>(card());
	Part part = *m_clipboard;
	int maxId = 0;
	for (const Part &existing : layer.parts) {
		maxId = std::max(maxId, existing.id);
	}
	part.id = std::max(layer.nextPartId, maxId + 1);
	layer.nextPartId = part.id + 1;
	part.rect.left += 10;
	part.rect.right += 10;
	part.rect.top += 10;
	part.rect.bottom += 10;
	part.rect.left = std::clamp(part.rect.left, 0, std::max(m_stack->width - part.rect.width(), 0));
	part.rect.top = std::clamp(part.rect.top, 0, std::max(m_stack->height - part.rect.height(), 0));
	part.rect.right = part.rect.left + part.rect.width();
	part.rect.bottom = part.rect.top + part.rect.height();
	layer.parts.push_back(part);
	if (!part.isButton && !m_clipboardText.empty()) {
		setPartText(*m_stack, card(), part, background, m_clipboardText);
	}
	setTool(part.isButton ? Tool::Button : Tool::Field);
	m_state.selectedPart = part.id;
	m_state.selectedOnBackground = background;
	touch();
	refresh();
}

void ZacCardWindow::clearPart() {
	const bool background = m_state.selectedOnBackground;
	if (!m_state.selectedPart) {
		QApplication::beep();
		return;
	}
	Layer &layer = background
		? static_cast<Layer &>(*m_stack->background(card().backgroundId))
		: static_cast<Layer &>(card());
	beginUndo("Clear Part");
	erasePart(*m_stack, layer, m_state.selectedPart, background);
	m_state.selectedPart = 0;
	touch();
	refresh();
}

void ZacCardWindow::copyCard(bool cut) {
	m_cardClipboard = std::make_unique<Card>(card());
	if (!cut) {
		return;
	}
	if (m_stack->cards.size() <= 1) {
		Alert::ask("A stack needs at least one card.", "OK", QString());
		return;
	}
	beginUndo("Cut Card");
	m_stack->cards.erase(m_stack->cards.begin() + m_current);
	if (m_current >= int(m_stack->cards.size())) {
		m_current = int(m_stack->cards.size()) - 1;
	}
	touch();
	updateMenus();
	refresh();
}

void ZacCardWindow::pasteCard() {
	if (!m_cardClipboard) {
		QApplication::beep();
		return;
	}
	beginUndo("Paste Card");
	Card fresh = *m_cardClipboard;
	int maxId = 0;
	for (const Card &card : m_stack->cards) {
		maxId = std::max(maxId, card.id);
	}
	fresh.id = maxId + 1;
	if (fresh.bitmapId) {
		MaskedBitmap bitmap;
		std::string error;
		if (m_stack->bitmap(fresh.bitmapId, bitmap, error)) {
			const int id = m_stack->nextBitmapId();
			m_stack->bitmaps[id] = std::move(bitmap);
			fresh.bitmapId = id;
		} else {
			fresh.bitmapId = 0;
		}
	}
	m_stack->cards.insert(m_stack->cards.begin() + m_current + 1, std::move(fresh));
	m_current++;
	touch();
	updateMenus();
	refresh();
}

void ZacCardWindow::compactStack() {
	if (!save()) {
		return;
	}
	m_stack->freeSize = 0;
	m_stack->freeBlockCount = 0;
	Alert::ask(QString("“%1” was compacted and saved.").arg(stackName()), "OK", QString());
}

void ZacCardWindow::protectStack() {
	QDialog dialog(this);
	dialog.setObjectName("protectStackDialog");
	dialog.setWindowTitle("Protect Stack");
	auto *layout = new QVBoxLayout(&dialog);
	layout->addWidget(new QLabel("Protection is saved with the stack.", &dialog));
	auto *modify = new QCheckBox("Can't modify", &dialog);
	auto *remove = new QCheckBox("Can't delete", &dialog);
	auto *abort = new QCheckBox("Can't abort", &dialog);
	auto *peek = new QCheckBox("Can't peek", &dialog);
	modify->setChecked(m_stack->cantModify);
	remove->setChecked(m_stack->cantDelete);
	abort->setChecked(m_stack->cantAbort);
	peek->setChecked(m_stack->cantPeek);
	layout->addWidget(modify);
	layout->addWidget(remove);
	layout->addWidget(abort);
	layout->addWidget(peek);
	layout->addWidget(new QLabel(m_stack->hasPassword
		? "New password (leave blank to keep the current password):" : "Password:", &dialog));
	auto *password = new QLineEdit(&dialog);
	password->setObjectName("protectPassword");
	password->setEchoMode(QLineEdit::Password);
	layout->addWidget(password);
	auto *confirm = new QLineEdit(&dialog);
	confirm->setObjectName("protectConfirm");
	confirm->setEchoMode(QLineEdit::Password);
	confirm->setPlaceholderText("Confirm password");
	layout->addWidget(confirm);
	auto *privateAccess = new QCheckBox("Private Access (encrypt stack header)", &dialog);
	privateAccess->setObjectName("protectPrivate");
	privateAccess->setChecked(m_stack->privateAccess);
	layout->addWidget(privateAccess);
	auto *removePassword = new QCheckBox("Remove password", &dialog);
	removePassword->setObjectName("protectRemovePassword");
	removePassword->setVisible(m_stack->hasPassword);
	layout->addWidget(removePassword);
	auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dialog);
	QObject::connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
	QObject::connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
	layout->addWidget(buttons);
	if (dialog.exec() != QDialog::Accepted) {
		return;
	}
	const QString newPassword = password->text();
	if (newPassword != confirm->text()) {
		Alert::ask("The passwords don't match.", "OK", QString());
		return;
	}
	const bool removePw = removePassword->isChecked();
	const bool privateOn = privateAccess->isChecked();
	if (privateOn && newPassword.isEmpty()
			&& (removePw || !m_stack->hasPassword || m_stack->privateAccessKey == 0)) {
		Alert::ask("Private Access needs a password. Enter a new password to turn it on.",
			"OK", QString());
		return;
	}
	beginUndo("Protect Stack");
	m_stack->cantModify = modify->isChecked();
	m_stack->cantDelete = remove->isChecked();
	m_stack->cantAbort = abort->isChecked();
	m_stack->cantPeek = peek->isChecked();
	if (removePw) {
		setStackPassword(*m_stack, "", false);
	} else if (!newPassword.isEmpty()) {
		setStackPassword(*m_stack, fromQString(newPassword), privateOn);
	} else if (!privateOn && m_stack->privateAccess) {
		m_stack->privateAccess = false;
		m_stack->privateAccessKey = 0;
	}
	touch();
}

void ZacCardWindow::deleteStack() {
	if (!Alert::ask(QString("Delete “%1”? This removes the stack file.").arg(stackName()),
			"Delete", "Cancel")) {
		return;
	}
	if (!m_path.isEmpty()) {
		QFile::remove(m_path);
		const QFileInfo info(m_path);
		QFile::remove(info.absolutePath() + "/" + info.completeBaseName() + ".rsrc");
	}
	m_modified = false;
	close();
}

void ZacCardWindow::printCards(bool all) {
	QPrinter printer(QPrinter::HighResolution);
	printer.setColorMode(QPrinter::GrayScale);
	QPrintDialog dialog(&printer, this);
	dialog.setWindowTitle(all ? "Print Stack" : "Print Card");
	if (dialog.exec() != QDialog::Accepted) {
		return;
	}
	QPainter painter(&printer);
	if (!painter.isActive()) {
		Alert::ask("The printer couldn’t be opened.", "OK", QString());
		return;
	}
	const int first = all ? 0 : m_current;
	const int last = all ? int(m_stack->cards.size()) - 1 : m_current;
	RenderState state;
	const QRect page = printer.pageLayout().paintRectPixels(printer.resolution());
	for (int i = first; i <= last; i++) {
		if (i > first) {
			printer.newPage();
		}
		const QImage image = m_renderer.render(i, state);
		const QSize size = image.size().scaled(page.size(), Qt::KeepAspectRatio);
		const QRect target(page.center() - QPoint(size.width() / 2, size.height() / 2), size);
		painter.drawImage(target, image);
	}
}

namespace {
std::string findReportTemplateName(const PrintSettings &settings, const std::string &wanted) {
	for (const auto &[id, name] : settings.templateRefs) {
		if (lowerAscii(name) == lowerAscii(wanted)) return name;
	}
	return {};
}
}

std::string ZacCardWindow::beginPrinting(bool report, bool withDialog,
		const std::string &templateName) {
	PrintJob job;
	job.active = true;
	job.report = report;
	job.withDialog = withDialog;
	if (report) {
		std::string chosen = templateName;
		if (chosen.empty() && !m_lastReportTemplate.empty()) chosen = m_lastReportTemplate;
		if (chosen.empty() && withDialog) {
			const std::vector<std::pair<int, std::string>> &refs = m_stack->printSettings.templateRefs;
			if (!refs.empty()) {
				if (QGuiApplication::platformName() != "offscreen" && refs.size() > 1) {
					QStringList names;
					for (const auto &ref : refs) names << toQString(ref.second);
					bool ok = false;
					const QString picked = QInputDialog::getItem(this, "Print Report",
						"Report template:", names, 0, false, &ok);
					if (!ok) return "Cancel";
					chosen = fromQString(picked);
				} else {
					chosen = refs.front().second;
				}
			}
		}
		if (!chosen.empty()) {
			const std::string resolved = findReportTemplateName(m_stack->printSettings, chosen);
			if (resolved.empty()) return "no such report template";
			/* Confirm the template block exists too. */
			bool haveBlock = false;
			for (const auto &[id, name] : m_stack->printSettings.templateRefs) {
				if (lowerAscii(name) == lowerAscii(resolved)
						&& m_stack->reportTemplates.count(id)) { haveBlock = true; break; }
			}
			if (!haveBlock) return "no such report template";
			m_lastReportTemplate = resolved;
			job.templateName = resolved;
		}
	}
	m_printJob = std::move(job);
	return {};
}

void ZacCardWindow::appendPrintEntry(PrintJobEntry entry) {
	const bool implicit = !m_printJob.active;
	if (implicit) {
		m_printJob = PrintJob{};
		m_printJob.active = true;
	}
	m_printJob.entries.push_back(std::move(entry));
	if (implicit) {
		(void)endPrinting();
	}
}

void ZacCardWindow::printCard(const ObjectRef &cardRef, bool hasRect,
		int left, int top, int right, int bottom) {
	if (cardRef.stackWindow != 0 && cardRef.stackWindow != m_windowId) {
		for (ZacCardWindow *w : s_windows) {
			if (w->m_windowId != cardRef.stackWindow) continue;
			ObjectRef local = cardRef;
			local.stackWindow = 0;
			w->printCard(local, hasRect, left, top, right, bottom);
			return;
		}
		return;
	}
	const int index = m_stack->cardIndexById(cardRef.layerId);
	if (index < 0) return;
	PrintJobEntry entry;
	entry.kind = PrintJobEntry::Kind::Card;
	entry.cardIndex = index;
	entry.hasRect = hasRect;
	entry.left = left; entry.top = top; entry.right = right; entry.bottom = bottom;
	appendPrintEntry(std::move(entry));
}

void ZacCardWindow::printAllCards() {
	const bool implicit = !m_printJob.active;
	if (implicit) { m_printJob = PrintJob{}; m_printJob.active = true; }
	for (int i = 0; i < int(m_stack->cards.size()); i++) {
		PrintJobEntry entry;
		entry.kind = PrintJobEntry::Kind::Card;
		entry.cardIndex = i;
		m_printJob.entries.push_back(std::move(entry));
	}
	if (implicit) (void)endPrinting();
}

void ZacCardWindow::printMarkedCards() {
	const bool implicit = !m_printJob.active;
	if (implicit) { m_printJob = PrintJob{}; m_printJob.active = true; }
	for (int i = 0; i < int(m_stack->cards.size()); i++) {
		if (!m_stack->cards[size_t(i)].marked) continue;
		PrintJobEntry entry;
		entry.kind = PrintJobEntry::Kind::Card;
		entry.cardIndex = i;
		m_printJob.entries.push_back(std::move(entry));
	}
	if (implicit) (void)endPrinting();
}

void ZacCardWindow::printNextCards(int count) {
	if (count <= 0) return;
	const int first = m_current;
	const int last = std::min(int(m_stack->cards.size()), first + count);
	const bool implicit = !m_printJob.active;
	if (implicit) { m_printJob = PrintJob{}; m_printJob.active = true; }
	for (int i = first; i < last; i++) {
		PrintJobEntry entry;
		entry.kind = PrintJobEntry::Kind::Card;
		entry.cardIndex = i;
		m_printJob.entries.push_back(std::move(entry));
	}
	if (implicit) (void)endPrinting();
}

void ZacCardWindow::printPart(const ObjectRef &partRef) {
	if (partRef.stackWindow != 0 && partRef.stackWindow != m_windowId) {
		for (ZacCardWindow *w : s_windows) {
			if (w->m_windowId != partRef.stackWindow) continue;
			ObjectRef local = partRef;
			local.stackWindow = 0;
			w->printPart(local);
			return;
		}
		return;
	}
	const Part *found = findPart(partRef);
	if (!found) return;
	PrintJobEntry entry;
	entry.kind = PrintJobEntry::Kind::Part;
	entry.text = text(partRef);
	entry.fontId = found->fontId;
	if (auto it = m_stack->fonts.find(found->fontId); it != m_stack->fonts.end()) {
		entry.fontName = it->second;
	}
	entry.textSize = found->textSize;
	entry.textHeight = found->lineHeight > 0 ? found->lineHeight : found->textSize + 4;
	entry.textStyle = found->textStyle;
	entry.align = int(found->textAlign);
	appendPrintEntry(std::move(entry));
}

void ZacCardWindow::printText(const std::string &text) {
	PrintJobEntry entry;
	entry.kind = PrintJobEntry::Kind::Text;
	entry.text = text;
	entry.fontName = m_printStyle.textFont;
	entry.textSize = m_printStyle.textSize;
	entry.textHeight = m_printStyle.textHeight;
	entry.textStyle = m_printStyle.textStyle;
	entry.align = m_printStyle.textAlign == "center" ? 1 : m_printStyle.textAlign == "right" ? 2 : 0;
	appendPrintEntry(std::move(entry));
}

std::string ZacCardWindow::printFileWithApp(const std::string &file, const std::string &app) {
	(void)file; (void)app;
	return "Couldn't open that application.";
}

std::vector<QImage> ZacCardWindow::buildPrintPages() {
	std::vector<QImage> pages;
	if (!m_printJob.active) return pages;
	if (m_printJob.report) {
		const std::string name = m_printJob.templateName;
		if (name.empty()) return pages;
		int templateId = 0;
		for (const auto &[id, refName] : m_stack->printSettings.templateRefs) {
			if (lowerAscii(refName) == lowerAscii(name)) { templateId = id; break; }
		}
		auto it = m_stack->reportTemplates.find(templateId);
		if (it == m_stack->reportTemplates.end()) return pages;
		const ReportTemplate &tmpl = it->second;
		const int marginLeft = std::max(0, tmpl.margins.left);
		const int marginTop = std::max(0, tmpl.margins.top);
		const int marginRight = std::max(0, tmpl.margins.right);
		const int marginBottom = std::max(0, tmpl.margins.bottom);
		const int usableW = std::max(1, kPrintPageWidth - marginLeft - marginRight);
		const int usableH = std::max(1, kPrintPageHeight - marginTop - marginBottom);
		const int cellW = std::max(1, tmpl.cellWidth > 0 ? tmpl.cellWidth : usableW);
		const int cellH = std::max(1, tmpl.cellHeight > 0 ? tmpl.cellHeight : usableH);
		const int gapH = std::max(0, tmpl.spacingHeight);
		const int gapW = std::max(0, tmpl.spacingWidth);
		const int cols = std::max(1, (usableW + gapW) / std::max(1, cellW + gapW));
		const int rows = std::max(1, (usableH + gapH) / std::max(1, cellH + gapH));
		const int perPage = std::max(1, cols * rows);
		const bool leftToRight = (tmpl.flags & 0x100) != 0;
		std::vector<PrintJobEntry> cardEntries;
		for (const PrintJobEntry &entry : m_printJob.entries) {
			if (entry.kind == PrintJobEntry::Kind::Card && entry.cardIndex >= 0) {
				cardEntries.push_back(entry);
			}
		}
		if (cardEntries.empty()) return pages;
		const int pageCount = (int(cardEntries.size()) + perPage - 1) / perPage;
		for (int pageNumber = 1; pageNumber <= pageCount; pageNumber++) {
			QImage page(kPrintPageWidth, kPrintPageHeight, QImage::Format_RGB32);
			page.fill(Qt::white);
			QPainter p(&page);
			p.setRenderHint(QPainter::Antialiasing, false);
			/* Header with HyperCard's control characters. */
			if (!tmpl.header.empty()) {
				QString header;
				for (unsigned char c : tmpl.header) {
					if (c == 0x01) header += QDate::currentDate().toString(QStringLiteral("M/d/yy"));
					else if (c == 0x02) header += QTime::currentTime().toString("h:mm AP");
					else if (c == 0x03) header += fromQString(shortStackName());
					else if (c == 0x04) header += QString::number(pageNumber);
					else header += QString(QChar(macRomanToUnicode(c)));
				}
				if (!header.isEmpty()) {
					const QFont hf = m_renderer.fontNamed(m_printStyle.textFont,
						std::max(6, m_printStyle.textSize - 1), m_printStyle.textStyle);
					p.setFont(hf);
					p.setPen(Qt::black);
					p.drawText(QRect(marginLeft, std::max(0, marginTop - 15), usableW, 14),
						Qt::AlignLeft | Qt::AlignVCenter, header);
				}
			}
			for (int index = 0; index < perPage; index++) {
				const int entryIndex = (pageNumber - 1) * perPage + index;
				if (entryIndex >= int(cardEntries.size())) break;
				int col = 0, row = 0;
				if (leftToRight) { col = index % cols; row = index / cols; }
				else { col = index / rows; row = index % rows; }
				const int cellX = marginLeft + col * (cellW + gapW);
				const int cellY = marginTop + row * (cellH + gapH);
				const QRect cellRect(cellX, cellY, cellW, cellH);
				const PrintJobEntry &entry = cardEntries[size_t(entryIndex)];
				p.save();
				p.setClipRect(cellRect);
				for (const ReportItem &item : tmpl.items) {
					const QRect itemRect(cellX + item.rect.left, cellY + item.rect.top,
						std::max(1, item.rect.width()), std::max(1, item.rect.height()));
					const int savedCurrent = m_current;
					m_current = std::clamp(entry.cardIndex, 0, int(m_stack->cards.size()) - 1);
					const Result evaluated = item.content.empty() ? Result{} : m_engine.evaluate(item.content);
					m_current = savedCurrent;
					const std::string value = evaluated.ok ? evaluated.value : std::string();
					const bool inverted = (item.flags & 0x0010) != 0;
					if (inverted) p.fillRect(itemRect, Qt::black);
					const std::string fontName = !item.font.empty() ? item.font : m_printStyle.textFont;
					const int fontSize = item.textSize > 0 ? item.textSize : m_printStyle.textSize;
					const int fontHeight = item.textHeight > 0 ? item.textHeight : m_printStyle.textHeight;
					const uint8_t bits = item.textStyle ? uint8_t(item.textStyle >> 8) : m_printStyle.textStyle;
					const QFont font = m_renderer.fontNamed(fontName, fontSize, bits);
					p.setPen(inverted ? Qt::white : Qt::black);
					const int align = item.textAlign == Align::Center ? 1 : item.textAlign == Align::Right ? 2 : 0;
					drawPrintText(p, itemRect, value, font, fontHeight, align);
					p.setPen(Qt::black);
					if (item.flags & 0x0001) p.drawLine(itemRect.topLeft(), itemRect.topRight());
					if (item.flags & 0x0008) p.drawLine(itemRect.topRight(), itemRect.bottomRight());
					if (item.flags & 0x0004) p.drawLine(itemRect.bottomLeft(), itemRect.bottomRight());
					if (item.flags & 0x0002) p.drawLine(itemRect.topLeft(), itemRect.bottomLeft());
				}
				p.restore();
			}
			p.end();
			pages.push_back(std::move(page));
		}
		return pages;
	}
	const QRect area = printAreaForMargins(m_printStyle.margins);
	for (const PrintJobEntry &entry : m_printJob.entries) {
		QImage page(kPrintPageWidth, kPrintPageHeight, QImage::Format_RGB32);
		page.fill(Qt::white);
		QPainter p(&page);
		if (entry.kind == PrintJobEntry::Kind::Card) {
			if (entry.cardIndex < 0 || entry.cardIndex >= int(m_stack->cards.size())) { p.end(); continue; }
			RenderState state;
			QImage cardImage = m_renderer.render(entry.cardIndex, state);
			if (entry.hasRect) {
				const int left = std::clamp(std::min(entry.left, entry.right), 0, cardImage.width());
				const int top = std::clamp(std::min(entry.top, entry.bottom), 0, cardImage.height());
				const int right = std::clamp(std::max(entry.left, entry.right), left, cardImage.width());
				const int bottom = std::clamp(std::max(entry.top, entry.bottom), top, cardImage.height());
				cardImage = cardImage.copy(QRect(left, top, std::max(1, right - left), std::max(1, bottom - top)));
			}
			const QSize scaled = cardImage.size().scaled(area.size(), Qt::KeepAspectRatio);
			const QRect target(area.center() - QPoint(scaled.width() / 2, scaled.height() / 2), scaled);
			p.drawImage(target, cardImage);
		} else {
			const std::string fontName = entry.kind == PrintJobEntry::Kind::Part && !entry.fontName.empty()
				? entry.fontName : (entry.kind == PrintJobEntry::Kind::Text ? m_printStyle.textFont : m_printStyle.textFont);
			const QFont font = m_renderer.fontNamed(fontName, entry.textSize, entry.textStyle);
			p.setPen(Qt::black);
			drawPrintText(p, area, entry.text, font, entry.textHeight, entry.align);
		}
		p.end();
		pages.push_back(std::move(page));
	}
	return pages;
}

std::string ZacCardWindow::endPrinting() {
	if (!m_printJob.active) return {};
	const std::vector<QImage> pages = buildPrintPages();
	PrintJob job = std::move(m_printJob);
	m_printJob = PrintJob{};
	if (pages.empty()) return {};
	const QString platform = QGuiApplication::platformName();
	const QString outputFile = qEnvironmentVariable("ZACCARD_PRINT_FILE");
	if (platform == "offscreen" && outputFile.isEmpty()) {
		return {}; /* headless tests exercise the job without a printer */
	}
	QPrinter printer(QPrinter::HighResolution);
	printer.setColorMode(QPrinter::Color);
	if (!outputFile.isEmpty()) {
		printer.setOutputFormat(QPrinter::PdfFormat);
		printer.setOutputFileName(outputFile);
	} else if (job.withDialog) {
		QPrintDialog dialog(&printer, this);
		dialog.setWindowTitle(job.report ? "Print Report" : "Print");
		if (dialog.exec() != QDialog::Accepted) return "Cancel";
	}
	QPainter painter(&printer);
	if (!painter.isActive()) return "The printer couldn't be opened.";
	const QRect page = printer.pageLayout().paintRectPixels(printer.resolution());
	for (size_t i = 0; i < pages.size(); i++) {
		if (i > 0) printer.newPage();
		const QImage &image = pages[i];
		const QSize scaled = image.size().scaled(page.size(), Qt::KeepAspectRatio);
		const QRect target(page.center() - QPoint(scaled.width() / 2, scaled.height() / 2), scaled);
		painter.drawImage(target, image);
	}
	return {};
}

bool ZacCardWindow::printProperty(const std::string &name, std::string &value) {
	if (name == "printmargins") value = m_printStyle.margins;
	else if (name == "printtextalign") value = m_printStyle.textAlign;
	else if (name == "printtextfont") value = m_printStyle.textFont;
	else if (name == "printtextheight") value = std::to_string(m_printStyle.textHeight);
	else if (name == "printtextsize") value = std::to_string(m_printStyle.textSize);
	else if (name == "printtextstyle") value = styleString(m_printStyle.textStyle);
	else return false;
	return true;
}

bool ZacCardWindow::setPrintProperty(const std::string &name, const std::string &value,
		std::string &error) {
	if (name == "printmargins") {
		std::vector<int> v;
		if (!parseInts(value, v) || v.size() != 4) {
			error = "Expected a rectangle for printMargins.";
			return false;
		}
		std::string normalized = std::to_string(v[0]);
		for (int i = 1; i < 4; i++) normalized += "," + std::to_string(v[i]);
		m_printStyle.margins = normalized;
		return true;
	}
	if (name == "printtextalign") {
		const std::string l = lowerAscii(value);
		if (l != "left" && l != "center" && l != "right") {
			error = "Expected left, center or right for printTextAlign.";
			return false;
		}
		m_printStyle.textAlign = l;
		return true;
	}
	if (name == "printtextfont") {
		m_printStyle.textFont = value;
		return true;
	}
	if (name == "printtextheight" || name == "printtextsize") {
		double number = 0;
		if (!toNumber(value, number) || number < 1) {
			error = "Expected a positive integer.";
			return false;
		}
		if (name == "printtextheight") m_printStyle.textHeight = int(number);
		else m_printStyle.textSize = int(number);
		return true;
	}
	if (name == "printtextstyle") {
		m_printStyle.textStyle = parseStyleBits(value);
		return true;
	}
	error = "Unknown printing property.";
	return false;
}

void ZacCardWindow::resetPrintProperties() {
	m_printStyle = PrintStyleState{};
}

std::string ZacCardWindow::copyTemplate(const std::string &name, const std::string &stackName) {
	int sourceId = 0;
	std::string sourceName;
	for (const auto &[id, refName] : m_stack->printSettings.templateRefs) {
		if (lowerAscii(refName) == lowerAscii(name)) {
			sourceId = id;
			sourceName = refName;
			break;
		}
	}
	if (!sourceId || !m_stack->reportTemplates.count(sourceId)) return "no such report template";
	ZacCardWindow *target = nullptr;
	if (shortStackName().compare(toQString(stackName), Qt::CaseInsensitive) == 0
			|| this->stackName().compare(toQString(stackName), Qt::CaseInsensitive) == 0) {
		target = this;
	}
	if (!target) {
		for (ZacCardWindow *w : s_windows) {
			if (w != this && (w->shortStackName().compare(toQString(stackName), Qt::CaseInsensitive) == 0
					|| w->stackName().compare(toQString(stackName), Qt::CaseInsensitive) == 0)) {
				target = w;
				break;
			}
		}
	}
	if (!target) {
		const QString path = findStackFile(toQString(stackName));
		if (!path.isEmpty()) target = ZacCardWindow::open(path);
	}
	if (!target) return "No such stack.";
	ReportTemplate copied = m_stack->reportTemplates[sourceId];
	copied.name = sourceName;
	Stack &dest = *target->m_stack;
	int destId = 0;
	for (const auto &[id, refName] : dest.printSettings.templateRefs) {
		if (lowerAscii(refName) == lowerAscii(sourceName)) { destId = id; break; }
	}
	if (destId && dest.reportTemplates.count(destId)) {
		copied.id = destId;
		dest.reportTemplates[destId] = std::move(copied);
	} else {
		for (int candidate = 0x4000; candidate < 0x7F00; candidate++) {
			if (dest.blocks.count({ fourCC("PRFT"), candidate })) continue;
			if (dest.reportTemplates.count(candidate)) continue;
			if (dest.printSettings.id == candidate) continue;
			destId = candidate;
			break;
		}
		if (!destId) destId = 0x4F00;
		copied.id = destId;
		dest.reportTemplates[destId] = std::move(copied);
		dest.printSettings.templateRefs.push_back({ destId, sourceName });
	}
	if (!dest.printSettings.id) {
		for (int candidate = 0x4F00; candidate < 0x7F00; candidate++) {
			if (dest.blocks.count({ fourCC("PRNT"), candidate })) continue;
			if (dest.reportTemplates.count(candidate)) continue;
			dest.printSettings.id = candidate;
			break;
		}
	}
	target->touch();
	return {};
}

QImage ZacCardWindow::resolveColorPicture(const ColorObject &object, bool *isResource) const {
	if (isResource) *isResource = false;
	const auto resource = [&]() -> const Resource * {
		if (object.picture.empty()) return nullptr;
		const Resource *res = m_stack->resources.findNamed(fourCC("PICT"), object.picture);
		if (!res) {
			char *end = nullptr;
			const long id = std::strtol(object.picture.c_str(), &end, 10);
			if (end && *end == 0 && end != object.picture.c_str()) {
				res = m_stack->resources.find(fourCC("PICT"), int(id));
			}
		}
		return res;
	};
	const auto loadFile = [&]() -> QImage {
		const QString path = resolveMacFile(toQString(object.picture));
		if (path.isEmpty()) return {};
		return loadPictureFile(path);
	};
	if (object.pictureFile) {
		QImage file = loadFile();
		if (!file.isNull()) return file;
	}
	if (const Resource *res = resource()) {
		if (isResource) *isResource = true;
		return decodePict(QByteArray(reinterpret_cast<const char *>(res->data.data()),
			qsizetype(res->data.size())));
	}
	if (isResource) *isResource = false;
	return loadFile();
}

void ZacCardWindow::syncColorState() {
	if (m_stack->cards.empty() || m_stack->backgrounds.empty()) return;
	const int cardId = card().id;
	const int bgId = background().id;
	auto cardIt = m_colorCardPreviews.find(cardId);
	m_state.colorCardPreviews = cardIt == m_colorCardPreviews.end()
		? std::vector<ColorObject>() : cardIt->second;
	auto bgIt = m_colorBackgroundPreviews.find(bgId);
	m_state.colorBackgroundPreviews = bgIt == m_colorBackgroundPreviews.end()
		? std::vector<ColorObject>() : bgIt->second;
	m_state.colorPictures.clear();
	auto gather = [&](const std::vector<ColorObject> &objects) {
		for (const ColorObject &object : objects) {
			if (object.type != ColorObject::Type::Picture || object.picture.empty()) continue;
			if (m_state.colorPictures.count(object.picture)) continue;
			bool isResource = false;
			QImage image = resolveColorPicture(object, &isResource);
			if (!isResource && !image.isNull()) m_state.colorPictures[object.picture] = image;
		}
	};
	if (auto it = m_stack->colorBackgrounds.find(bgId); it != m_stack->colorBackgrounds.end())
		gather(it->second);
	gather(m_state.colorBackgroundPreviews);
	if (auto it = m_stack->colorCards.find(cardId); it != m_stack->colorCards.end())
		gather(it->second);
	gather(m_state.colorCardPreviews);
}

void ZacCardWindow::refresh() {
	syncColorState();
	m_view->refresh();
}

void ZacCardWindow::goToCard(int index, bool remember, bool closePrevious) {
	if (index < 0 || index >= int(m_stack->cards.size()) || index == m_current) {
		m_visualEffects.clear();
		return;
	}
	if (m_view) {
		m_view->commitFieldEdit();
	}
	const std::vector<VisualEffect> effects = std::move(m_visualEffects);
	m_visualEffects.clear();
	QImage oldImage;
	if (!effects.empty() && m_view) oldImage = m_renderer.render(m_current, m_state);
	const bool messages = !m_engine.messagesLocked();
	const int fromBg = card().backgroundId;
	const int toBg = m_stack->cards[size_t(index)].backgroundId;
	if (messages && closePrevious) {
		sendMessage(thisCard(), "closeCard", {}, true);
		if (fromBg != toBg) sendMessage(thisCard(), "closeBackground", {}, true);
	}
	if (remember) {
		m_history.push_back(card().id);
		if (m_history.size() > 100) m_history.erase(m_history.begin());
		m_forward.clear();
	}
	m_current = index;
	m_addColorTarget = ObjectRef();
	m_addColorObject = {};
	updateAddColorPalette();
	m_state.pressedPart = 0;
	m_state.selectedPart = 0;
	m_state.selectedFieldPart = 0;
	m_state.selectedFieldBackground = false;
	m_state.selectionLineFrom = 0;
	m_state.selectionLineTo = 0;
	m_state.fieldScroll.clear();
	m_state.externalOverlay = QImage();
	if (!m_group.empty() || m_groupSelecting) {
		m_group.clear();
		m_groupSelecting = false;
		updateGroupPalette();
	}
	refresh();
	if (messages) {
		if (fromBg != toBg) sendMessage(thisCard(), "openBackground", {}, true);
		sendMessage(thisCard(), "openCard", {}, true);
	}
	if (!effects.empty() && m_view && !oldImage.isNull()) {
		const QImage newImage = m_renderer.render(m_current, m_state);
		m_view->playVisualEffects(effects, oldImage, newImage);
	}
	updateMenus();
}

Result ZacCardWindow::sendMessage(const ObjectRef &target, const std::string &message,
		const std::vector<std::string> &args, bool system) {
	if (!scriptsEnabled) {
		return Result{};
	}
	/* Apple's Color Tools installer copies buttons and edits Home's script
	 * with authoring menu commands.  Do the same job natively. */
	if (message == "mouseUp" && shortStackName().compare("Color Tools", Qt::CaseInsensitive) == 0
			&& card().name == "install XCMD" && target.kind == ObjectRef::Kind::Button) {
		const Part *part = findPart(target);
		if (part && part->id == 18) {
			installColorTools(part->name != "Remove");
			sendMessage(thisCard(), "openCard", {}, true);
			return Result{};
		}
	}
	Result r = m_engine.send(target, message, args);
	if (!r.ok) {
		/* Old stacks often have a broken handler on the opening or closing
		 * message path. Don't block the window with an alert for those;
		 * a button the person clicked still reports its errors. */
		reportError(r, system);
	}
	refresh();
	return r;
}

Result ZacCardWindow::runMessageBox(const std::string &line) {
	Result r = m_engine.runMessageBox(line);
	if (!r.ok) reportError(r);
	refresh();
	return r;
}

void ZacCardWindow::reportError(const Result &r, bool quiet) {
	QString where;
	if (!r.errorObject.empty()) {
		where = QString("\n\nIn %1, line %2.").arg(toQString(r.errorObject)).arg(r.errorLine);
	}
	const QString message = toQString(r.error) + where;
	if (quiet) {
		qWarning().noquote() << message;
		return;
	}
	Alert::ask(message, "OK", QString());
}

ObjectRef ZacCardWindow::partRef(const Part &part, bool background) const {
	ObjectRef r;
	r.kind = part.isButton ? ObjectRef::Kind::Button : ObjectRef::Kind::Field;
	r.backgroundPart = background;
	r.layerId = background ? card().backgroundId : card().id;
	r.partId = part.id;
	r.cardId = card().id;
	return r;
}

void ZacCardWindow::setClickLocation(const ObjectRef &part, QPoint at) {
	m_clickPart = part;
	m_clickAt = at;
}

void ZacCardWindow::setClickPoint(QPoint at) {
	m_clickPart = ObjectRef();
	m_clickAt = at;
}

void ZacCardWindow::clickPosition(int &h, int &v) {
	h = m_clickAt.x();
	v = m_clickAt.y();
}

static bool paintOrSelectionTool(Tool tool) {
	return tool != Tool::Browse && tool != Tool::Button && tool != Tool::Field;
}

std::string ZacCardWindow::exportPaint(const std::string &fileName) {
	if (!paintOrSelectionTool(tool())) {
		return "Choose a paint tool before exporting paint.";
	}
	const QString path = resolveTextFile(toQString(fileName), true);
	if (path.isEmpty()) return "Can't create that file.";
	QImage image;
	if (m_state.editBackground) {
		Stack copy = *m_stack;
		Card &backgroundCard = copy.cards[size_t(m_current)];
		backgroundCard.parts.clear();
		backgroundCard.contents.clear();
		backgroundCard.bitmapId = 0;
		backgroundCard.showPict = false;
		CardRenderer renderer(copy);
		image = renderer.render(m_current, m_state);
	} else {
		image = m_renderer.render(m_current, m_state);
	}
	Bytes out(512 + 72 * 720, 0);
	out[3] = 2; /* MacPaint 2.0 */
	const int width = std::min(576, image.width());
	const int height = std::min(720, image.height());
	for (int y = 0; y < height; y++) {
		for (int x = 0; x < width; x++) {
			if (qGray(image.pixel(x, y)) < 128) {
				out[size_t(512 + y * 72 + x / 8)] |= uint8_t(0x80 >> (x & 7));
			}
		}
	}
	QSaveFile file(path);
	if (!file.open(QIODevice::WriteOnly)
			|| file.write(reinterpret_cast<const char *>(out.data()), qint64(out.size()))
				!= qint64(out.size())
			|| !file.commit()) {
		return "Error writing to file \"" + fileName + "\".";
	}
	return {};
}

std::string ZacCardWindow::importPaint(const std::string &fileName) {
	if (!paintOrSelectionTool(tool())) {
		return "Choose a paint tool before importing paint.";
	}
	const QString path = resolveTextFile(toQString(fileName), false);
	if (path.isEmpty()) return "File not found.";
	QFile file(path);
	if (!file.open(QIODevice::ReadOnly)) return "Can't open that file.";
	QString error;
	if (!m_view || !m_view->importMacPaint(file.readAll(), error)) {
		return fromQString(error.isEmpty() ? QString("Bad data in MacPaint file.") : error);
	}
	return {};
}

void ZacCardWindow::dial(const std::string &number, bool modem,
		const std::string &modemCommands) {
	(void)modemCommands;
	if (modem) return; /* no serial modem backend; accepted without a dialer */
	constexpr double kRate = 44100.0;
	constexpr double kPi = 3.14159265358979323846;
	static const double low[] = { 697.0, 770.0, 852.0, 941.0 };
	static const double high[] = { 1209.0, 1336.0, 1477.0, 1633.0 };
	Bytes pcm;
	const auto tone = [&](double f1, double f2) {
		const size_t n = size_t(kRate * 0.08);
		for (size_t i = 0; i < n; i++) {
			const double t = double(i) / kRate;
			const double sample = 0.22 * (std::sin(2.0 * kPi * f1 * t)
				+ std::sin(2.0 * kPi * f2 * t));
			const int16_t value = int16_t(std::clamp(sample, -1.0, 1.0) * 32767.0);
			for (int channel = 0; channel < 2; channel++) {
				pcm.push_back(uint8_t(value & 0xFF));
				pcm.push_back(uint8_t((value >> 8) & 0xFF));
			}
		}
		pcm.resize(pcm.size() + size_t(kRate * 0.06) * 4, 0);
	};
	for (char ch : number) {
		int row = -1, col = -1;
		switch (ch) {
		case '1': row = 0; col = 0; break;
		case '2': row = 0; col = 1; break;
		case '3': row = 0; col = 2; break;
		case '4': row = 1; col = 0; break;
		case '5': row = 1; col = 1; break;
		case '6': row = 1; col = 2; break;
		case '7': row = 2; col = 0; break;
		case '8': row = 2; col = 1; break;
		case '9': row = 2; col = 2; break;
		case '*': row = 3; col = 0; break;
		case '0': row = 3; col = 1; break;
		case '#': row = 3; col = 2; break;
		case 'A': case 'a': row = 0; col = 3; break;
		case 'B': case 'b': row = 1; col = 3; break;
		case 'C': case 'c': row = 2; col = 3; break;
		case 'D': case 'd': row = 3; col = 3; break;
		default: break;
		}
		if (row >= 0 && col >= 0) tone(low[row], high[col]);
	}
	if (pcm.empty()) return;
	if (!m_audio) m_audio = std::make_unique<AudioOutput>();
	m_audio->push(pcm);
}

void ZacCardWindow::flash(int times) {
	if (m_view) m_view->flash(times);
}

void ZacCardWindow::setVisualEffects(const std::vector<VisualEffect> &effects) {
	m_visualEffects = effects;
}

bool ZacCardWindow::paintProperty(const std::string &rawName, std::string &value) {
	const std::string name = lowerAscii(rawName);
	if (name == "pattern") value = std::to_string(m_state.pattern);
	else if (name == "brush") value = std::to_string(m_state.brush);
	else if (name == "linesize") value = std::to_string(m_state.lineSize);
	else if (name == "filled") value = m_state.filled ? "true" : "false";
	else if (name == "centered") value = m_state.centered ? "true" : "false";
	else if (name == "grid") value = m_state.grid ? "true" : "false";
	else if (name == "multiple") value = m_state.multiple ? "true" : "false";
	else if (name == "multispace") value = std::to_string(m_state.multiSpace);
	else if (name == "polysides") value = std::to_string(m_state.polySides);
	else if (name == "dragspeed") value = std::to_string(m_state.dragSpeed);
	else if (name == "textfont") value = m_state.textFont;
	else if (name == "textsize") value = std::to_string(m_state.textSize);
	else if (name == "textstyle") value = styleString(m_state.textStyle);
	else if (name == "textalign") value = kAlign[int(m_state.textAlign)];
	else if (name == "textheight") value = std::to_string(m_state.textHeight);
	else return false;
	return true;
}

bool ZacCardWindow::setPaintProperty(const std::string &rawName, const std::string &value) {
	const std::string name = lowerAscii(rawName);
	double n = 0;
	const bool numeric = toNumber(value, n);
	if (name == "pattern") {
		if (numeric) m_state.pattern = std::clamp(int(n), 1, 40);
	} else if (name == "brush") {
		if (numeric) m_state.brush = std::clamp(int(n), 1, 32);
	} else if (name == "linesize") {
		if (numeric) m_state.lineSize = std::clamp(int(n), 1, 8);
	} else if (name == "multispace") {
		if (numeric) m_state.multiSpace = std::clamp(int(n), 1, 100);
	} else if (name == "polysides") {
		if (numeric) {
			const int sides = int(n);
			m_state.polySides = sides == 0 ? 0 : std::clamp(sides, 3, 50);
		}
	} else if (name == "dragspeed") {
		if (numeric) m_state.dragSpeed = std::max(0, int(n));
	} else if (name == "textfont") {
		m_state.textFont = value;
	} else if (name == "textsize") {
		if (numeric) m_state.textSize = std::clamp(int(n), 1, 127);
	} else if (name == "textstyle") {
		m_state.textStyle = parseStyleBits(value);
	} else if (name == "textalign") {
		const std::string l = lowerAscii(value);
		if (l == "left") m_state.textAlign = Align::Left;
		else if (l == "center") m_state.textAlign = Align::Center;
		else if (l == "right") m_state.textAlign = Align::Right;
	} else if (name == "textheight") {
		if (numeric) m_state.textHeight = std::max(m_state.textSize, int(n));
	} else if (name == "filled") {
		bool b = false;
		if (parseBool(value, b)) m_state.filled = b;
	} else if (name == "centered") {
		bool b = false;
		if (parseBool(value, b)) m_state.centered = b;
	} else if (name == "grid") {
		bool b = false;
		if (parseBool(value, b)) m_state.grid = b;
	} else if (name == "multiple") {
		bool b = false;
		if (parseBool(value, b)) m_state.multiple = b;
	} else {
		return false;
	}
	refresh();
	return true;
}

void ZacCardWindow::resetPaintProperties() {
	m_state.pattern = 12;
	m_state.brush = 8;
	m_state.lineSize = 1;
	m_state.filled = false;
	m_state.centered = false;
	m_state.grid = false;
	m_state.multiple = false;
	m_state.multiSpace = 1;
	m_state.polySides = 4;
	m_state.dragSpeed = 0;
	m_state.textFont = "Geneva";
	m_state.textSize = 12;
	m_state.textStyle = 0;
	m_state.textAlign = Align::Left;
	m_state.textHeight = 16;
	refresh();
}

void ZacCardWindow::triggerMenuShortcut(const std::string &key) {
	if (key.empty()) return;
	const QKeySequence wanted(QString("Ctrl+") + QString::fromStdString(key).toUpper());
	std::function<bool(QMenu *)> triggerMenu = [&](QMenu *menu) {
		for (QAction *action : menu->actions()) {
			if (action->isSeparator() || !action->isEnabled()) continue;
			if (action->menu() && triggerMenu(action->menu())) return true;
			if (!action->shortcut().isEmpty() && action->shortcut() == wanted) {
				action->trigger();
				return true;
			}
		}
		return false;
	};
	for (QAction *action : menuBar()->actions()) {
		if (action->menu() && triggerMenu(action->menu())) break;
	}
}

void ZacCardWindow::typeText(const std::string &text, bool commandKey) {
	if (commandKey) {
		if (text.empty()) return;
		const std::string key = text.substr(0, 1);
		const Result r = sendMessage(thisCard(), "commandKeyDown", { key });
		if (r.ok && r.handled) return;
		triggerMenuShortcut(key);
		return;
	}
	if (tool() == Tool::Text && m_view && m_view->paintTextActive()) {
		m_view->typePaintText(text);
		return;
	}
	if (m_view) m_view->typeIntoEditor(text);
}

void ZacCardWindow::keyCommand(const std::string &command, const std::string &arg) {
	const std::string value = trimmedAscii(arg);
	const std::string lower = lowerAscii(value);
	if (command == "commandkeydown") {
		if (value.empty()) return;
		const std::string key = value.substr(0, 1);
		const Result r = sendMessage(thisCard(), "commandKeyDown", { key });
		if (r.ok && r.handled) return;
		triggerMenuShortcut(key);
		return;
	}
	if (command == "controlkey") {
		sendMessage(thisCard(), "controlKey", { value });
		return;
	}
	if (command == "functionkey") {
		const int keyNumber = std::atoi(value.c_str());
		static const char *const letters[] = { "", "Z", "X", "C", "V" };
		if (keyNumber >= 1 && keyNumber <= 4) triggerMenuShortcut(letters[keyNumber]);
		return;
	}
	if (command == "arrowkey") {
		const Result r = sendMessage(thisCard(), "arrowKey", { lower });
		if (r.ok && r.handled) return;
		const int count = int(m_stack->cards.size());
		if (count <= 0) return;
		if (lower == "left") goToCard((m_current + count - 1) % count);
		else if (lower == "right") goToCard((m_current + 1) % count);
		else if (lower == "down") goBack();
		else if (lower == "up") goForth();
		return;
	}
	if (command == "keydown") {
		const Result r = sendMessage(thisCard(), "keyDown", { value });
		if (r.ok && r.handled) return;
		if (m_view && m_view->editingField()) {
			m_view->typeIntoEditor(value);
			return;
		}
		if (MessageBox::instance()->isVisible()) {
			setMessageBox(messageBox() + value);
			showMessageBox(true);
		}
		return;
	}
	if (command == "enterinfield") {
		if (m_view && m_view->editingField()) m_view->commitFieldEdit();
		return;
	}
	if (command == "returninfield") {
		if (m_view && m_view->editingField()) m_view->typeIntoEditor("\r");
		return;
	}
	if (command == "enterkey" || command == "returnkey") {
		if (m_view && m_view->editingField()) {
			m_view->commitFieldEdit();
			return;
		}
		const QString text = MessageBox::instance()->text().trimmed();
		if (!text.isEmpty() && text.compare(QString::fromStdString(command), Qt::CaseInsensitive) != 0) {
			const Result r = m_engine.sendTextMessage(fromQString(text));
			if (!r.ok) reportError(r);
		}
		return;
	}
	if (command == "tabkey") {
		if (m_view) m_view->tabFieldEdit();
		return;
	}
}

void ZacCardWindow::drag(int fromH, int fromV, int toH, int toV, bool shiftKey,
		bool optionKey, bool commandKey) {
	if (!m_view) return;
	Qt::KeyboardModifiers modifiers = Qt::NoModifier;
	if (shiftKey) modifiers |= Qt::ShiftModifier;
	if (optionKey) modifiers |= Qt::AltModifier;
	if (commandKey) modifiers |= Qt::ControlModifier;
	const QPoint from(fromH, fromV), to(toH, toV);
	const int dx = to.x() - from.x(), dy = to.y() - from.y();
	const int steps = std::clamp(std::max(std::abs(dx), std::abs(dy)), 1, 512);
	const double distance = std::hypot(double(dx), double(dy));
	const Tool dragTool = tool();
	const bool throttle = m_state.dragSpeed > 0 && dragTool != Tool::Bucket && dragTool != Tool::Text;
	const int durationMs = throttle
		? int(std::min(5000.0, distance * 1000.0 / double(m_state.dragSpeed))) : 0;
	m_syntheticModifiers = modifiers;
	QMouseEvent press(QEvent::MouseButtonPress, QPointF(from), QPointF(m_view->mapToGlobal(from)),
		Qt::LeftButton, Qt::LeftButton, modifiers);
	QApplication::sendEvent(m_view, &press);
	QElapsedTimer timer;
	timer.start();
	for (int i = 1; i <= steps; i++) {
		const QPoint at = from + (to - from) * i / steps;
		if (durationMs > 0) {
			const int target = durationMs * i / steps;
			while (timer.elapsed() < target) {
				std::this_thread::sleep_for(std::chrono::milliseconds(1));
				QApplication::processEvents(QEventLoop::AllEvents, 2);
			}
		}
		QMouseEvent move(QEvent::MouseMove, QPointF(at), QPointF(m_view->mapToGlobal(at)),
			Qt::NoButton, Qt::LeftButton, modifiers);
		QApplication::sendEvent(m_view, &move);
	}
	if (durationMs > 0) {
		while (timer.elapsed() < durationMs) {
			std::this_thread::sleep_for(std::chrono::milliseconds(1));
			QApplication::processEvents(QEventLoop::AllEvents, 2);
		}
	}
	QMouseEvent release(QEvent::MouseButtonRelease, QPointF(to), QPointF(m_view->mapToGlobal(to)),
		Qt::LeftButton, Qt::NoButton, modifiers);
	QApplication::sendEvent(m_view, &release);
	m_syntheticModifiers = Qt::NoModifier;
}

bool ZacCardWindow::clickAt(int h, int v) {
	if (!m_view) return false;
	const Tool current = tool();
	if (current == Tool::Pencil || current == Tool::Brush || current == Tool::Eraser
			|| current == Tool::Spray || current == Tool::Line || current == Tool::Curve
			|| current == Tool::Rectangle || current == Tool::RoundRect || current == Tool::Oval
			|| current == Tool::Bucket || current == Tool::Text || current == Tool::RegularPolygon
			|| current == Tool::Polygon) {
		const QPoint pos(h, v);
		QMouseEvent press(QEvent::MouseButtonPress, QPointF(pos), QPointF(m_view->mapToGlobal(pos)),
			Qt::LeftButton, Qt::LeftButton, m_syntheticModifiers);
		QApplication::sendEvent(m_view, &press);
		QMouseEvent release(QEvent::MouseButtonRelease, QPointF(pos), QPointF(m_view->mapToGlobal(pos)),
			Qt::LeftButton, Qt::NoButton, m_syntheticModifiers);
		QApplication::sendEvent(m_view, &release);
		return true;
	}
	bool backgroundPart = false;
	const Part *part = m_view->partAt(QPoint(h, v), backgroundPart);
	if (!part) return false;
	if (!part->isButton) {
		if (tool() == Tool::Browse && m_view->beginFieldEditAt(QPoint(h, v))) return true;
		return false;
	}
	if (!part->enabled) return false;
	const ObjectRef ref = partRef(*part, backgroundPart);
	const int cardId = card().id;
	sendMessage(ref, "mouseDown");
	/* The mouseDown script may have changed cards or removed the button. */
	if (card().id != cardId || !findPart(ref)) return true;
	sendMessage(ref, "mouseUp");
	return true;
}

std::string ZacCardWindow::selectWordAt(int h, int v, ObjectRef &part) {
	if (!m_view) return {};
	const QPoint pos(h, v);
	bool background = false;
	const Part *field = m_view->partAt(pos, background);
	if (!field || field->isButton) return {};
	const auto scrollIt = m_state.fieldScroll.find({ background, field->id });
	const int scroll = scrollIt == m_state.fieldScroll.end() ? 0 : scrollIt->second;
	std::string word;
	int lineNumber = 0, charStart = 0, charEnd = 0;
	if (!m_renderer.wordAtPoint(card(), *field, background, h, v, scroll, word, lineNumber,
			charStart, charEnd)) {
		return {};
	}
	part = partRef(*field, background);
	(void)lineNumber;
	(void)charStart;
	(void)charEnd;
	return word;
}

void ZacCardWindow::selectFieldRange(const ObjectRef &part, int start, int end) {
	if (!part.valid()) {
		if (m_view && m_view->editingField()) m_view->commitFieldEdit();
		return;
	}
	if (part.stackWindow != 0 && part.stackWindow != m_windowId) {
		for (ZacCardWindow *w : s_windows) {
			if (w->m_windowId == part.stackWindow) {
				ObjectRef local = part;
				local.stackWindow = 0;
				w->selectFieldRange(local, start, end);
				return;
			}
		}
		return;
	}
	m_fieldSelection[{ part.backgroundPart, part.partId }] = { start, end };
	if (m_view && (part.kind == ObjectRef::Kind::Field || part.kind == ObjectRef::Kind::Button)) {
		m_view->selectFieldRange(part.backgroundPart, part.partId, start, end);
	}
}

bool ZacCardWindow::deletePart(const ObjectRef &part, std::string &error) {
	if (part.stackWindow != 0 && part.stackWindow != m_windowId) {
		for (ZacCardWindow *w : s_windows) {
			if (w->m_windowId != part.stackWindow) continue;
			ObjectRef local = part;
			local.stackWindow = 0;
			return w->deletePart(local, error);
		}
		error = "No such stack.";
		return false;
	}
	if (part.kind != ObjectRef::Kind::Button && part.kind != ObjectRef::Kind::Field) {
		error = "Only buttons and fields can be deleted.";
		return false;
	}
	/* HyperCard only deletes parts on the current card.  The part's owner
	 * can be another card or background named through an object expression;
	 * that is a quiet no-op, not an error. */
	const int expectedLayer = part.backgroundPart ? card().backgroundId : card().id;
	if (part.layerId != expectedLayer) return true;
	Layer *layer = nullptr;
	Part *found = findPart(part, &layer);
	if (!found || !layer) {
		error = "No such part.";
		return false;
	}
	const bool isButton = found->isButton;
	const int id = found->id;
	/* The deleteButton/deleteField message goes to the part just before it
	 * disappears; trapping it can't cancel the deletion (HyperCard Script
	 * Language Guide, chapter 8). */
	sendMessage(partRef(*found, part.backgroundPart), isButton ? "deleteButton" : "deleteField", {}, true);
	layer = nullptr;
	found = findPart(part, &layer);
	if (!found || !layer) return true; /* a handler deleted it first */
	beginUndo(isButton ? "Delete Button" : "Delete Field");
	erasePart(*m_stack, *layer, id, part.backgroundPart);
	if (m_state.selectedPart == id && m_state.selectedOnBackground == part.backgroundPart) {
		m_state.selectedPart = 0;
	}
	if (m_state.selectedFieldPart == id && m_state.selectedFieldBackground == part.backgroundPart) {
		m_state.selectedFieldPart = 0;
	}
	if (m_view) m_view->closeFieldEditor(part.backgroundPart, id);
	touch();
	refresh();
	return true;
}

void ZacCardWindow::selectPart(const ObjectRef &part) {
	if (part.stackWindow != 0 && part.stackWindow != m_windowId) {
		for (ZacCardWindow *w : s_windows) {
			if (w->m_windowId == part.stackWindow) {
				ObjectRef local = part;
				local.stackWindow = 0;
				w->selectPart(local);
				return;
			}
		}
		return;
	}
	if (part.kind != ObjectRef::Kind::Button && part.kind != ObjectRef::Kind::Field) return;
	m_state.selectedPart = part.partId;
	m_state.selectedOnBackground = part.backgroundPart;
	refresh();
}

bool ZacCardWindow::preserveSelectionOnEmpty(const ObjectRef &part) {
	Part *found = findPart(part);
	if (!found) return false;
	if (found->isButton) return found->style == PartStyle::Popup;
	return found->autoSelect && found->lockText;
}

bool ZacCardWindow::selectPartLine(const ObjectRef &part, int lineFrom, int lineTo) {
	if (part.stackWindow != 0 && part.stackWindow != m_windowId) {
		for (ZacCardWindow *w : s_windows) {
			if (w->m_windowId != part.stackWindow) continue;
			ObjectRef local = part;
			local.stackWindow = 0;
			return w->selectPartLine(local, lineFrom, lineTo);
		}
		return true;
	}
	Part *found = findPart(part);
	if (!found || !found->isButton || found->style != PartStyle::Popup) return true;
	const PartContent *content = partText(*m_stack, card(), *found, part.backgroundPart);
	const std::string text = content ? content->text : std::string();
	int lines = 1;
	for (char c : text) if (c == '\r') lines++;
	if (text.empty()) lines = 0;
	if (lineFrom < 1 || lineFrom > lines) return true;
	(void)lineTo; /* a popup button has one selected line */
	found->selectedLine = lineFrom;
	touch();
	refresh();
	return true;
}

void ZacCardWindow::selectionChanged(const ObjectRef &part, int lineFrom, int lineTo) {
	if (!part.valid() || (part.kind != ObjectRef::Kind::Field && part.kind != ObjectRef::Kind::Button)) {
		m_state.selectedFieldPart = 0;
		m_state.selectedFieldBackground = false;
		m_state.selectionLineFrom = 0;
		m_state.selectionLineTo = 0;
		refresh();
		return;
	}
	Part *field = findPart(part);
	m_state.selectedFieldPart = part.partId;
	m_state.selectedFieldBackground = part.backgroundPart;
	m_state.selectionLineFrom = lineFrom;
	m_state.selectionLineTo = std::max(lineFrom, lineTo);
	if (field && !field->isButton && lineFrom > 0) {
		const int lineHeight = m_renderer.fieldLineHeight(card(), *field, part.backgroundPart);
		const QRect textRect = CardRenderer::fieldTextRect(*field);
		const int visibleLines = std::max(1, textRect.height() / std::max(lineHeight, 1));
		if (textRect.height() > 0 && visibleLines < 10000) {
			int &scroll = m_state.fieldScroll[{ part.backgroundPart, field->id }];
			const int currentLine = scroll / std::max(lineHeight, 1) + 1;
			if (lineFrom < currentLine || lineFrom >= currentLine + visibleLines) {
				scroll = std::max(0, lineFrom - visibleLines / 2) * std::max(lineHeight, 1);
			}
		}
	}
	refresh();
}

void ZacCardWindow::playSound(const std::string &rawName) {
	const std::string name = trimmedAscii(rawName);
	if (name.empty()) return;
	/* A stack's own resources win; after that the stacks in use and other
	 * open stacks (HyperCard searched the current stack, stacks in use and
	 * Home). */
	const auto findSound = [&](ZacCardWindow *w) -> const Resource * {
		if (!w || !w->m_stack) return nullptr;
		const Resource *found = w->m_stack->resources.findNamed(fourCC("snd "), name);
		if (!found) {
			double number = 0;
			if (toNumber(name, number)) {
				found = w->m_stack->resources.find(fourCC("snd "), int(number));
			}
		}
		return found;
	};
	const Resource *resource = findSound(this);
	if (!resource) {
		std::vector<ZacCardWindow *> candidates;
		for (ZacCardWindow *w : s_inUse) candidates.push_back(w);
		for (ZacCardWindow *w : s_windows) candidates.push_back(w);
		for (ZacCardWindow *w : candidates) {
			if (w == this) continue;
			resource = findSound(w);
			if (resource) break;
		}
	}
	if (!resource) return;
	DecodedSndResource sound;
	if (!decodeSndResource(resource->data, sound) || sound.samples.empty()) return;
	const double rate = sound.rateHz ? double(sound.rateHz) : 22254.0;
	const size_t frames = std::max<size_t>(1, size_t(std::llround(double(sound.samples.size()) * 44100.0 / rate)));
	Bytes pcm;
	pcm.reserve(frames * 4);
	for (size_t i = 0; i < frames; i++) {
		const double source = double(i) * rate / 44100.0;
		size_t a = size_t(source);
		if (a >= sound.samples.size()) a = sound.samples.size() - 1;
		const size_t b = std::min(a + 1, sound.samples.size() - 1);
		const double fraction = source - std::floor(source);
		const double va = (double(sound.samples[a]) - 128.0) / 128.0;
		const double vb = (double(sound.samples[b]) - 128.0) / 128.0;
		const int sample = std::clamp(int(std::lround((va + (vb - va) * fraction) * 28000.0)), -32768, 32767);
		const uint16_t word = uint16_t(int16_t(sample));
		pcm.push_back(uint8_t(word & 0xFF));
		pcm.push_back(uint8_t(word >> 8));
		pcm.push_back(uint8_t(word & 0xFF));
		pcm.push_back(uint8_t(word >> 8));
	}
	if (!m_audio) m_audio = std::make_unique<AudioOutput>();
	m_audio->push(pcm);
}

void ZacCardWindow::stopSound() {
	if (m_audio) m_audio->flush();
}

std::string ZacCardWindow::clickField() {
	if (!m_clickPart.valid()) return {};
	return std::string(m_clickPart.backgroundPart ? "bkgnd field" : "card field")
		+ " id " + std::to_string(m_clickPart.partId);
}

/* The line number under the press, from the field's text rectangle and
 * line height.  Turn it into the chunk expression HyperCard returns. */
static int clickedLine(const Part &part, bool background, int y,
		const std::map<std::pair<bool, int>, int> &scrolls) {
	const QRect textRect = CardRenderer::fieldTextRect(part);
	int lineHeight = part.lineHeight;
	if (lineHeight <= 0) lineHeight = part.textSize + 4;
	auto it = scrolls.find({ background, part.id });
	const int scroll = it == scrolls.end() ? 0 : it->second;
	const int line = (y - textRect.top() + scroll) / std::max(lineHeight, 1) + 1;
	return std::max(line, 1);
}

std::string ZacCardWindow::clickLine() {
	if (!m_clickPart.valid()) return {};
	const Part *p = findPart(m_clickPart);
	if (!p) return {};
	const std::string field = clickField();
	const int line = clickedLine(*p, m_clickPart.backgroundPart, m_clickAt.y(), m_state.fieldScroll);
	return "line " + std::to_string(line) + " of " + field;
}

std::string ZacCardWindow::clickText() {
	const std::string chunk = clickLine();
	if (chunk.empty()) return {};
	const std::string text = this->text(m_clickPart);
	const size_t at = chunk.find("line ");
	const int line = at == std::string::npos ? 1 : std::atoi(chunk.c_str() + at + 5);
	size_t start = 0;
	for (int n = 1; n < line && start < text.size(); n++) {
		const size_t end = text.find('\r', start);
		if (end == std::string::npos) return {};
		start = end + 1;
	}
	const size_t end = text.find('\r', start);
	return text.substr(start, end == std::string::npos ? std::string::npos : end - start);
}

std::string ZacCardWindow::clickChunk() {
	const std::string line = clickText();
	const std::string expr = clickLine();
	if (expr.empty()) return {};
	return "char 1 to " + std::to_string(line.size()) + " of " + expr;
}

const Card &ZacCardWindow::cardForRef(const ObjectRef &ref) const {
	if (ref.cardId) {
		const int i = m_stack->cardIndexById(ref.cardId);
		if (i >= 0) return m_stack->cards[size_t(i)];
	}
	return card();
}

Card &ZacCardWindow::cardForRef(const ObjectRef &ref) {
	if (ref.cardId) {
		const int i = m_stack->cardIndexById(ref.cardId);
		if (i >= 0) return m_stack->cards[size_t(i)];
	}
	return card();
}

Part *ZacCardWindow::findPart(const ObjectRef &ref, Layer **layerOut) {
	Layer *layer = nullptr;
	if (ref.backgroundPart) {
		layer = m_stack->background(ref.layerId);
	} else {
		const int i = m_stack->cardIndexById(ref.layerId);
		if (i >= 0) layer = &m_stack->cards[size_t(i)];
	}
	if (!layer) return nullptr;
	if (layerOut) *layerOut = layer;
	for (Part &p : layer->parts) {
		if (p.id == ref.partId) return &p;
	}
	return nullptr;
}

/* ---- hypertalk::Host ---- */

ObjectRef ZacCardWindow::parent(const ObjectRef &o) {
	if (o.stackWindow != 0 && o.stackWindow != m_windowId) {
		for (ZacCardWindow *w : s_windows) {
			if (w->m_windowId != o.stackWindow) continue;
			ObjectRef local = o;
			local.stackWindow = 0;
			ObjectRef p = w->parent(local);
			if (p.valid()) p.stackWindow = o.stackWindow;
			return p;
		}
		return {};
	}
	switch (o.kind) {
	case ObjectRef::Kind::Button:
	case ObjectRef::Kind::Field:
		return thisCard();
	case ObjectRef::Kind::Card: {
		const int i = m_stack->cardIndexById(o.layerId);
		const int bg = i >= 0 ? m_stack->cards[size_t(i)].backgroundId : card().backgroundId;
		return ObjectRef{ ObjectRef::Kind::Background, false, bg, 0 };
	}
	case ObjectRef::Kind::Background:
		return ObjectRef{ ObjectRef::Kind::Stack };
	default:
		return {};
	}
}

std::string ZacCardWindow::script(const ObjectRef &o) {
	if (o.stackWindow != 0 && o.stackWindow != m_windowId) {
		for (ZacCardWindow *w : s_windows) {
			if (w->m_windowId == o.stackWindow) {
				ObjectRef local = o;
				local.stackWindow = 0;
				return w->script(local);
			}
		}
		return {};
	}
	switch (o.kind) {
	case ObjectRef::Kind::Button:
	case ObjectRef::Kind::Field: {
		const Part *p = findPart(o);
		return p ? p->script : std::string();
	}
	case ObjectRef::Kind::Card: {
		const int i = m_stack->cardIndexById(o.layerId);
		return i >= 0 ? m_stack->cards[size_t(i)].script : std::string();
	}
	case ObjectRef::Kind::Background: {
		const Background *bg = m_stack->background(o.layerId);
		return bg ? bg->script : std::string();
	}
	case ObjectRef::Kind::Stack:
		return m_stack->script;
	default:
		return {};
	}
}

ObjectRef ZacCardWindow::thisCard() {
	return ObjectRef{ ObjectRef::Kind::Card, false, card().id, 0 };
}

bool ZacCardWindow::resolve(const ObjectSpec &spec, ObjectRef &out) {
	ObjectRef owner;
	const bool hasOwner = spec.owner && resolve(*spec.owner, owner);
	if (spec.owner && !hasOwner) {
		return false;
	}
	return resolveIn(spec, hasOwner ? &owner : nullptr, out);
}

/* Resolve one object in the context of its owner.  HyperCard's object
 * expressions chain through the container: "bg fld "Paths" of cd "Stacks""
 * names the field on that card's background (handbook page 400). */
bool ZacCardWindow::resolveIn(const ObjectSpec &spec, const ObjectRef *owner, ObjectRef &out) {
	/* "go to card "General Button" of stack "Home"": resolve cards in
	 * another open stack window so Pyramids can move between its Wonder
	 * menu stack and the custom Home stack holding the map helpers. */
	if (owner && owner->stackWindow && owner->stackWindow != m_windowId) {
		ZacCardWindow *target = nullptr;
		for (ZacCardWindow *w : s_windows) {
			if (w->m_windowId == owner->stackWindow) target = w;
		}
		if (!target) return false;
		if (target->resolveIn(spec, owner, out)) {
			out.stackWindow = target->m_windowId;
			return true;
		}
		return false;
	}
	static std::mt19937 rng(std::random_device{}());
	const auto pick = [&](int count, int current, int &index) {
		if (count <= 0) return false;
		double n = 0;
		switch (spec.by) {
		case ObjectSpec::By::This: index = current; break;
		case ObjectSpec::By::Next: index = (current + 1) % count; break;
		case ObjectSpec::By::Prev: index = (current + count - 1) % count; break;
		case ObjectSpec::By::First: index = 0; break;
		case ObjectSpec::By::Last: index = count - 1; break;
		case ObjectSpec::By::Middle: index = count / 2; break;
		case ObjectSpec::By::Any: index = int(rng() % unsigned(count)); break;
		case ObjectSpec::By::Number:
			if (!toNumber(spec.value, n)) return false;
			index = int(n) - 1;
			break;
		default: return false;
		}
		return index >= 0 && index < count;
	};
	const auto sameName = [](const std::string &a, const std::string &b) { return lowerAscii(a) == lowerAscii(b); };
	const auto sameId = [](const std::string &value, int id) {
		double number = 0;
		return (toNumber(value, number) && number == double(id)) || std::to_string(id) == value;
	};
	using Type = ObjectSpec::Type;
	switch (spec.type) {
	case Type::Stack:
		if (owner) return false;
		if (spec.by == ObjectSpec::By::This
				|| (spec.by == ObjectSpec::By::Name &&
					(sameName(spec.value, fromQString(shortStackName())) ||
					 sameName(spec.value, fromQString(stackName())) ||
					 sameName(spec.value, macPath(m_path))))) {
			out = ObjectRef{ ObjectRef::Kind::Stack };
			return true;
		}
		if (spec.by == ObjectSpec::By::Name) {
			const QString wanted = toQString(spec.value);
			for (ZacCardWindow *w : s_windows) {
				if (w == this) continue;
				if (w->shortStackName().compare(wanted, Qt::CaseInsensitive) == 0
						|| w->stackName().compare(wanted, Qt::CaseInsensitive) == 0) {
					out = ObjectRef{ ObjectRef::Kind::Stack };
					out.stackWindow = w->m_windowId;
					return true;
				}
			}
			const QString path = findStackFile(toQString(spec.value));
			if (!path.isEmpty()) {
				if (ZacCardWindow *opened = ZacCardWindow::open(path)) {
					out = ObjectRef{ ObjectRef::Kind::Stack };
					out.stackWindow = opened->m_windowId;
					return true;
				}
			}
		}
		return false;
	case Type::Card: {
		int count = int(m_stack->cards.size());
		int current = m_current;
		std::vector<int> candidates;
		if (owner && owner->kind == ObjectRef::Kind::Background) {
			candidates.clear();
			for (int i = 0; i < count; i++) {
				if (m_stack->cards[size_t(i)].backgroundId == owner->layerId) candidates.push_back(i);
			}
			count = int(candidates.size());
			current = 0;
			for (int i = 0; i < count; i++) {
				if (candidates[size_t(i)] == m_current) current = i;
			}
		} else if (owner && owner->kind != ObjectRef::Kind::Stack) {
			return false;
		}
		int index = -1;
		if (spec.by == ObjectSpec::By::Id || spec.by == ObjectSpec::By::Name) {
			for (int i = 0; i < count; i++) {
				const Card &c = m_stack->cards[size_t(candidates.empty() ? i : candidates[size_t(i)])];
				if (spec.by == ObjectSpec::By::Id ? sameId(spec.value, c.id) : sameName(c.name, spec.value)) {
					index = i;
					break;
				}
			}
			if (index < 0) return false;
		} else if (!pick(count, current, index)) {
			return false;
		}
		const int cardIndex = candidates.empty() ? index : candidates[size_t(index)];
		out = ObjectRef{ ObjectRef::Kind::Card, false, m_stack->cards[size_t(cardIndex)].id, 0 };
		return true;
	}
	case Type::Background: {
		if (owner && owner->kind == ObjectRef::Kind::Card) {
			const int cardIndex = m_stack->cardIndexById(owner->layerId);
			if (cardIndex < 0) return false;
			const Background *bg = m_stack->background(m_stack->cards[size_t(cardIndex)].backgroundId);
			if (!bg) return false;
			if (spec.by == ObjectSpec::By::This
					|| (spec.by == ObjectSpec::By::Name && sameName(bg->name, spec.value))
					|| (spec.by == ObjectSpec::By::Id && sameId(spec.value, bg->id))) {
				out = ObjectRef{ ObjectRef::Kind::Background, false, bg->id, 0 };
				return true;
			}
			return false;
		}
		if (owner && owner->kind != ObjectRef::Kind::Stack) return false;
		const int count = int(m_stack->backgrounds.size());
		int current = 0, index = -1;
		for (int i = 0; i < count; i++) {
			if (m_stack->backgrounds[size_t(i)].id == card().backgroundId) current = i;
		}
		if (spec.by == ObjectSpec::By::Id || spec.by == ObjectSpec::By::Name) {
			for (int i = 0; i < count; i++) {
				const Background &b = m_stack->backgrounds[size_t(i)];
				if (spec.by == ObjectSpec::By::Id ? sameId(spec.value, b.id) : sameName(b.name, spec.value)) {
					index = i;
					break;
				}
			}
			if (index < 0) return false;
		} else if (!pick(count, current, index)) {
			return false;
		}
		out = ObjectRef{ ObjectRef::Kind::Background, false, m_stack->backgrounds[size_t(index)].id, 0 };
		return true;
	}
	case Type::Button:
	case Type::Field: {
		const bool button = spec.type == Type::Button;
		const Card *contextCard = &card();
		const Background *contextBg = &background();
		if (owner) {
			if (owner->kind == ObjectRef::Kind::Card) {
				const int i = m_stack->cardIndexById(owner->layerId);
				if (i < 0) return false;
				contextCard = &m_stack->cards[size_t(i)];
				contextBg = m_stack->background(contextCard->backgroundId);
			} else if (owner->kind == ObjectRef::Kind::Background) {
				contextCard = nullptr;
				contextBg = m_stack->background(owner->layerId);
			} else {
				return false;
			}
			if (!contextBg) return false;
		}
		/* HyperTalk's defaults: "button" is a card button, "field" a background field */
		const bool background = spec.layer == ObjectSpec::Layer::Unspecified ? !button
			: spec.layer == ObjectSpec::Layer::Background;
		if (!background && !contextCard) return false;
		const Layer &layer = background ? static_cast<const Layer &>(*contextBg)
			: static_cast<const Layer &>(*contextCard);
		std::vector<const Part *> parts;
		for (const Part &p : layer.parts) {
			if (p.isButton == button) parts.push_back(&p);
		}
		const Part *found = nullptr;
		if (spec.by == ObjectSpec::By::Id || spec.by == ObjectSpec::By::Name) {
			for (const Part *p : parts) {
				if (spec.by == ObjectSpec::By::Id ? sameId(spec.value, p->id) : sameName(p->name, spec.value)) {
					found = p;
					break;
				}
			}
		} else {
			int index = -1;
			if (pick(int(parts.size()), 0, index)) found = parts[size_t(index)];
		}
		if (!found) return false;
		out = ObjectRef{ button ? ObjectRef::Kind::Button : ObjectRef::Kind::Field, background,
			background ? contextBg->id : contextCard->id, found->id,
			contextCard ? contextCard->id : 0 };
		return true;
	}
	case Type::Family: {
		const Card *contextCard = &card();
		const Background *contextBg = &background();
		if (owner) {
			if (owner->kind == ObjectRef::Kind::Card) {
				const int i = m_stack->cardIndexById(owner->layerId);
				if (i < 0) return false;
				contextCard = &m_stack->cards[size_t(i)];
				contextBg = m_stack->background(contextCard->backgroundId);
			} else if (owner->kind == ObjectRef::Kind::Background) {
				contextCard = nullptr;
				contextBg = m_stack->background(owner->layerId);
			} else {
				return false;
			}
			if (!contextBg) return false;
		}
		/* Families live on the card layer unless background is named. */
		const bool background = spec.layer == ObjectSpec::Layer::Background;
		if (!background && !contextCard) return false;
		int family = -1;
		double number = 0;
		if (spec.by != ObjectSpec::By::Number || !toNumber(spec.value, number)
				|| number != std::floor(number) || number < 0 || number > 15) {
			return false;
		}
		family = int(number);
		out = ObjectRef{ ObjectRef::Kind::Family, background,
			background ? contextBg->id : contextCard->id, family,
			contextCard ? contextCard->id : 0 };
		return true;
	}
	}
	return false;
}

bool ZacCardWindow::property(const ObjectRef &o, const std::string &rawName, std::string &value) {
	if (o.stackWindow != 0 && o.stackWindow != m_windowId) {
		for (ZacCardWindow *w : s_windows) {
			if (w->m_windowId == o.stackWindow) {
				ObjectRef local = o;
				local.stackWindow = 0;
				return w->property(local, rawName, value);
			}
		}
		return false;
	}
	const std::string name = lowerAscii(rawName);
	switch (o.kind) {
	case ObjectRef::Kind::Stack:
		if (name == "name" || name == "abbr name") value = "stack " + quote(fromQString(shortStackName()));
		else if (name == "short name") value = fromQString(shortStackName());
		else if (name == "long name") value = "stack " + quote(macPath(m_path));
		else if (name == "script") value = m_stack->script;
		else if (name == "reporttemplates") {
			std::string names;
			for (const auto &[id, refName] : m_stack->printSettings.templateRefs) {
				if (!m_stack->reportTemplates.count(id)) continue;
				if (!names.empty()) names += "\r";
				names += refName;
			}
			value = names;
		} else if (name == "size") value = std::to_string(m_stack->fileSize);
		else if (name == "freesize") value = std::to_string(m_stack->freeSize);
		else if (name == "cantmodify") value = m_stack->cantModify ? "true" : "false";
		else if (name == "cantpeek") value = m_stack->cantPeek ? "true" : "false";
		else if (name == "cantabort") value = m_stack->cantAbort ? "true" : "false";
		else if (name == "version") value = versionString(m_stack->createdVersion);
		else if (name == "rect" || name == "rectangle") value = "0,0," + std::to_string(m_stack->width) + "," + std::to_string(m_stack->height);
		else if (name == "width") value = std::to_string(m_stack->width);
		else if (name == "height") value = std::to_string(m_stack->height);
		else return false;
		return true;
	case ObjectRef::Kind::Card: {
		const int i = m_stack->cardIndexById(o.layerId);
		if (i < 0) return false;
		const Card &c = m_stack->cards[size_t(i)];
		const std::string named = c.name.empty() ? "card id " + std::to_string(c.id) : "card " + quote(c.name);
		if (name == "name" || name == "abbr name") value = named;
		else if (name == "short name") value = c.name.empty() ? "card id " + std::to_string(c.id) : c.name;
		else if (name == "long name") value = named + " of stack " + quote(macPath(m_path));
		else if (name == "id" || name == "short id") value = std::to_string(c.id);
		else if (name == "abbr id" || name == "abbreviated id") value = "card id " + std::to_string(c.id);
		else if (name == "long id") value = "card id " + std::to_string(c.id)
			+ " of stack " + quote(macPath(m_path));
		else if (name == "number") value = std::to_string(i + 1);
		else if (name == "marked") value = c.marked ? "true" : "false";
		else if (name == "script") value = c.script;
		else if (name == "cantdelete") value = c.cantDelete ? "true" : "false";
		else if (name == "dontsearch") value = c.dontSearch ? "true" : "false";
		else if (name == "showpict") value = c.showPict ? "true" : "false";
		else if (name == "rect" || name == "rectangle") value = "0,0," + std::to_string(m_stack->width) + "," + std::to_string(m_stack->height);
		else return false;
		return true;
	}
	case ObjectRef::Kind::Background: {
		const Background *bg = m_stack->background(o.layerId);
		if (!bg) return false;
		const std::string named = bg->name.empty() ? "bkgnd id " + std::to_string(bg->id) : "bkgnd " + quote(bg->name);
		if (name == "name" || name == "abbr name") value = named;
		else if (name == "short name") value = bg->name.empty() ? named : bg->name;
		else if (name == "long name") value = named + " of stack " + quote(macPath(m_path));
		else if (name == "id" || name == "short id") value = std::to_string(bg->id);
		else if (name == "abbr id" || name == "abbreviated id") value = "bkgnd id " + std::to_string(bg->id);
		else if (name == "long id") value = "bkgnd id " + std::to_string(bg->id)
			+ " of stack " + quote(macPath(m_path));
		else if (name == "number") {
			for (size_t i = 0; i < m_stack->backgrounds.size(); i++) {
				if (m_stack->backgrounds[i].id == bg->id) value = std::to_string(i + 1);
			}
		} else if (name == "script") value = bg->script;
		else if (name == "showpict") value = bg->showPict ? "true" : "false";
		else return false;
		return true;
	}
	case ObjectRef::Kind::Button:
	case ObjectRef::Kind::Field: {
		Layer *layer = nullptr;
		const Part *p = findPart(o, &layer);
		if (!p) return false;
		const Card &context = cardForRef(o);
		const std::string kind = std::string(o.backgroundPart ? "bkgnd " : "card ") + (p->isButton ? "button" : "field");
		const std::string named = p->name.empty() ? kind + " id " + std::to_string(p->id) : kind + " " + quote(p->name);
		auto flag = [&](bool b) { value = b ? "true" : "false"; return true; };
		if (name == "name" || name == "abbr name") value = named;
		else if (name == "short name") value = p->name.empty() ? named : p->name;
		else if (name == "long name") value = named + " of card id " + std::to_string(context.id) + " of stack " + quote(macPath(m_path));
		else if (name == "id" || name == "short id") value = std::to_string(p->id);
		else if (name == "abbr id" || name == "abbreviated id") value = kind + " id " + std::to_string(p->id);
		else if (name == "long id") value = kind + " id " + std::to_string(p->id)
			+ " of card id " + std::to_string(context.id) + " of stack " + quote(macPath(m_path));
		else if (name == "number") {
			int n = 0;
			for (const Part &q : layer->parts) {
				if (q.isButton == p->isButton) n++;
				if (q.id == p->id) break;
			}
			value = std::to_string(n);
		} else if (name == "script") value = p->script;
		else if (name == "visible") return flag(p->visible);
		else if (name == "hilite" || name == "highlight" || name == "hilight" || name == "highlite") return flag(partHilite(context, *p, o.backgroundPart));
		else if (name == "enabled") return flag(p->enabled);
		else if (name == "autohilite") return flag(p->autoHilite);
		else if (name == "showname") return flag(p->showName);
		else if (name == "autoselect") return flag(p->autoSelect);
		else if (name == "locktext") return flag(p->lockText);
		else if (name == "sharedtext") return flag(p->sharedText);
		else if (name == "sharedhilite") return flag(p->sharedHilite);
		else if (name == "dontwrap") return flag(p->dontWrap);
		else if (name == "dontsearch") return flag(p->dontSearch);
		else if (name == "showlines") return flag(p->showLines);
		else if (name == "widemargins") return flag(p->wideMargins);
		else if (name == "multiplelines") return flag(p->multipleLines);
		else if (name == "fixedlineheight") return flag(p->fixedLineHeight);
		else if (name == "autotab") return flag(p->autoTab);
		else if (name == "titlewidth") value = std::to_string(p->titleWidth);
		else if (name == "style") value = partStyleName(p->style, p->isButton);
		else if (name == "icon") value = std::to_string(p->iconId);
		else if (name == "family") value = std::to_string(p->family);
		else if (name == "textalign") value = kAlign[int(p->textAlign)];
		else if (name == "textsize") value = std::to_string(p->textSize);
		else if (name == "textheight") value = std::to_string(p->lineHeight);
		else if (name == "textstyle") value = styleString(p->textStyle);
		else if (name == "textfont") {
			auto it = m_stack->fonts.find(p->fontId);
			value = it != m_stack->fonts.end() ? it->second : std::to_string(p->fontId);
		} else if (name == "selectedline" || name == "selectedlines" || name == "selectedtext"
				|| name == "selectedchunk" || name == "selectedfield") {
			const std::string kindName = std::string(o.backgroundPart ? "bkgnd " : "card ")
				+ (p->isButton ? "button" : "field") + " id " + std::to_string(p->id);
			if (p->isButton) {
				if (name == "selectedfield") { value.clear(); return true; }
				if (p->style != PartStyle::Popup || p->selectedLine <= 0) { value.clear(); return true; }
				if (name == "selectedline" || name == "selectedlines" || name == "selectedchunk") {
					value = "line " + std::to_string(p->selectedLine) + " of " + kindName;
					return true;
				}
				const PartContent *content = partText(*m_stack, context, *p, o.backgroundPart);
				const QStringList lines = content ? toQString(content->text).split('\r') : QStringList();
				value = fromQString(lines.value(p->selectedLine - 1));
				return true;
			}
			const bool selectedHere = m_state.selectedFieldPart == p->id
				&& m_state.selectedFieldBackground == o.backgroundPart && m_state.selectionLineFrom > 0;
			if (!selectedHere) { value.clear(); return true; }
			const int fromLine = m_state.selectionLineFrom;
			const int toLine = std::max(fromLine, m_state.selectionLineTo);
			if (name == "selectedfield") { value = kindName; return true; }
			if (name == "selectedline" || name == "selectedlines") {
				value = "line " + std::to_string(fromLine);
				if (toLine > fromLine) value += " to " + std::to_string(toLine);
				value += " of " + kindName;
				return true;
			}
			const PartContent *content = partText(*m_stack, context, *p, o.backgroundPart);
			const std::string whole = content ? content->text : std::string();
			const auto range = m_fieldSelection.find({ o.backgroundPart, p->id });
			const int start = range == m_fieldSelection.end() ? 0 : std::max(0, range->second.first);
			const int end = range == m_fieldSelection.end() ? 0 : std::max(start, range->second.second);
			if (name == "selectedtext") {
				value = end > start && size_t(start) < whole.size()
					? whole.substr(size_t(start), size_t(end - start)) : std::string();
				return true;
			}
			value = "char " + std::to_string(start + 1) + " to " + std::to_string(std::max(start, end))
				+ " of " + kindName;
			return true;
		} else if (name == "rect" || name == "rectangle") value = rectString(p->rect);
		else if (name == "loc" || name == "location") value = std::to_string((p->rect.left + p->rect.right) / 2) + "," + std::to_string((p->rect.top + p->rect.bottom) / 2);
		else if (name == "left") value = std::to_string(p->rect.left);
		else if (name == "top") value = std::to_string(p->rect.top);
		else if (name == "right") value = std::to_string(p->rect.right);
		else if (name == "bottom") value = std::to_string(p->rect.bottom);
		else if (name == "width") value = std::to_string(p->rect.width());
		else if (name == "height") value = std::to_string(p->rect.height());
		else if (name == "scroll" && p->isButton == false) {
			const auto scroll = m_state.fieldScroll.find({ o.backgroundPart, p->id });
			value = std::to_string(scroll == m_state.fieldScroll.end() ? 0 : scroll->second);
		} else if (name == "text" || name == "contents") value = text(o);
		else return false;
		return true;
	}
	case ObjectRef::Kind::Family: {
		if (name != "selectedbutton") return false;
		const Layer *layer = nullptr;
		if (o.backgroundPart) {
			layer = m_stack->background(o.layerId);
		} else {
			const int i = m_stack->cardIndexById(o.layerId);
			if (i >= 0) layer = &m_stack->cards[size_t(i)];
		}
		if (!layer) return false;
		value = selectedButtonIn(cardForRef(o), *layer, o.partId, o.backgroundPart);
		return true;
	}
	default:
		return false;
	}
}

std::string ZacCardWindow::selectedButtonIn(const Card &context, const Layer &layer,
		int family, bool isBackground) const {
	if (family < 1 || family > 15) return {};
	for (const Part &part : layer.parts) {
		if (!part.isButton || part.family != family
				|| !partHilite(context, part, isBackground)) {
			continue;
		}
		const std::string kind = std::string(isBackground ? "bkgnd " : "card ") + "button";
		if (part.name.empty()) return kind + " id " + std::to_string(part.id);
		return kind + " " + quote(part.name);
	}
	return {};
}

std::string ZacCardWindow::selectedButton(int family, bool isBackground) {
	const Card &context = card();
	const Layer &layer = isBackground ? static_cast<const Layer &>(background())
		: static_cast<const Layer &>(context);
	return selectedButtonIn(context, layer, family, isBackground);
}

std::string ZacCardWindow::destination() {
	return m_destination.empty() ? macPath(m_path) : m_destination;
}

bool ZacCardWindow::setProperty(const ObjectRef &o, const std::string &rawName, const std::string &value,
		std::string &error) {
	if (o.stackWindow != 0 && o.stackWindow != m_windowId) {
		for (ZacCardWindow *w : s_windows) {
			if (w->m_windowId == o.stackWindow) {
				ObjectRef local = o;
				local.stackWindow = 0;
				return w->setProperty(local, rawName, value, error);
			}
		}
		error = "No such stack.";
		return false;
	}
	const std::string name = lowerAscii(rawName);
	if (o.kind == ObjectRef::Kind::Stack) {
		if (name == "script") {
			m_stack->script = value;
			m_engine.clearCache();
			touch();
			return true;
		}
		if (name != "cantabort" && name != "cantpeek" && name != "cantmodify" && name != "cantdelete") {
			error = "ZacCard can't set the " + rawName + " of that object yet.";
			return false;
		}
		bool b = false;
		if (!parseBool(value, b)) {
			error = "Expected true or false here.";
			return false;
		}
		/* Scripts use these while a handler runs; they are part of the
		 * stack header, but changing them shouldn't dirty a stack just
		 * because someone browsed it. */
		/* These are header flags, not content: HyperCard did not mark a
		 * stack changed just because a script protected it. */
		if (name == "cantabort") m_stack->cantAbort = b;
		else if (name == "cantpeek") m_stack->cantPeek = b;
		else if (name == "cantmodify") m_stack->cantModify = b;
		else m_stack->cantDelete = b;
		return true;
	}
	if (o.kind == ObjectRef::Kind::Card) {
		const int i = m_stack->cardIndexById(o.layerId);
		if (i < 0) { error = "No such card."; return false; }
		Card &c = m_stack->cards[size_t(i)];
		if (name == "name") {
			c.name = value;
			touch();
			refresh();
			return true;
		}
		if (name == "script") {
			c.script = value;
			m_engine.clearCache();
			touch();
			return true;
		}
		bool b = false;
		if (!parseBool(value, b)) { error = "Expected true or false here."; return false; }
		if (name == "cantdelete") c.cantDelete = b;
		else if (name == "marked") c.marked = b;
		else if (name == "dontsearch") c.dontSearch = b;
		else if (name == "showpict") c.showPict = b;
		else { error = "ZacCard can't set the " + rawName + " of a card yet."; return false; }
		touch();
		refresh();
		return true;
	}
	if (o.kind == ObjectRef::Kind::Background) {
		Background *bg = m_stack->background(o.layerId);
		if (!bg) { error = "No such background."; return false; }
		if (name == "name") {
			bg->name = value;
			touch();
			refresh();
			return true;
		}
		if (name == "script") {
			bg->script = value;
			m_engine.clearCache();
			touch();
			return true;
		}
		bool b = false;
		if (!parseBool(value, b)) { error = "Expected true or false here."; return false; }
		if (name == "showpict") { bg->showPict = b; touch(); refresh(); return true; }
		if (name == "dontsearch") { bg->dontSearch = b; touch(); refresh(); return true; }
		error = "ZacCard can't set the " + rawName + " of a background yet.";
		return false;
	}
	if (o.kind != ObjectRef::Kind::Button && o.kind != ObjectRef::Kind::Field) {
		error = "ZacCard can't set the " + rawName + " of that object yet.";
		return false;
	}
	Layer *partLayer = nullptr;
	Part *p = findPart(o, &partLayer);
	if (!p || !partLayer) {
		error = "No such part.";
		return false;
	}
	const bool hiliteChange = name == "hilite" || name == "highlight"
		|| name == "hilight" || name == "highlite";
	if (name != "text" && name != "contents") {
		beginUndo(QString("Set ") + QString::fromStdString(rawName));
	}
	bool b = false;
	std::vector<int> n;
	if (name == "visible" || name == "hilite" || name == "highlight" || name == "hilight"
			|| name == "highlite" || name == "enabled" || name == "showname" || name == "autohilite"
			|| name == "autoselect" || name == "locktext" || name == "sharedtext"
			|| name == "sharedhilite" || name == "dontwrap" || name == "dontsearch"
			|| name == "showlines" || name == "widemargins" || name == "multiplelines"
			|| name == "fixedlineheight" || name == "autotab") {
		if (!parseBool(value, b)) {
			error = "Expected true or false here.";
			return false;
		}
		if (name == "visible") {
			p->visible = b;
			if (!b && m_view) m_view->closeFieldEditor(o.backgroundPart, p->id);
		} else if (name == "enabled") p->enabled = b;
		else if (name == "showname") { p->showName = b; if (!p->isButton) p->autoSelect = b; }
		else if (name == "autoselect") { p->autoSelect = b; p->showName = b; }
		else if (name == "autohilite") p->autoHilite = b;
		else if (name == "locktext") p->lockText = b;
		else if (name == "sharedtext") p->sharedText = b;
		else if (name == "sharedhilite") p->sharedHilite = b;
		else if (name == "dontwrap") p->dontWrap = b;
		else if (name == "dontsearch") p->dontSearch = b;
		else if (name == "showlines") p->showLines = b;
		else if (name == "widemargins") p->wideMargins = b;
		else if (name == "multiplelines") p->multipleLines = b;
		else if (name == "fixedlineheight") p->fixedLineHeight = b;
		else if (name == "autotab") p->autoTab = b;
		else {
			Card &context = cardForRef(o);
			setPartHilite(context, *p, o.backgroundPart, b);
			if (b && p->isButton && p->family != 0) {
				for (Part &other : partLayer->parts) {
					if (&other != p && other.isButton && other.family == p->family) {
						setPartHilite(context, other, o.backgroundPart, false);
					}
				}
			}
		}
	} else if (name == "name") {
		p->name = value;
	} else if (name == "script") {
		p->script = value;
		m_engine.clearCache();
	} else if (name == "text" || name == "contents") {
		setText(o, value);
	} else if (name == "icon") {
		double v = 0;
		if (!toNumber(value, v)) {
			/* Home's New Link names HyperCard's built-in stack/document
			 * icons, which live in the application, not the stack.  An
			 * unknown name leaves the button without an icon rather than
			 * stopping the handler. */
			const Resource *res = m_stack->resources.findNamed(fourCC("ICON"), value);
			v = res ? res->id : 0;
		}
		p->iconId = int(v);
	} else if (name == "style") {
		std::string s = lowerAscii(value);
		s.erase(std::remove(s.begin(), s.end(), ' '), s.end());
		if (s == "transparent") p->style = PartStyle::Transparent;
		else if (s == "opaque") p->style = PartStyle::Opaque;
		else if (s == "rectangle") p->style = PartStyle::Rectangle;
		else if (s == "roundrect" || s == "rounded") p->style = PartStyle::RoundRect;
		else if (s == "shadow") p->style = PartStyle::Shadow;
		else if (s == "checkbox") p->style = PartStyle::CheckBox;
		else if (s == "radiobutton" || s == "radio") p->style = PartStyle::Radio;
		else if (s == "scrolling" && !p->isButton) p->style = PartStyle::Scrolling;
		else if (s == "standard") p->style = PartStyle::Standard;
		else if (s == "default") p->style = PartStyle::Default;
		else if (s == "oval") p->style = PartStyle::Oval;
		else if (s == "popup") p->style = PartStyle::Popup;
		else { error = "No such style: " + value + "."; return false; }
	} else if (name == "textalign") {
		const std::string l = lowerAscii(value);
		p->textAlign = l == "center" ? Align::Center : l == "right" ? Align::Right : Align::Left;
	} else if (name == "textsize") {
		double v = 0;
		if (!toNumber(value, v)) { error = "Expected a number here."; return false; }
		p->textSize = int(v);
	} else if (name == "textheight") {
		double v = 0;
		if (!toNumber(value, v)) { error = "Expected a number here."; return false; }
		p->lineHeight = int(v);
	} else if (name == "textfont") {
		int id = 0;
		for (const auto &[fontId, fontName] : m_stack->fonts) {
			if (lowerAscii(fontName) == lowerAscii(value)) { id = fontId; break; }
			id = std::max(id, fontId);
		}
		bool found = false;
		for (const auto &[fontId, fontName] : m_stack->fonts) {
			if (lowerAscii(fontName) == lowerAscii(value)) { p->fontId = fontId; found = true; break; }
		}
		if (!found) {
			p->fontId = id + 1;
			m_stack->fonts[p->fontId] = value;
		}
	} else if (name == "textstyle") {
		p->textStyle = 0;
		const std::string l = lowerAscii(value);
		if (l.find("bold") != std::string::npos) p->textStyle |= StyleBold;
		if (l.find("italic") != std::string::npos) p->textStyle |= StyleItalic;
		if (l.find("underline") != std::string::npos) p->textStyle |= StyleUnderline;
		if (l.find("outline") != std::string::npos) p->textStyle |= StyleOutline;
		if (l.find("shadow") != std::string::npos) p->textStyle |= StyleShadow;
		if (l.find("condense") != std::string::npos) p->textStyle |= StyleCondense;
		if (l.find("extend") != std::string::npos) p->textStyle |= StyleExtend;
	} else if (name == "titlewidth") {
		double v = 0;
		if (!toNumber(value, v)) { error = "Expected a number here."; return false; }
		p->titleWidth = std::max(0, int(v));
	} else if (name == "family") {
		double v = 0;
		if (!toNumber(value, v) || v != std::floor(v) || v < 0 || v > 15) {
			error = "Expected a family number from 0 to 15 here.";
			return false;
		}
		const int family = int(v);
		if (p->isButton) {
			if (family != 0 && p->family == 0) {
				p->savedAutoHilite = p->autoHilite;
				p->hasSavedAutoHilite = true;
			}
			if (family == 0 && p->family != 0 && p->hasSavedAutoHilite) {
				p->autoHilite = p->savedAutoHilite;
				p->hasSavedAutoHilite = false;
			}
			if (family != 0) p->autoHilite = true;
		}
		p->family = family;
	} else if (name == "scroll" && !p->isButton) {
		double v = 0;
		if (!toNumber(value, v)) { error = "Expected a number here."; return false; }
		m_state.fieldScroll[{ o.backgroundPart, p->id }] = int(v);
		refresh();
	} else if (name == "left" || name == "top" || name == "right" || name == "bottom"
			|| name == "width" || name == "height") {
		double v = 0;
		if (!toNumber(value, v)) {
			error = "Expected a number here.";
			return false;
		}
		const int at = int(v);
		const int w = p->rect.width(), h = p->rect.height();
		if (name == "left") { p->rect.left = at; p->rect.right = at + w; }
		else if (name == "top") { p->rect.top = at; p->rect.bottom = at + h; }
		else if (name == "right") p->rect.right = at;
		else if (name == "bottom") p->rect.bottom = at;
		else if (name == "width") p->rect.right = p->rect.left + at;
		else p->rect.bottom = p->rect.top + at;
	} else if ((name == "loc" || name == "location") && parseInts(value, n) && n.size() == 2) {
		const int w = p->rect.width(), h = p->rect.height();
		p->rect.left = n[0] - w / 2;
		p->rect.top = n[1] - h / 2;
		p->rect.right = p->rect.left + w;
		p->rect.bottom = p->rect.top + h;
	} else if ((name == "rect" || name == "rectangle") && parseInts(value, n) && n.size() == 4) {
		p->rect = Rect{ n[1], n[0], n[3], n[2] };
	} else {
		error = "ZacCard can't set the " + rawName + " of a " + (p->isButton ? "button" : "field") + " yet.";
		return false;
	}
	touch();
	refresh();
	/* HyperCard drew button hilites as the script set them; History of
	 * Psychology's Flashy Madness strobes the radio list without waiting. */
	if (hiliteChange && m_view) m_view->repaint();
	return true;
}

std::string ZacCardWindow::text(const ObjectRef &o) {
	if (o.stackWindow != 0 && o.stackWindow != m_windowId) {
		for (ZacCardWindow *w : s_windows) {
			if (w->m_windowId == o.stackWindow) {
				ObjectRef local = o;
				local.stackWindow = 0;
				return w->text(local);
			}
		}
		return {};
	}
	const Part *p = findPart(o);
	if (!p) return {};
	const Card &context = cardForRef(o);
	const PartContent *c = partText(*m_stack, context, *p, o.backgroundPart);
	return c ? c->text : std::string();
}

void ZacCardWindow::setText(const ObjectRef &o, const std::string &t) {
	if (o.stackWindow != 0 && o.stackWindow != m_windowId) {
		for (ZacCardWindow *w : s_windows) {
			if (w->m_windowId == o.stackWindow) {
				ObjectRef local = o;
				local.stackWindow = 0;
				w->setText(local, t);
				return;
			}
		}
		return;
	}
	const Part *p = findPart(o);
	if (!p) return;
	Card &context = cardForRef(o);
	const PartContent *current = partText(*m_stack, context, *p, o.backgroundPart);
	if (current && current->text == t) return;
	beginUndo("Change Text");
	setPartText(*m_stack, context, *p, o.backgroundPart, t);
	touch();
	refresh();
}

namespace {
struct EffectiveTextStyle {
	int fontId = 0;
	int size = 12;
	int style = 0;
};
EffectiveTextStyle effectiveTextStyle(const Stack &stack, const Part &part,
		const PartContent *content, int index) {
	EffectiveTextStyle out{ part.fontId, part.textSize, part.textStyle };
	if (!content || content->text.empty()) return out;
	if (index < 0) index = 0;
	if (index >= int(content->text.size())) index = int(content->text.size()) - 1;
	int bestOffset = -1, runId = -1;
	for (const StyleRun &run : content->runs) {
		if (run.offset <= index && run.offset >= bestOffset) {
			bestOffset = run.offset;
			runId = run.styleId;
		}
	}
	if (runId >= 0) {
		auto it = stack.styles.find(runId);
		if (it != stack.styles.end()) {
			const TextStyle &ts = it->second;
			if (ts.fontId >= 0) out.fontId = ts.fontId;
			if (ts.size > 0) out.size = ts.size;
			if (ts.style >= 0) out.style = ts.style;
		}
	}
	return out;
}
} // namespace

bool ZacCardWindow::chunkProperty(const ObjectRef &o, int start, int end,
		const std::string &rawName, std::string &value) {
	if (o.stackWindow != 0 && o.stackWindow != m_windowId) {
		for (ZacCardWindow *w : s_windows) {
			if (w->m_windowId == o.stackWindow) {
				ObjectRef local = o;
				local.stackWindow = 0;
				return w->chunkProperty(local, start, end, rawName, value);
			}
		}
		return false;
	}
	const Part *p = findPart(o);
	if (!p || (o.kind != ObjectRef::Kind::Field && o.kind != ObjectRef::Kind::Button)) return false;
	const Card &context = cardForRef(o);
	const PartContent *content = partText(*m_stack, context, *p, o.backgroundPart);
	const int length = content ? int(content->text.size()) : 0;
	if (start >= length) start = std::max(0, length - 1);
	const EffectiveTextStyle style = effectiveTextStyle(*m_stack, *p, content, start);
	const std::string name = lowerAscii(rawName);
	if (name == "textstyle") value = styleString(uint8_t(style.style));
	else if (name == "textsize") value = std::to_string(style.size);
	else if (name == "textfont") {
		auto it = m_stack->fonts.find(style.fontId);
		value = it != m_stack->fonts.end() ? it->second : std::to_string(style.fontId);
	} else {
		return false;
	}
	return true;
}

bool ZacCardWindow::setChunkProperty(const ObjectRef &o, int start, int end,
		const std::string &rawName, const std::string &value, std::string &error) {
	if (o.stackWindow != 0 && o.stackWindow != m_windowId) {
		for (ZacCardWindow *w : s_windows) {
			if (w->m_windowId == o.stackWindow) {
				ObjectRef local = o;
				local.stackWindow = 0;
				return w->setChunkProperty(local, start, end, rawName, value, error);
			}
		}
		error = "No such stack.";
		return false;
	}
	Layer *partLayer = nullptr;
	Part *p = findPart(o, &partLayer);
	if (!p || !partLayer) {
		error = "No such part.";
		return false;
	}
	Card &context = cardForRef(o);
	Layer *store = (!o.backgroundPart || (!p->isButton && !p->sharedText))
		? static_cast<Layer *>(&context) : m_stack->background(context.backgroundId);
	if (!store) {
		error = "No such background.";
		return false;
	}
	const bool cardPart = !o.backgroundPart;
	PartContent *content = store->content(cardPart, p->id);
	if (!content) {
		store->contents.push_back(PartContent{ cardPart, p->id, {}, {} });
		content = &store->contents.back();
	}
	const std::string name = lowerAscii(rawName);
	uint8_t newBits = 0;
	int newFont = 0;
	int newSize = 0;
	if (name == "textstyle") {
		newBits = parseStyleBits(value);
	} else if (name == "textsize") {
		double n = 0;
		if (!toNumber(value, n) || n < 1 || n > 255) {
			error = "Expected a text size here.";
			return false;
		}
		newSize = int(n);
	} else if (name == "textfont") {
		bool found = false;
		for (const auto &[fontId, fontName] : m_stack->fonts) {
			if (lowerAscii(fontName) == lowerAscii(value)) {
				newFont = fontId;
				found = true;
				break;
			}
		}
		if (!found) {
			int maxId = 0;
			for (const auto &[fontId, fontName] : m_stack->fonts) {
				(void)fontName;
				maxId = std::max(maxId, fontId);
			}
			newFont = maxId + 1;
			m_stack->fonts[newFont] = value;
		}
	} else {
		return false;
	}
	const int length = int(content->text.size());
	start = std::clamp(start, 0, length);
	end = std::clamp(end, start, length);
	if (start >= end) return true;
	const auto styleAt = [&](int i) {
		EffectiveTextStyle s = effectiveTextStyle(*m_stack, *p, content, i);
		if (name == "textstyle") s.style = newBits;
		else if (name == "textsize") s.size = newSize;
		else s.fontId = newFont;
		return s;
	};
	const auto same = [](const EffectiveTextStyle &a, const EffectiveTextStyle &b) {
		return a.fontId == b.fontId && a.size == b.size && a.style == b.style;
	};
	bool allBase = true;
	for (int i = 0; i < length; i++) {
		const EffectiveTextStyle s = i >= start && i < end ? styleAt(i)
			: effectiveTextStyle(*m_stack, *p, content, i);
		if (s.fontId != p->fontId || s.size != p->textSize || s.style != p->textStyle) {
			allBase = false;
			break;
		}
	}
	if (allBase) {
		content->runs.clear();
	} else {
		std::map<std::tuple<int, int, int>, int> interned;
		int nextStyleId = 1;
		for (const auto &[id, ts] : m_stack->styles) {
			(void)ts;
			nextStyleId = std::max(nextStyleId, id + 1);
		}
		const auto styleIdFor = [&](const EffectiveTextStyle &s) {
			const auto key = std::make_tuple(s.fontId, s.size, s.style);
			auto it = interned.find(key);
			if (it != interned.end()) return it->second;
			for (const auto &[id, ts] : m_stack->styles) {
				if (ts.fontId == s.fontId && ts.size == s.size && ts.style == s.style) {
					return interned[key] = id;
				}
			}
			const int id = nextStyleId++;
			m_stack->styles[id] = TextStyle{ s.fontId, s.style, s.size };
			return interned[key] = id;
		};
		std::vector<StyleRun> runs;
		bool havePrevious = false;
		EffectiveTextStyle previous;
		for (int i = 0; i < length; i++) {
			const EffectiveTextStyle s = i >= start && i < end ? styleAt(i)
				: effectiveTextStyle(*m_stack, *p, content, i);
			if (!havePrevious || !same(s, previous)) {
				runs.push_back(StyleRun{ i, styleIdFor(s) });
				previous = s;
				havePrevious = true;
			}
		}
		content->runs = std::move(runs);
	}
	touch();
	refresh();
	return true;
}

bool ZacCardWindow::findText(const std::string &text, const std::string &fieldName, bool whole) {
	(void)whole;
	const std::string needle = lowerAscii(text);
	const std::string wanted = lowerAscii(fieldName);
	if (needle.empty()) return false;
	for (int i = 0; i < int(m_stack->cards.size()); i++) {
		Card &candidate = m_stack->cards[size_t(i)];
		if (candidate.dontSearch) continue;
		const Background *bg = m_stack->background(candidate.backgroundId);
		if (bg) {
			for (const Part &part : bg->parts) {
				if (part.isButton || part.dontSearch) continue;
				if (!wanted.empty() && lowerAscii(part.name) != wanted) continue;
				const PartContent *content = partText(*m_stack, candidate, part, true);
				if (content && lowerAscii(content->text).find(needle) != std::string::npos) {
					goToCard(i);
					return true;
				}
			}
		}
		for (const Part &part : candidate.parts) {
			if (part.isButton || part.dontSearch) continue;
			if (!wanted.empty() && lowerAscii(part.name) != wanted) continue;
			const PartContent *content = partText(*m_stack, candidate, part, false);
			if (content && lowerAscii(content->text).find(needle) != std::string::npos) {
				goToCard(i);
				return true;
			}
		}
	}
	return false;
}

void ZacCardWindow::sortCards(const std::string &fieldName, bool ascending, bool numeric,
		int backgroundId) {
	const std::string wanted = lowerAscii(fieldName);
	auto value = [this, &wanted](const Card &card) {
		if (wanted.empty()) return card.name;
		const Background *bg = m_stack->background(card.backgroundId);
		if (bg) {
			for (const Part &part : bg->parts) {
				if (part.isButton || lowerAscii(part.name) != wanted) continue;
				if (const PartContent *content = partText(*m_stack, card, part, true)) {
					return content->text;
				}
			}
		}
		for (const Part &part : card.parts) {
			if (part.isButton || lowerAscii(part.name) != wanted) continue;
			if (const PartContent *content = partText(*m_stack, card, part, false)) {
				return content->text;
			}
		}
		return std::string();
	};
	const int currentId = card().id;
	std::vector<int> positions;
	for (int i = 0; i < int(m_stack->cards.size()); i++) {
		if (backgroundId == 0 || m_stack->cards[size_t(i)].backgroundId == backgroundId) {
			positions.push_back(i);
		}
	}
	if (positions.empty()) return;
	std::vector<Card> sorted;
	for (int i : positions) sorted.push_back(m_stack->cards[size_t(i)]);
	const auto less = [&](const Card &a, const Card &b) {
		if (numeric) {
			double da = 0, db = 0;
			toNumber(value(a), da);
			toNumber(value(b), db);
			return ascending ? da < db : da > db;
		}
		const int order = lowerAscii(value(a)).compare(lowerAscii(value(b)));
		return ascending ? order < 0 : order > 0;
	};
	beginUndo("Sort Cards");
	std::stable_sort(sorted.begin(), sorted.end(), less);
	for (size_t i = 0; i < positions.size(); i++) {
		m_stack->cards[size_t(positions[i])] = sorted[i];
	}
	const int index = m_stack->cardIndexById(currentId);
	if (index >= 0) {
		m_current = index;
	}
	touch();
	updateMenus();
	refresh();
}

bool ZacCardWindow::saveStack() {
	return save();
}

void ZacCardWindow::markCard(bool marked) {
	beginUndo(marked ? "Mark Card" : "Unmark Card");
	card().marked = marked;
	touch();
	refresh();
}

void ZacCardWindow::armMenuItem(QAction *action, const std::string &message) {
	if (!action) return;
	action->setProperty("hcMessage", toQString(message));
	QObject::disconnect(action, &QAction::triggered, nullptr, nullptr);
	if (message.empty() || lowerAscii(message) == "empty") return;
	connect(action, &QAction::triggered, this, [this, action] {
		const QString text = action->property("hcMessage").toString();
		if (!text.isEmpty()) runMessageBox(fromQString(text));
	});
}

void ZacCardWindow::createMenu(const std::string &name) {
	if (name.empty()) return;
	const QString title = toQString(name);
	if (m_stackMenu && m_stackMenu->title().compare(title, Qt::CaseInsensitive) == 0) {
		m_stackMenu->clear(); /* recreated by the stack's menu script */
		return;
	}
	if (m_stackMenu) {
		menuBar()->removeAction(m_stackMenu->menuAction());
		m_stackMenu->deleteLater();
	}
	m_stackMenu = menuBar()->addMenu(title);
}

void ZacCardWindow::deleteMenu(const std::string &name) {
	if (!m_stackMenu) return;
	if (!name.empty() && m_stackMenu->title().compare(toQString(name), Qt::CaseInsensitive) != 0) {
		return;
	}
	menuBar()->removeAction(m_stackMenu->menuAction());
	m_stackMenu->deleteLater();
	m_stackMenu = nullptr;
}

void ZacCardWindow::setMenu(const std::string &name, const std::string &items,
		const std::string &messages) {
	if (!m_stackMenu || m_stackMenu->title().compare(toQString(name), Qt::CaseInsensitive) != 0) {
		createMenu(name);
	}
	if (!m_stackMenu) return;
	m_stackMenu->clear();
	const QStringList itemList = menuItemList(items);
	const QStringList messageList = menuMessageList(messages);
	for (int i = 0; i < itemList.size(); i++) {
		const QString item = itemList[i].trimmed();
		if (item.isEmpty()) continue;
		if (item == "-") {
			m_stackMenu->addSeparator();
			continue;
		}
		const std::string message = i < messageList.size() ? fromQString(messageList[i].trimmed()) : std::string();
		QAction *action = m_stackMenu->addAction(item);
		armMenuItem(action, message);
	}
}

void ZacCardWindow::putMenu(const std::string &name, const std::string &items, int mode,
		const std::string &messages) {
	if (!m_stackMenu || m_stackMenu->title().compare(toQString(name), Qt::CaseInsensitive) != 0) {
		createMenu(name);
	}
	if (!m_stackMenu) return;
	const QStringList itemList = menuItemList(items);
	const QStringList messageList = menuMessageList(messages);
	for (int i = 0; i < itemList.size(); i++) {
		const QString item = itemList[i].trimmed();
		if (item.isEmpty()) continue;
		if (item == "-") {
			QAction *separator = new QAction(m_stackMenu);
			separator->setSeparator(true);
			if (mode == 2) {
				const QList<QAction *> actions = m_stackMenu->actions();
				m_stackMenu->insertAction(actions.isEmpty() ? nullptr : actions.first(), separator);
			} else {
				m_stackMenu->addAction(separator);
			}
			continue;
		}
		const std::string message = i < messageList.size() ? fromQString(messageList[i].trimmed()) : std::string();
		QAction *action = new QAction(item, m_stackMenu);
		armMenuItem(action, message);
		if (mode == 2) {
			const QList<QAction *> actions = m_stackMenu->actions();
			m_stackMenu->insertAction(actions.isEmpty() ? nullptr : actions.first(), action);
		} else {
			m_stackMenu->addAction(action);
		}
	}
}

void ZacCardWindow::doMenu(const std::string &item) {
	const QString wanted = toQString(item);
	if (wanted.compare("Quit HyperCard", Qt::CaseInsensitive) == 0
			|| wanted.compare("Quit ZacCard", Qt::CaseInsensitive) == 0) {
		/* Home's doMenu handler has already shown its closing screen; let the
		 * current handler finish before closing the windows it belongs to. */
		QTimer::singleShot(0, qApp, [] {
			for (ZacCardWindow *w : std::vector<ZacCardWindow *>(s_windows)) w->close();
			qApp->quit();
		});
		return;
	}
	if (m_stackMenu) {
		const QString wanted = toQString(item);
		for (QAction *action : m_stackMenu->actions()) {
			if (!action->isSeparator() && action->text().compare(wanted, Qt::CaseInsensitive) == 0) {
				action->trigger();
				return;
			}
		}
	}
	/* HyperCard's own menu commands that stacks call by name. */
	if (wanted.compare("Find...", Qt::CaseInsensitive) == 0) {
		bool ok = false;
		const QString text = QInputDialog::getText(this, "Find", "Find:", QLineEdit::Normal, QString(), &ok);
		if (ok && !text.isEmpty()) {
			if (!findText(fromQString(text), std::string(), false)) {
				Alert::ask("Not found.", "OK", QString());
			}
		}
	} else if (wanted.compare("Compact Stack", Qt::CaseInsensitive) == 0) {
		compactStack();
	} else if (wanted.compare("Delete Card", Qt::CaseInsensitive) == 0) {
		deleteCard();
	} else if (wanted.compare("New Card", Qt::CaseInsensitive) == 0) {
		newCard();
	} else if (wanted.compare("New Background", Qt::CaseInsensitive) == 0) {
		newBackground();
	} else if (wanted.compare("New Button", Qt::CaseInsensitive) == 0) {
		newPart(true);
	} else if (wanted.compare("New Field", Qt::CaseInsensitive) == 0) {
		newPart(false);
	} else if (wanted.compare("Card Info...", Qt::CaseInsensitive) == 0) {
		showCardInfo();
	} else if (wanted.compare("Bkgnd Info...", Qt::CaseInsensitive) == 0) {
		showBackgroundInfo();
	} else if (wanted.compare("Stack Info...", Qt::CaseInsensitive) == 0) {
		showStackInfo();
	} else if (wanted.compare("Select", Qt::CaseInsensitive) == 0) {
		/* HyperCard's Select menu command picks up the card picture; the
		 * tool becomes Lasso only when there is artwork to select. */
		auto hasArtwork = [this](int bitmapId) {
			if (!bitmapId) return false;
			MaskedBitmap bitmap;
			std::string error;
			if (!m_stack->bitmap(bitmapId, bitmap, error)) return false;
			for (uint8_t pixel : bitmap.image) {
				if (pixel) return true;
			}
			return false;
		};
		setTool(hasArtwork(card().bitmapId) || hasArtwork(background().bitmapId)
			? Tool::Lasso : Tool::Select);
	} else if (wanted.compare("Copy Picture", Qt::CaseInsensitive) == 0) {
		if (m_view && m_view->hasPixelSelection()) m_view->copySelection(false);
	}
}

std::string ZacCardWindow::openStacks() {
	/* Frontmost first, as HyperCard's "the stacks" has it.  Lines are the
	 * stacks' long names in HFS colon form: Addresses' wrongStack()
	 * compares itself with line 1, and Home's Help handler looks for
	 * ":<stack name>" at the end. */
	std::string out;
	std::vector<ZacCardWindow *> ordered;
	if (s_active) ordered.push_back(s_active);
	for (ZacCardWindow *w : s_windows) {
		if (w != s_active.data()) ordered.push_back(w);
	}
	for (ZacCardWindow *w : ordered) {
		if (!out.empty()) out += "\r";
		if (w->m_path.isEmpty()) {
			out += fromQString(w->shortStackName());
		} else {
			out += fromQString(QString(w->m_path).replace('/', ':'));
		}
	}
	return out;
}

std::string ZacCardWindow::stacksInUse() {
	std::string out;
	for (ZacCardWindow *w : s_inUse) {
		if (!w) continue;
		if (!out.empty()) out += "\r";
		if (w->m_path.isEmpty()) {
			out += fromQString(w->shortStackName());
		} else {
			out += fromQString(QString(w->m_path).replace('/', ':'));
		}
	}
	return out;
}

std::vector<ObjectRef> ZacCardWindow::usedStacks() {
	std::vector<ObjectRef> out;
	for (ZacCardWindow *w : s_inUse) {
		if (!w || w->m_windowId == m_windowId) continue;
		ObjectRef ref;
		ref.kind = ObjectRef::Kind::Stack;
		ref.stackWindow = w->m_windowId;
		out.push_back(ref);
	}
	return out;
}

bool ZacCardWindow::startUsingStack(const std::string &rawName, bool thisStack,
		std::string &error) {
	error.clear();
	const std::string wanted = thisStack ? std::string() : stackReferenceName(rawName);
	if (!thisStack && wanted.empty()) {
		error = "Can't start using that stack.";
		return false;
	}
	const auto matches = [&](ZacCardWindow *w) {
		if (!w) return false;
		if (thisStack) return w == this;
		const QString q = toQString(wanted);
		if (w->shortStackName().compare(q, Qt::CaseInsensitive) == 0 ||
				w->stackName().compare(q, Qt::CaseInsensitive) == 0) {
			return true;
		}
		if (w->m_path.isEmpty()) return false;
		const QString mac = QString::fromStdString(macPath(w->m_path));
		if (mac.compare(q, Qt::CaseInsensitive) == 0 ||
				w->m_path.compare(q, Qt::CaseInsensitive) == 0) {
			return true;
		}
		return QFileInfo(q).isFile()
			&& QFileInfo(w->m_path).canonicalFilePath() == QFileInfo(q).canonicalFilePath();
	};
	ZacCardWindow *target = nullptr;
	if (thisStack) {
		target = this;
	} else {
		for (ZacCardWindow *w : s_windows) {
			if (matches(w)) {
				target = w;
				break;
			}
		}
	}
	if (!target) {
		if (s_inUse.size() >= 16) {
			error = "The maximum number of stacks are already in use.";
			return false;
		}
		const QString path = findStackFile(QString::fromStdString(wanted));
		if (path.isEmpty()) {
			error = "Can't start using that stack.";
			return false;
		}
		const QString canonical = QFileInfo(path).canonicalFilePath();
		for (ZacCardWindow *w : s_windows) {
			if (!w->m_path.isEmpty()
					&& QFileInfo(w->m_path).canonicalFilePath() == canonical) {
				target = w;
				break;
			}
		}
		if (!target) {
			target = ZacCardWindow::open(path, false, true);
			if (!target) {
				error = "Can't start using that stack.";
				return false;
			}
			/* open() registered the new library at the front already. */
			return true;
		}
	}
	s_inUse.erase(std::remove(s_inUse.begin(), s_inUse.end(), target), s_inUse.end());
	s_inUse.insert(s_inUse.begin(), target);
	return true;
}

bool ZacCardWindow::stopUsingStack(const std::string &rawName, bool thisStack) {
	const std::string wanted = thisStack ? std::string() : stackReferenceName(rawName);
	ZacCardWindow *target = nullptr;
	if (thisStack) {
		target = this;
	} else if (!wanted.empty()) {
		const QString q = toQString(wanted);
		for (ZacCardWindow *w : s_inUse) {
			if (!w) continue;
			const bool nameMatch = w->shortStackName().compare(q, Qt::CaseInsensitive) == 0
				|| w->stackName().compare(q, Qt::CaseInsensitive) == 0;
			const QString mac = w->m_path.isEmpty() ? QString()
				: QString::fromStdString(macPath(w->m_path));
			const bool pathMatch = !mac.isEmpty()
				&& (mac.compare(q, Qt::CaseInsensitive) == 0
					|| w->m_path.compare(q, Qt::CaseInsensitive) == 0);
			if (nameMatch || pathMatch) {
				target = w;
				break;
			}
		}
	}
	if (!target) return false;
	s_inUse.erase(std::remove(s_inUse.begin(), s_inUse.end(), target), s_inUse.end());
	if (target != this && target->m_autoLibrary && !target->isVisible()) {
		/* A stack opened only to be a library goes away when no longer
		 * used; one the user opened as a window stays open. */
		QPointer<ZacCardWindow> guard(target);
		QTimer::singleShot(0, target, [guard] {
			if (guard && !guard->isVisible()) guard->close();
		});
	}
	return true;
}

std::string ZacCardWindow::openWindows() {
	QStringList names;
	for (ZacCardWindow *w : s_windows) names << w->windowTitle();
	std::vector<XcmdClient::WindowInfo> helperWindows;
	std::string helperError;
	if (m_xcmd && m_xcmd->running() && m_xcmd->windows(helperWindows, helperError)) {
		for (const XcmdClient::WindowInfo &info : helperWindows) {
			const QString title = toQString(info.title);
			if (!title.isEmpty() && !names.contains(title)) names << title;
		}
	}
	for (const auto &picture : m_pictureWindows) {
		if (!picture) continue;
		const QString title = toQString(picture->name);
		if (!title.isEmpty() && !names.contains(title)) names << title;
	}
	for (const char *standard : { "Message", "Message Watcher", "Variable Watcher", "Tools",
			"Patterns", "Scroll", "FatBits" }) {
		if (!names.contains(standard)) names << standard;
	}
	for (QWidget *widget : QApplication::topLevelWidgets()) {
		const QString title = widget->windowTitle();
		if (!title.isEmpty() && !names.contains(title) && widget->isVisible()) names << title;
	}
	return fromQString(names.join('\r'));
}

std::string ZacCardWindow::menuNames() {
	std::string out;
	for (QAction *action : menuBar()->actions()) {
		if (action->isSeparator() || action->text().isEmpty()) continue;
		if (!out.empty()) out += ",";
		out += fromQString(action->text());
	}
	return out;
}

bool ZacCardWindow::hasMenu(const std::string &name) {
	const QString wanted = toQString(name);
	for (QAction *action : menuBar()->actions()) {
		if (!action->isSeparator() && action->text().compare(wanted, Qt::CaseInsensitive) == 0) return true;
	}
	return false;
}

int ZacCardWindow::menuItemCount(const std::string &name) {
	const QString wanted = toQString(name);
	for (QAction *top : menuBar()->actions()) {
		if (!top->menu() || top->text().compare(wanted, Qt::CaseInsensitive) != 0) continue;
		int count = 0;
		for (QAction *action : top->menu()->actions()) {
			if (!action->isSeparator()) count++;
		}
		return count;
	}
	return 0;
}

bool ZacCardWindow::hasMenuItem(const std::string &menu, const std::string &item) {
	return findMenuItemAction(menuBar(), menu, item) != nullptr;
}

std::string ZacCardWindow::menuItems(const std::string &name) {
	const QString wanted = toQString(name);
	for (QAction *top : menuBar()->actions()) {
		if (!top->menu() || top->text().compare(wanted, Qt::CaseInsensitive) != 0) continue;
		QStringList items;
		for (QAction *action : top->menu()->actions()) {
			items << (action->isSeparator() ? QStringLiteral("-") : action->text());
		}
		return fromQString(items.join('\r'));
	}
	return {};
}

std::string ZacCardWindow::resolveWindowName(const std::string &name) {
	const std::string trimmed = trimmedAscii(name);
	if (trimmed.empty()) return name;
	bool digits = true;
	for (char ch : trimmed) {
		if (ch < '0' || ch > '9') { digits = false; break; }
	}
	if (!digits) return name;
	double number = 0;
	if (!toNumber(trimmed, number)) return name;
	const int index = int(number);
	if (index < 1) return name;
	const std::string windows = openWindows();
	size_t start = 0;
	int line = 1;
	while (start <= windows.size()) {
		size_t end = windows.find('\r', start);
		if (end == std::string::npos) end = windows.size();
		if (line == index) return windows.substr(start, end - start);
		if (end == windows.size()) break;
		start = end + 1;
		line++;
	}
	return name;
}

bool ZacCardWindow::hasWindow(const std::string &rawName) {
	const std::string resolved = resolveWindowName(rawName);
	const QString wanted = toQString(resolved);
	if (findPictureWindow(resolved)) return true;
	if (CustomPalette *palette = findCustomPalette(resolved)) return palette->widget != nullptr;
	if (wanted.compare("Message Watcher", Qt::CaseInsensitive) == 0
			|| wanted.compare("Variable Watcher", Qt::CaseInsensitive) == 0
			|| wanted.compare("Patterns", Qt::CaseInsensitive) == 0) return true;
	for (ZacCardWindow *w : s_windows) {
		if (w->windowTitle().compare(wanted, Qt::CaseInsensitive) == 0
				|| w->shortStackName().compare(wanted, Qt::CaseInsensitive) == 0) {
			return true;
		}
	}
	std::vector<XcmdClient::WindowInfo> helperWindows;
	std::string helperError;
	if (m_xcmd && m_xcmd->running() && m_xcmd->windows(helperWindows, helperError)) {
		for (const XcmdClient::WindowInfo &info : helperWindows) {
			if (QString::fromStdString(info.title).compare(wanted, Qt::CaseInsensitive) == 0) {
				return true;
			}
		}
	}
	for (QWidget *widget : QApplication::topLevelWidgets()) {
		if (widget->windowTitle().compare(wanted, Qt::CaseInsensitive) == 0) return true;
	}
	return false;
}

std::string ZacCardWindow::stackScript(const std::string &name) {
	const QString wanted = toQString(name);
	for (ZacCardWindow *w : s_windows) {
		if (w->shortStackName().compare(wanted, Qt::CaseInsensitive) == 0
				|| w->stackName().compare(wanted, Qt::CaseInsensitive) == 0) {
			return w->m_stack->script;
		}
	}
	return {};
}

bool ZacCardWindow::fontExists(const std::string &name, const std::string &size) {
	(void)size;
	/* ZacCard substitutes Mac fonts (see CardRenderer::fontFamily); a font
	 * counts as present when its substitute is installed. */
	return QFontDatabase::hasFamily(CardRenderer::fontFamily(name));
}

static QAction *findMenuItemAction(QMenuBar *bar, const std::string &menuName,
		const std::string &item) {
	const QString wantedMenu = toQString(menuName);
	double number = 0;
	const bool numeric = toNumber(item, number) && number >= 1 && number <= 100000
		&& number == std::floor(number);
	for (QAction *top : bar->actions()) {
		if (!top->menu() || top->text().compare(wantedMenu, Qt::CaseInsensitive) != 0) continue;
		if (item == "__last__" || item == "__first__" || item == "__middle__") {
			std::vector<QAction *> items;
			for (QAction *candidate : top->menu()->actions()) {
				if (!candidate->isSeparator()) items.push_back(candidate);
			}
			if (items.empty()) return nullptr;
			if (item == "__last__") return items.back();
			if (item == "__first__") return items.front();
			return items[items.size() / 2];
		}
		const QString wantedItem = toQString(item);
		int seen = 0;
		for (QAction *candidate : top->menu()->actions()) {
			if (candidate->isSeparator()) continue;
			if (numeric) {
				if (++seen == int(number)) return candidate;
			} else if (candidate->text().compare(wantedItem, Qt::CaseInsensitive) == 0) {
				return candidate;
			}
		}
		return nullptr;
	}
	return nullptr;
}

void ZacCardWindow::setMenuItem(const std::string &menuName, const std::string &item,
		const std::string &property, const std::string &value) {
	QAction *action = findMenuItemAction(menuBar(), menuName, item);
	if (!action) return;
	const bool on = lowerAscii(value) == "true";
	if (property == "checkmark") {
		action->setCheckable(true);
		action->setChecked(on);
	} else if (property == "enabled") {
		action->setEnabled(on);
	} else if (property == "name") {
		action->setText(toQString(value));
	} else if (property == "menumessage" || property == "message" || property == "menumsg") {
		armMenuItem(action, value);
	} else if (property == "cmdchar" || property == "commandchar") {
		const QString key = value.empty() ? QString() : toQString(value.substr(0, 1));
		action->setProperty("hcCommandChar", key);
		if (key.isEmpty()) action->setShortcut(QKeySequence());
		else action->setShortcut(QKeySequence(QString("Ctrl+") + key));
	}
}

void ZacCardWindow::deleteMenuItem(const std::string &menuName, const std::string &item) {
	const QString wantedMenu = toQString(menuName);
	for (QAction *top : menuBar()->actions()) {
		if (!top->menu() || top->text().compare(wantedMenu, Qt::CaseInsensitive) != 0) continue;
		QAction *action = findMenuItemAction(menuBar(), menuName, item);
		if (!action) return;
		top->menu()->removeAction(action);
		action->deleteLater();
		return;
	}
}

bool ZacCardWindow::menuItemProperty(const std::string &menuName, const std::string &item,
		const std::string &property, std::string &value) {
	const std::string prop = lowerAscii(property);
	QAction *action = findMenuItemAction(menuBar(), menuName, item);
	if (!action) {
		/* Old library stacks query the Books menu from openBackground before
		 * the stack creates it; HyperCard reported the item as off. */
		if (prop == "checkmark") value = "false";
		else if (prop == "enabled") value = "true";
		else value.clear();
		return prop == "checkmark" || prop == "enabled" || prop == "name"
			|| prop == "menumsg" || prop == "menumessage" || prop == "message"
			|| prop == "cmdchar" || prop == "commandchar";
	}
	if (prop == "checkmark") value = action->isChecked() ? "true" : "false";
	else if (prop == "enabled") value = action->isEnabled() ? "true" : "false";
	else if (prop == "name") value = fromQString(action->text());
	else if (prop == "menumsg" || prop == "menumessage" || prop == "message") {
		value = fromQString(action->property("hcMessage").toString());
	} else if (prop == "cmdchar" || prop == "commandchar") {
		value = fromQString(action->property("hcCommandChar").toString());
	} else {
		return false;
	}
	return true;
}

bool ZacCardWindow::answerFile(const std::string &prompt, const std::string &filter,
		std::string &path) {
	QString selected;
	const QString title = prompt.empty() ? QString("Open") : toQString(prompt);
	if (filter == "STAK") {
		selected = QFileDialog::getOpenFileName(this, title,
			QFileInfo(m_path).absolutePath(), "HyperCard stacks (*)");
	} else if (filter == "APPL") {
		selected = QFileDialog::getOpenFileName(this, title,
			QFileInfo(m_path).absolutePath(), "Applications (*)");
	} else {
		selected = QFileDialog::getOpenFileName(this, title, QFileInfo(m_path).absolutePath());
	}
	if (selected.isEmpty()) return false;
	/* HyperTalk stacks parse file names with HFS colons: Home's
	 * lastHCItem(":", name) expects the short name after the last colon.
	 * ZacCard shows the picker in Unix paths, so give scripts the colon
	 * form they were written for. */
	path = fromQString(QString(selected).replace('/', ':'));
	return true;
}

bool ZacCardWindow::answerFolder(const std::string &prompt, std::string &path) {
	const QString title = prompt.empty() ? QString("Choose Folder") : toQString(prompt);
	const QString selected = QFileDialog::getExistingDirectory(this, title,
		QFileInfo(m_path).absolutePath());
	if (selected.isEmpty()) return false;
	path = fromQString(QString(selected).replace('/', ':'));
	return true;
}

bool ZacCardWindow::answerProgram(const std::string &prompt, const std::string &processType,
		std::string &path) {
	const QString title = prompt.empty() ? QString("Choose Program") : toQString(prompt);
	const QString filter = processType == "APPL" ? "Applications (*)" : QString();
	const QString selected = QFileDialog::getOpenFileName(this, title,
		QFileInfo(m_path).absolutePath(), filter);
	if (selected.isEmpty()) return false;
	path = fromQString(QString(selected).replace('/', ':'));
	return true;
}

bool ZacCardWindow::askPassword(const std::string &prompt, const std::string &initial,
		std::string &reply) {
	bool ok = false;
	const QString text = QInputDialog::getText(this, "Password", toQString(prompt),
		QLineEdit::Password, toQString(initial), &ok);
	reply = fromQString(text);
	return ok;
}

QString ZacCardWindow::resolveTextFile(const QString &name, bool create) const {
	const QString wanted = name.trimmed();
	if (wanted.isEmpty()) return {};
	if (QFileInfo(wanted).isFile()) return QFileInfo(wanted).absoluteFilePath();
	if (wanted.startsWith(':')) {
		/* ask/answer file hand HyperTalk absolute paths as ":home:user:file". */
		QString native = wanted;
		native.replace(':', '/');
		return QFileInfo(native).absoluteFilePath();
	}
	if (QFileInfo(wanted).isAbsolute()) return QFileInfo(wanted).absoluteFilePath();
	const QString resolved = resolveMacFile(wanted);
	if (!resolved.isEmpty()) return QFileInfo(resolved).absoluteFilePath();
	if (!m_path.isEmpty()) {
		const QString candidate = QFileInfo(m_path).absolutePath() + "/" + wanted;
		if (QFileInfo::exists(candidate) || create) return QFileInfo(candidate).absoluteFilePath();
	}
	return create ? QFileInfo(wanted).absoluteFilePath() : QString();
}

bool ZacCardWindow::openTextFile(const std::string &name, std::string &error) {
	const QString path = resolveTextFile(toQString(name), true);
	if (path.isEmpty()) {
		error = "Can't open that file.";
		return false;
	}
	if (m_textFiles.count(path)) {
		error = "File is already open.";
		return false;
	}
	const bool existed = QFileInfo::exists(path);
	if (existed && !QFileInfo(path).isFile()) {
		error = "Can't open that file.";
		return false;
	}
	QFile file(path);
	bool readOnly = false;
	if (!file.open(QIODevice::ReadWrite)) {
		if (file.open(QIODevice::ReadOnly)) {
			readOnly = true;
		} else {
			error = existed ? "Can't open that file." : "Can't create that file.";
			return false;
		}
	}
	file.close();
	OpenTextFile open;
	open.readOnly = readOnly;
	m_textFiles[path] = open;
	error.clear();
	return true;
}

bool ZacCardWindow::readTextFile(const std::string &name, const TextReadRequest &request,
		std::string &data, std::string &error) {
	data.clear();
	const QString path = resolveTextFile(toQString(name), false);
	if (path.isEmpty()) {
		error = "File not open.";
		return false;
	}
	auto entry = m_textFiles.find(path);
	if (entry == m_textFiles.end()) {
		error = "File not open.";
		return false;
	}
	QFile file(path);
	if (!file.open(QIODevice::ReadOnly)) {
		error = "Can't open that file.";
		return false;
	}
	const qint64 size = file.size();
	qint64 pos = entry->second.readPosition;
	if (request.hasStart) {
		pos = request.start >= 0 ? qint64(request.start) : size + qint64(request.start);
	}
	pos = std::clamp<qint64>(pos, 0, size);
	if (!file.seek(pos)) {
		error = "Can't read from file.";
		return false;
	}
	const auto untilHere = [&](const QByteArray &chunk, qint64 &take) {
		take = chunk.size();
		for (qint64 i = 0; i < chunk.size(); i++) {
			if (request.until.find(chunk[size_t(i)]) != std::string::npos) {
				take = i + 1;
				return true;
			}
		}
		return false;
	};
	QByteArray bytes;
	if (request.hasCount && request.hasUntil && !request.until.empty()) {
		const qint64 count = std::max<qint64>(0, request.count);
		while (qint64(bytes.size()) < count) {
			const QByteArray chunk = file.read(std::min<qint64>(65536, count - qint64(bytes.size())));
			if (chunk.isEmpty()) break;
			qint64 take = 0;
			const bool found = untilHere(chunk, take);
			bytes.append(chunk.constData(), int(take));
			if (found) break;
		}
	} else if (request.hasCount) {
		bytes = file.read(std::max<qint64>(0, request.count));
	} else if (request.hasUntil && !request.until.empty()) {
		while (true) {
			const QByteArray chunk = file.read(65536);
			if (chunk.isEmpty()) break;
			qint64 take = 0;
			const bool found = untilHere(chunk, take);
			bytes.append(chunk.constData(), int(take));
			if (found) break;
		}
	} else {
		bytes = file.readAll();
	}
	entry->second.readPosition = pos + bytes.size();
	data.reserve(size_t(bytes.size()));
	for (char c : bytes) data += c == '\0' ? ' ' : c;
	error.clear();
	return true;
}

bool ZacCardWindow::writeTextFile(const std::string &name, const std::string &text,
		const TextWriteRequest &request, std::string &error) {
	const QString path = resolveTextFile(toQString(name), false);
	if (path.isEmpty()) {
		error = "File not open.";
		return false;
	}
	auto entry = m_textFiles.find(path);
	if (entry == m_textFiles.end()) {
		error = "File not open.";
		return false;
	}
	if (entry->second.readOnly) {
		error = "File is open read-only.";
		return false;
	}
	QFile file(path);
	if (!file.open(QIODevice::ReadWrite)) {
		error = "Can't open that file.";
		return false;
	}
	const qint64 size = file.size();
	qint64 pos = 0;
	bool truncate = false;
	if (request.hasOffset) {
		if (request.atEnd) pos = size;
		else pos = request.offset >= 0 ? qint64(request.offset)
			: size + qint64(request.offset);
		pos = std::clamp<qint64>(pos, 0, size);
		entry->second.written = true;
	} else if (!entry->second.written) {
		truncate = true;
		entry->second.written = true;
	} else {
		pos = std::clamp<qint64>(entry->second.writePosition, 0, size);
	}
	if (truncate && !file.resize(0)) {
		error = "Error writing to file \"" + name + "\".";
		return false;
	}
	if (!file.seek(pos)) {
		error = "Can't write to that file.";
		return false;
	}
	const QByteArray bytes(text.data(), qsizetype(text.size()));
	const qint64 written = file.write(bytes);
	if (written != qint64(bytes.size()) || !file.flush()) {
		error = "Error writing to file \"" + name + "\".";
		return false;
	}
	entry->second.writePosition = pos + written;
	error.clear();
	return true;
}

bool ZacCardWindow::closeTextFile(const std::string &name, std::string &error) {
	const QString path = resolveTextFile(toQString(name), false);
	auto entry = path.isEmpty() ? m_textFiles.end() : m_textFiles.find(path);
	if (entry == m_textFiles.end()) {
		error = "File not open.";
		return false;
	}
	m_textFiles.erase(entry);
	error.clear();
	return true;
}

std::string ZacCardWindow::openDocument(const std::string &name, const std::string &withApp,
		bool stackOnly) {
	QString path = resolveMacFile(toQString(name));
	if (path.isEmpty()) path = findStackFile(toQString(name));
	if (path.isEmpty() || !QFileInfo(path).isFile()) return "File not found.";
	QFile probe(path);
	if (probe.open(QIODevice::ReadOnly)) {
		const QByteArray head = probe.read(128);
		const bool isStack = (head.size() >= 8 && head.mid(4, 4) == "STAK")
			|| (head.size() >= 72 && head.mid(65, 4) == "STAK");
		if (isStack) {
			if (ZacCardWindow::open(path)) return {};
			return "The stack couldn't be opened.";
		}
	}
	if (!stackOnly && isPictFile(path)) {
		return showPicture(fromQString(path), "file", "zoom", true, 0, false);
	}
	QString type;
#ifdef Q_OS_LINUX
	char buffer[32] = {};
	const ssize_t length = getxattr(QFile::encodeName(path).constData(), "hfs.type", buffer,
		sizeof(buffer) - 1);
	if (length > 0 && length < ssize_t(sizeof(buffer))) type = QString::fromLatin1(buffer, int(length));
#endif
	std::string appLower = lowerAscii(trimmedAscii(withApp));
	if (appLower.find(':') != std::string::npos) {
		const size_t colon = appLower.rfind(':');
		appLower = appLower.substr(colon + 1);
	}
	const bool textApp = appLower == "simpletext" || appLower == "teachtext"
		|| appLower == "textedit" || appLower == "scriptable text editor"
		|| appLower == "styled text editor";
	if (type == "APPL" || (!withApp.empty() && !textApp)) {
		const QString title = QFileInfo(path).completeBaseName();
		Alert::ask(QString("“%1” is a standalone classic Macintosh application (a Farallon "
			"MediaTracks tutorial) and can't run in ZacCard.").arg(title), "OK", QString());
		return "The file is a classic Macintosh application.";
	}
	QFile document(path);
	if (document.open(QIODevice::ReadOnly)) {
		const QByteArray bytes = document.read(8 * 1024 * 1024 + 1);
		bool text = !bytes.isEmpty() && bytes.size() <= 8 * 1024 * 1024;
		for (int i = 0; text && i < std::min<int>(int(bytes.size()), 4096); i++) {
			if (bytes.at(i) == '\0') text = false;
		}
		if (text && (withApp.empty() || textApp)) {
			const QString title = QFileInfo(path).fileName();
			for (QWidget *top : QApplication::topLevelWidgets()) {
				if (top->objectName() == "textDocumentWindow"
						&& top->windowTitle().compare(title, Qt::CaseInsensitive) == 0) {
					top->show();
					top->raise();
					return {};
				}
			}
			auto *viewer = new QWidget(this, Qt::Window);
			viewer->setAttribute(Qt::WA_DeleteOnClose);
			viewer->setObjectName("textDocumentWindow");
			viewer->setWindowTitle(title);
			auto *layout = new QVBoxLayout(viewer);
			layout->setContentsMargins(0, 0, 0, 0);
			auto *edit = new QPlainTextEdit(viewer);
			edit->setReadOnly(true);
			edit->setPlainText(toQString(std::string(bytes.constData(), size_t(bytes.size()))));
			layout->addWidget(edit);
			viewer->resize(480, 360);
			viewer->show();
			viewer->raise();
			return {};
		}
	}
	return "ZacCard doesn't know how to open this file.";
}

void ZacCardWindow::mousePosition(int &h, int &v) {
	const QPoint at = m_view ? m_view->mapFromGlobal(QCursor::pos()) : QPoint(0, 0);
	h = at.x();
	v = at.y();
}

bool ZacCardWindow::mouseDown() {
	return QApplication::mouseButtons() & Qt::LeftButton;
}

bool ZacCardWindow::modifierDown(const std::string &key) {
	const Qt::KeyboardModifiers modifiers = QGuiApplication::keyboardModifiers()
		| m_syntheticModifiers;
	if (key == "optionkey") return modifiers & Qt::AltModifier;
	if (key == "shiftkey") return modifiers & Qt::ShiftModifier;
	if (key == "commandkey") return modifiers & (Qt::ControlModifier | Qt::MetaModifier);
	return false;
}

long long ZacCardWindow::freeDiskSpace() {
	const QStorageInfo info(QDir::rootPath());
	return info.isValid() ? info.bytesAvailable() : 0;
}

void ZacCardWindow::pumpEvents() {
	QApplication::processEvents(QEventLoop::AllEvents, 5);
}

void ZacCardWindow::showTemplatePalette(const std::string &topName, const std::string &bottomName,
		int x, int y) {
	if (m_templatePalette) {
		m_templatePalette->show();
		m_templatePalette->raise();
		return;
	}
	auto *panel = new QWidget(this, Qt::Tool | Qt::FramelessWindowHint
		| Qt::WindowStaysOnTopHint);
	panel->setWindowTitle("StackTemplatePal");
	auto *layout = new QVBoxLayout(panel);
	layout->setContentsMargins(4, 4, 4, 4);
	layout->setSpacing(3);
	auto send = [this](const char *message) {
		sendMessage(thisCard(), message, {}, false);
	};
	auto *create = new QPushButton(toQString(topName), panel);
	create->setObjectName("createStack");
	create->setMinimumHeight(34);
	QObject::connect(create, &QPushButton::clicked, panel, [send] { send("createStack"); });
	layout->addWidget(create);
	auto *nav = new QHBoxLayout;
	auto *prev = new QPushButton("◀", panel);
	auto *next = new QPushButton("▶", panel);
	QObject::connect(prev, &QPushButton::clicked, panel, [send] { send("goPrev"); });
	QObject::connect(next, &QPushButton::clicked, panel, [send] { send("goNext"); });
	nav->addWidget(prev);
	nav->addWidget(next);
	layout->addLayout(nav);
	auto *bottom = new QPushButton(toQString(bottomName), panel);
	bottom->setObjectName("bottom");
	QObject::connect(bottom, &QPushButton::clicked, panel, [send] { send("goCategories"); });
	layout->addWidget(bottom);
	auto *home = new QPushButton("Home", panel);
	QObject::connect(home, &QPushButton::clicked, panel, [send] { send("goHome"); });
	layout->addWidget(home);
	auto *info = new QPushButton("About Template", panel);
	QObject::connect(info, &QPushButton::clicked, panel, [send] { send("showInfo"); });
	layout->addWidget(info);
	auto *close = new QPushButton("Close Palette", panel);
	QObject::connect(close, &QPushButton::clicked, panel, [this, panel, send] {
		send("paletteDismiss");
		panel->hide();
	});
	layout->addWidget(close);
	panel->adjustSize();
	if (x == 0 && y == 0) {
		panel->move(geometry().right() - panel->width() - 20, geometry().top() + 80);
	} else {
		panel->move(x, y);
	}
	panel->show();
	m_templatePalette = panel;
}

std::string ZacCardWindow::windowLocation() {
	if (!m_view) return "0,0";
	const QPoint at = m_view->mapToGlobal(QPoint(0, 0));
	return std::to_string(at.x()) + "," + std::to_string(at.y());
}

bool ZacCardWindow::windowVisible(const std::string &rawName) {
	const std::string name = resolveWindowName(rawName);
	const QString wanted = toQString(name);
	if (const ZacPictureWindow *picture = findPictureWindow(name)) return picture->visible;
	if (wanted.compare("Message Watcher", Qt::CaseInsensitive) == 0) return m_messageWatcher && m_messageWatcher->isVisible();
	if (wanted.compare("Variable Watcher", Qt::CaseInsensitive) == 0) return m_variableWatcher && m_variableWatcher->isVisible();
	if (wanted.compare("Patterns", Qt::CaseInsensitive) == 0) return m_patternsPalette && m_patternsPalette->isVisible();
	if (CustomPalette *palette = findCustomPalette(name)) return palette->widget && palette->widget->isVisible();
	if (m_templatePalette && m_templatePalette->windowTitle().compare(wanted, Qt::CaseInsensitive) == 0) {
		return m_templatePalette->isVisible();
	}
	if (m_generalPalette && m_generalPalette->windowTitle().compare(wanted, Qt::CaseInsensitive) == 0) {
		return m_generalPalette->isVisible();
	}
	std::vector<XcmdClient::WindowInfo> helperWindows;
	std::string helperError;
	if (m_xcmd && m_xcmd->running() && m_xcmd->windows(helperWindows, helperError)) {
		for (const XcmdClient::WindowInfo &info : helperWindows) {
			if (QString::fromStdString(info.title).compare(wanted, Qt::CaseInsensitive) == 0) {
				return info.visible;
			}
		}
	}
	for (QWidget *widget : QApplication::topLevelWidgets()) {
		if (widget->windowTitle().compare(wanted, Qt::CaseInsensitive) == 0) return widget->isVisible();
	}
	return false;
}

void ZacCardWindow::showGeneralPalette(const std::string &center, int x, int y) {
	if (m_generalPalette) {
		m_generalPalette->show();
		m_generalPalette->raise();
		return;
	}
	auto *panel = new QWidget(this, Qt::Tool | Qt::FramelessWindowHint
		| Qt::WindowStaysOnTopHint);
	panel->setWindowTitle("GeneralPalette");
	auto *layout = new QVBoxLayout(panel);
	layout->setContentsMargins(4, 4, 4, 4);
	layout->setSpacing(3);
	auto send = [this](const char *message) {
		sendMessage(thisCard(), message, {}, false);
	};
	auto *categories = new QPushButton(toQString(center), panel);
	categories->setMinimumHeight(32);
	QObject::connect(categories, &QPushButton::clicked, panel, [send] { send("goCategories"); });
	layout->addWidget(categories);
	auto *nav = new QHBoxLayout;
	auto *prev = new QPushButton("◀", panel);
	auto *next = new QPushButton("▶", panel);
	QObject::connect(prev, &QPushButton::clicked, panel, [send] { send("goPrev"); });
	QObject::connect(next, &QPushButton::clicked, panel, [send] { send("goNext"); });
	nav->addWidget(prev);
	nav->addWidget(next);
	layout->addLayout(nav);
	auto *hide = new QPushButton("Hide Palette", panel);
	QObject::connect(hide, &QPushButton::clicked, panel, [this, panel, send] {
		send("paletteDismiss");
		panel->hide();
	});
	layout->addWidget(hide);
	panel->adjustSize();
	if (x == 0 && y == 0) {
		panel->move(geometry().right() - panel->width() - 20, geometry().bottom() - panel->height() - 40);
	} else {
		panel->move(x, y);
	}
	panel->show();
	m_generalPalette = panel;
}

void ZacCardWindow::installColorTools(bool install) {
	ZacCardWindow *home = nullptr;
	for (ZacCardWindow *w : s_windows) {
		if (w->shortStackName().compare("Home", Qt::CaseInsensitive) == 0) home = w;
	}
	if (!home && openStack("Home")) {
		for (ZacCardWindow *w : s_windows) {
			if (w->shortStackName().compare("Home", Qt::CaseInsensitive) == 0) home = w;
		}
	}
	if (!home || home->m_stack->cards.empty()) return;
	Card &first = home->m_stack->cards[0];
	first.parts.erase(std::remove_if(first.parts.begin(), first.parts.end(),
		[](const Part &part) {
			return part.isButton && (part.name == "Color Tools"
				|| part.name == "Color Tools are ON" || part.name == "Color Tools are OFF");
		}), first.parts.end());
	const std::string marker = "-- Start Color Tools\r"
		"on StartColorTools\r  openColorTools\rend StartColorTools\r"
		"-- End Color Tools\r";
	const std::string start = "-- Start Color Tools";
	const std::string end = "-- End Color Tools";
	size_t at = home->m_stack->script.find(start);
	if (at != std::string::npos) {
		size_t finish = home->m_stack->script.find(end, at);
		if (finish != std::string::npos) {
			finish = home->m_stack->script.find('\r', finish);
			home->m_stack->script.erase(at, finish == std::string::npos
				? std::string::npos : finish - at + 1);
		}
	}
	if (install) {
		Part button;
		int id = std::max(first.nextPartId, 1);
		for (const Part &part : first.parts) id = std::max(id, part.id + 1);
		first.nextPartId = id + 1;
		button.id = id;
		button.isButton = true;
		button.rect = Rect{ 56, 198, 104, 302 };
		button.style = PartStyle::Standard;
		button.showName = true;
		button.autoHilite = true;
		button.fontId = 3;
		button.textSize = 12;
		button.lineHeight = 16;
		button.name = "Color Tools";
		button.script = "on mouseUp\r  openColorTools\rend mouseUp";
		first.parts.push_back(button);
		home->m_stack->script += marker;
	}
	home->m_engine.clearCache();
	home->touch();
	home->refresh();
}

std::vector<ColorObject> *ZacCardWindow::addColorObjects(bool background, int layerId) {
	if (background) return &m_stack->colorBackgrounds[layerId];
	return &m_stack->colorCards[layerId];
}

ColorObject *ZacCardWindow::selectedAddColorObject() {
	if (!m_addColorObject.active) return nullptr;
	const bool bg = m_addColorObject.background;
	const int currentLayer = bg ? background().id : card().id;
	if (m_addColorObject.layerId != currentLayer) return nullptr;
	auto &map = bg ? m_stack->colorBackgrounds : m_stack->colorCards;
	auto it = map.find(m_addColorObject.layerId);
	if (it == map.end()) return nullptr;
	if (m_addColorObject.index < 0 || m_addColorObject.index >= int(it->second.size())) return nullptr;
	return &it->second[size_t(m_addColorObject.index)];
}

void ZacCardWindow::clearAddColorSelection() {
	m_addColorTarget = ObjectRef();
	m_addColorObject = {};
	updateAddColorPalette();
}

void ZacCardWindow::updateAddColorPalette() {
	if (!m_addColorPalette) return;
	for (int mode = 1; mode <= 4; mode++) {
		if (auto *button = m_addColorPalette->findChild<QPushButton *>(
				QString("addColorMode%1").arg(mode))) {
			QSignalBlocker block(button);
			button->setChecked(m_addColorMode == mode);
		}
	}
	const Part *selectedPart = m_addColorTarget.valid() ? findPart(m_addColorTarget) : nullptr;
	ColorObject *selectedObject = selectedAddColorObject();
	std::string description;
	if (selectedPart) {
		description = std::string(selectedPart->isButton ? "Button" : "Field")
			+ " \"" + selectedPart->name + "\"";
	} else if (selectedObject) {
		switch (selectedObject->type) {
		case ColorObject::Type::Button: description = "Button color overlay"; break;
		case ColorObject::Type::Field: description = "Field color overlay"; break;
		case ColorObject::Type::Rectangle: description = "Color rectangle"; break;
		case ColorObject::Type::Picture:
			description = "Picture \"" + selectedObject->picture + "\"";
			break;
		}
	}
	std::string hint;
	switch (m_addColorMode) {
	case 1: hint = "Click a button, then choose a color."; break;
	case 2: hint = "Click a field, then choose a color."; break;
	case 3: hint = "Click a picture overlay, then choose a color. Double-click the Pict button to place a picture."; break;
	case 4: hint = "Click a color rectangle, then choose a color. Double-click the Rect button to create one."; break;
	default: hint = "Choose a color overlay."; break;
	}
	if (m_addColorHint) m_addColorHint->setText(toQString(hint));
	if (m_addColorStatus) {
		m_addColorStatus->setText(description.empty() ? "No color overlay selected."
			: toQString("Selected: " + description));
	}
	const bool hasSelection = selectedPart != nullptr || selectedObject != nullptr;
	for (const char *name : { "addColorDelete", "addColorFront", "addColorBack",
			"addColorForward", "addColorBackward", "addColorItemInfo" }) {
		if (auto *button = m_addColorPalette->findChild<QPushButton *>(name)) {
			button->setEnabled(hasSelection);
		}
	}
}

void ZacCardWindow::addColorClick(QPoint at) {
	if (!m_addColorActive) return;
	sendMessage(thisCard(), "AddColorClick",
		{ std::to_string(at.x()), std::to_string(at.y()) }, true);
	/* Keep our own target too: if the stack's AddColorClick handler is
	 * missing or does not select anything, the palette still has an object. */
	m_addColorTarget = ObjectRef();
	m_addColorObject = {};
	if (m_addColorMode == 1 || m_addColorMode == 2) {
		bool background = false;
		const Part *part = m_view ? m_view->partAt(at, background) : nullptr;
		if (part && ((m_addColorMode == 1 && part->isButton)
				|| (m_addColorMode == 2 && !part->isButton))) {
			m_addColorTarget = partRef(*part, background);
		}
	} else if (m_addColorMode == 3 || m_addColorMode == 4) {
		const auto pickIn = [&](bool bg, int layerId) {
			const auto &map = bg ? m_stack->colorBackgrounds : m_stack->colorCards;
			auto it = map.find(layerId);
			if (it == map.end()) return false;
			const std::vector<ColorObject> &objects = it->second;
			for (int i = int(objects.size()) - 1; i >= 0; i--) {
				const ColorObject &object = objects[size_t(i)];
				if (object.hidden) continue;
				const bool matches = m_addColorMode == 4
					? object.type == ColorObject::Type::Rectangle
					: object.type == ColorObject::Type::Picture;
				if (!matches) continue;
				QRect r(object.rect.left, object.rect.top,
					object.rect.width(), object.rect.height());
				if (object.type == ColorObject::Type::Picture && r.isEmpty()) {
					const QImage image = resolveColorPicture(object);
					r = QRect(object.rect.left, object.rect.top,
						image.width(), image.height());
				}
				if (!r.contains(at)) continue;
				m_addColorObject = { true, bg, layerId, i };
				return true;
			}
			return false;
		};
		/* Color Tools checks the background first, then the card (unless
		 * editing the background), so a card overlay wins over a background one. */
		pickIn(true, background().id);
		if (!m_state.editBackground) pickIn(false, card().id);
	}
	updateAddColorPalette();
	refresh();
}

void ZacCardWindow::addColorPress(QPoint at) {
	addColorClick(at);
	m_addColorDrag = {};
	const QRect selected = addColorSelectionRect();
	if (selected.isEmpty() || !selected.contains(at)) return;
	AddColorDragState state;
	state.start = at;
	state.originalRect = selected;
	const int tx = std::min(4, std::max(1, selected.width() / 4));
	const int ty = std::min(4, std::max(1, selected.height() / 4));
	const bool small = selected.width() <= 8 && selected.height() <= 8;
	const bool nearLeft = !small && at.x() - selected.left() <= tx;
	const bool nearRight = !small && selected.right() - at.x() <= tx;
	const bool nearTop = !small && at.y() - selected.top() <= ty;
	const bool nearBottom = !small && selected.bottom() - at.y() <= ty;
	if (nearLeft && nearTop) state.mode = AddColorDragState::Mode::TopLeft;
	else if (nearRight && nearTop) state.mode = AddColorDragState::Mode::TopRight;
	else if (nearLeft && nearBottom) state.mode = AddColorDragState::Mode::BottomLeft;
	else if (nearRight && nearBottom) state.mode = AddColorDragState::Mode::BottomRight;
	else if (nearLeft) state.mode = AddColorDragState::Mode::Left;
	else if (nearRight) state.mode = AddColorDragState::Mode::Right;
	else if (nearTop) state.mode = AddColorDragState::Mode::Top;
	else if (nearBottom) state.mode = AddColorDragState::Mode::Bottom;
	else state.mode = AddColorDragState::Mode::Move;
	if (m_addColorTarget.valid()) {
		if (const Part *part = findPart(m_addColorTarget)) {
			state.isPart = true;
			state.background = m_addColorTarget.backgroundPart;
			state.partBackground = m_addColorTarget.backgroundPart;
			state.layerId = m_addColorTarget.layerId;
			state.partId = part->id;
		}
	} else if (selectedAddColorObject()) {
		state.background = m_addColorObject.background;
		state.layerId = m_addColorObject.layerId;
		state.index = m_addColorObject.index;
	}
	if (!state.isPart && state.index < 0) return;
	state.active = true;
	m_addColorDrag = state;
}

void ZacCardWindow::addColorDragMove(QPoint at) {
	if (!m_addColorDrag.active) return;
	const QPoint delta = at - m_addColorDrag.start;
	if (!m_addColorDrag.undoStarted && delta != QPoint(0, 0)) {
		beginUndo(m_addColorDrag.mode == AddColorDragState::Mode::Move
			? "Move Color Overlay" : "Resize Color Overlay");
		m_addColorDrag.undoStarted = true;
	}
	const QRect orig = m_addColorDrag.originalRect;
	int left = orig.left(), top = orig.top();
	int right = orig.left() + orig.width(), bottom = orig.top() + orig.height();
	using Mode = AddColorDragState::Mode;
	const Mode mode = m_addColorDrag.mode;
	if (mode == Mode::Move) {
		const int dx = std::clamp(delta.x(), -left, std::max(-left, m_stack->width - right));
		const int dy = std::clamp(delta.y(), -top, std::max(-top, m_stack->height - bottom));
		left += dx;
		right += dx;
		top += dy;
		bottom += dy;
	} else {
		const bool moveLeft = mode == Mode::Left || mode == Mode::TopLeft || mode == Mode::BottomLeft;
		const bool moveRight = mode == Mode::Right || mode == Mode::TopRight || mode == Mode::BottomRight;
		const bool moveTop = mode == Mode::Top || mode == Mode::TopLeft || mode == Mode::TopRight;
		const bool moveBottom = mode == Mode::Bottom || mode == Mode::BottomLeft || mode == Mode::BottomRight;
		if (moveLeft) left = std::clamp(left + delta.x(), 0, right - 1);
		if (moveRight) right = std::clamp(right + delta.x(), left + 1, m_stack->width);
		if (moveTop) top = std::clamp(top + delta.y(), 0, bottom - 1);
		if (moveBottom) bottom = std::clamp(bottom + delta.y(), top + 1, m_stack->height);
	}
	if (m_addColorDrag.undoStarted) {
		const Rect rect{ top, left, bottom, right };
		if (m_addColorDrag.isPart) {
			// Find the part directly in its layer so button/field kind doesn't matter.
			Layer *layer = m_addColorDrag.partBackground
				? static_cast<Layer *>(m_stack->background(m_addColorDrag.layerId))
				: (m_stack->cardIndexById(m_addColorDrag.layerId) >= 0
					? static_cast<Layer *>(&m_stack->cards[size_t(m_stack->cardIndexById(m_addColorDrag.layerId))])
					: nullptr);
			if (layer) {
				for (Part &part : layer->parts) {
					if (part.id == m_addColorDrag.partId) {
						part.rect = rect;
						break;
					}
				}
			}
		} else if (ColorObject *object = selectedAddColorObject()) {
			if (object->type == ColorObject::Type::Rectangle
					|| object->type == ColorObject::Type::Picture) {
				object->rect = rect;
			}
		}
		m_colorDirty = true;
		touch();
		refresh();
	}
}

void ZacCardWindow::addColorDragRelease(QPoint at) {
	if (!m_addColorDrag.active) return;
	addColorDragMove(at);
	m_addColorDrag = {};
	updateAddColorPalette();
	refresh();
}

QRect ZacCardWindow::addColorSelectionRect() {
	if (!m_addColorActive) return {};
	if (m_addColorTarget.valid()) {
		if (const Part *part = findPart(m_addColorTarget)) {
			return QRect(part->rect.left, part->rect.top,
				part->rect.width(), part->rect.height());
		}
		return {};
	}
	if (ColorObject *object = selectedAddColorObject()) {
		if (object->type == ColorObject::Type::Button || object->type == ColorObject::Type::Field) {
			const bool bg = m_addColorObject.background;
			const Layer *layer = bg ? static_cast<const Layer *>(m_stack->background(m_addColorObject.layerId))
				: (m_stack->cardIndexById(m_addColorObject.layerId) >= 0
					? static_cast<const Layer *>(&m_stack->cards[size_t(m_stack->cardIndexById(m_addColorObject.layerId))])
					: nullptr);
			if (!layer) return {};
			for (const Part &part : layer->parts) {
				if (part.id == object->id) {
					return QRect(part.rect.left, part.rect.top,
						part.rect.width(), part.rect.height());
				}
			}
			return {};
		}
		QRect r(object->rect.left, object->rect.top,
			object->rect.width(), object->rect.height());
		if (object->type == ColorObject::Type::Picture && r.isEmpty()) {
			const QImage image = resolveColorPicture(*object);
			r = QRect(object->rect.left, object->rect.top, image.width(), image.height());
		}
		return r;
	}
	return {};
}

void ZacCardWindow::applyAddColorPaletteColor(const QColor &color) {
	m_addColorCurrent = color;
	const ColorRGB rgb{ uint16_t(color.red() * 257), uint16_t(color.green() * 257),
		uint16_t(color.blue() * 257) };
	if (m_addColorTarget.valid()) {
		const Part *part = findPart(m_addColorTarget);
		if (!part) return;
		std::vector<ColorObject> &objects = m_addColorTarget.backgroundPart
			? m_stack->colorBackgrounds[m_addColorTarget.layerId]
			: m_stack->colorCards[m_addColorTarget.layerId];
		const ColorObject::Type type = part->isButton ? ColorObject::Type::Button
			: ColorObject::Type::Field;
		bool found = false;
		beginUndo("Color Object");
		for (ColorObject &object : objects) {
			if (object.type == type && object.id == part->id) {
				object.color = rgb;
				object.hidden = false;
				found = true;
			}
		}
		if (!found) {
			ColorObject object;
			object.type = type;
			object.id = part->id;
			object.color = rgb;
			objects.push_back(object);
		}
		m_colorDirty = true;
		touch();
		refresh();
		updateAddColorPalette();
		return;
	}
	if (ColorObject *object = selectedAddColorObject()) {
		if (object->type == ColorObject::Type::Rectangle
				|| object->type == ColorObject::Type::Button
				|| object->type == ColorObject::Type::Field) {
			beginUndo("Color Object");
			object->color = rgb;
			object->hidden = false;
			m_colorDirty = true;
			touch();
			refresh();
		}
		updateAddColorPalette();
	}
}

void ZacCardWindow::newAddColorRectangle() {
	const bool bg = m_state.editBackground;
	const int layerId = bg ? background().id : card().id;
	beginUndo("Color Rectangle");
	std::vector<ColorObject> &objects = *addColorObjects(bg, layerId);
	ColorObject object;
	object.type = ColorObject::Type::Rectangle;
	const int width = 60, height = 40;
	const int left = std::max(0, (m_stack->width - width) / 2);
	const int top = std::max(0, (m_stack->height - height) / 2);
	object.rect = Rect{ top, left, top + height, left + width };
	object.color = ColorRGB{ uint16_t(m_addColorCurrent.red() * 257),
		uint16_t(m_addColorCurrent.green() * 257),
		uint16_t(m_addColorCurrent.blue() * 257) };
	objects.push_back(object);
	m_addColorTarget = ObjectRef();
	m_addColorObject = { true, bg, layerId, int(objects.size()) - 1 };
	m_colorDirty = true;
	touch();
	refresh();
	updateAddColorPalette();
}

bool ZacCardWindow::placeAddColorPicture(const std::string &name, bool file) {
	if (name.empty()) return false;
	ColorObject object;
	object.type = ColorObject::Type::Picture;
	object.picture = name;
	object.pictureFile = file;
	const QImage image = resolveColorPicture(object);
	if (image.isNull()) return false;
	const int width = image.width(), height = image.height();
	const int left = std::max(0, (m_stack->width - width) / 2);
	const int top = std::max(0, (m_stack->height - height) / 2);
	object.rect = Rect{ top, left, top + height, left + width };
	const bool bg = m_state.editBackground;
	const int layerId = bg ? background().id : card().id;
	beginUndo("Place Color Picture");
	std::vector<ColorObject> &objects = *addColorObjects(bg, layerId);
	objects.push_back(object);
	m_addColorTarget = ObjectRef();
	m_addColorObject = { true, bg, layerId, int(objects.size()) - 1 };
	m_colorDirty = true;
	touch();
	refresh();
	updateAddColorPalette();
	return true;
}

void ZacCardWindow::placeAddColorPictureDialog() {
	QDialog dialog(this);
	dialog.setWindowTitle("Select a Picture to Place");
	auto *layout = new QVBoxLayout(&dialog);
	layout->addWidget(new QLabel("PICT resources in this stack:", &dialog));
	auto *list = new QListWidget(&dialog);
	list->setObjectName("addColorPictureList");
	list->setMinimumSize(280, 180);
	for (const Resource &res : m_stack->resources.all()) {
		if (res.type != fourCC("PICT")) continue;
		if (!res.name.empty() && res.name[0] == '\x95') continue; /* bullet names */
		const std::string label = res.name.empty() ? std::to_string(res.id) : res.name;
		auto *item = new QListWidgetItem(toQString(label), list);
		item->setData(Qt::UserRole, toQString(label));
	}
	layout->addWidget(list, 1);
	auto *buttons = new QHBoxLayout;
	auto *place = new QPushButton("Place", &dialog);
	place->setObjectName("addColorPlaceButton");
	auto *fileButton = new QPushButton("PICT File…", &dialog);
	fileButton->setObjectName("addColorPlaceFileButton");
	auto *cancel = new QPushButton("Cancel", &dialog);
	buttons->addWidget(place);
	buttons->addWidget(fileButton);
	buttons->addStretch(1);
	buttons->addWidget(cancel);
	layout->addLayout(buttons);
	QObject::connect(place, &QPushButton::clicked, &dialog, [&] {
		if (list->currentItem()) dialog.accept();
	});
	QObject::connect(list, &QListWidget::itemDoubleClicked, &dialog, [&] { dialog.accept(); });
	QObject::connect(fileButton, &QPushButton::clicked, &dialog, [&] { dialog.done(2); });
	QObject::connect(cancel, &QPushButton::clicked, &dialog, &QDialog::reject);
	if (list->count() > 0) list->setCurrentRow(0);
	const int result = dialog.exec();
	if (result == QDialog::Accepted && list->currentItem()) {
		placeAddColorPicture(fromQString(list->currentItem()->data(Qt::UserRole).toString()),
			false);
	} else if (result == 2) {
		const QString path = QFileDialog::getOpenFileName(this, "Place PICT File",
			QFileInfo(m_path).absolutePath(), "PICT files (*.pict *.PICT *.pct);;All files (*)");
		if (path.isEmpty()) return;
		const QString name = QFileInfo(path).fileName();
		if (resolveMacFile(name).isEmpty()) placeAddColorPicture(fromQString(path), true);
		else placeAddColorPicture(fromQString(name), true);
	}
}

void ZacCardWindow::deleteAddColorSelection() {
	if (m_addColorTarget.valid()) {
		const Part *part = findPart(m_addColorTarget);
		if (!part) return;
		const bool bg = m_addColorTarget.backgroundPart;
		const int layerId = m_addColorTarget.layerId;
		std::vector<ColorObject> &objects = *addColorObjects(bg, layerId);
		const ColorObject::Type type = part->isButton ? ColorObject::Type::Button
			: ColorObject::Type::Field;
		const int partId = part->id;
		const bool present = std::any_of(objects.begin(), objects.end(),
			[type, partId](const ColorObject &object) {
				return object.type == type && object.id == partId;
			});
		if (!present) return;
		beginUndo("Remove Color Object");
		objects.erase(std::remove_if(objects.begin(), objects.end(),
			[type, partId](const ColorObject &object) {
				return object.type == type && object.id == partId;
			}), objects.end());
		m_colorDirty = true;
		touch();
		refresh();
		updateAddColorPalette();
		return;
	}
	ColorObject *object = selectedAddColorObject();
	if (!object) return;
	const bool bg = m_addColorObject.background;
	const int layerId = m_addColorObject.layerId;
	const int index = m_addColorObject.index;
	beginUndo("Remove Color Object");
	std::vector<ColorObject> &objects = *addColorObjects(bg, layerId);
	if (index >= 0 && index < int(objects.size())) {
		objects.erase(objects.begin() + index);
	}
	m_addColorObject = {};
	m_colorDirty = true;
	touch();
	refresh();
	updateAddColorPalette();
}

void ZacCardWindow::moveAddColorSelection(const std::string &selector) {
	std::string layerName;
	int index = 0;
	if (selectedAddColorObject()) {
		layerName = m_addColorObject.background ? "bg" : "cd";
		index = m_addColorObject.index + 1;
	} else if (m_addColorTarget.valid()) {
		const Part *part = findPart(m_addColorTarget);
		if (!part) return;
		layerName = m_addColorTarget.backgroundPart ? "bg" : "cd";
		const std::string found = addColor(part->isButton ? "getButtonIndex" : "getFieldIndex",
			{ layerName, std::to_string(part->id) });
		index = std::atoi(found.c_str());
		if (index <= 0) return;
	} else {
		return;
	}
	const std::string result = addColor(selector, { layerName, std::to_string(index) });
	if (m_addColorObject.active && !result.empty()) {
		m_addColorObject.index = std::atoi(result.c_str()) - 1;
	}
	refresh();
	updateAddColorPalette();
}

void ZacCardWindow::editAddColorSelectionInfo() {
	const Part *part = m_addColorTarget.valid() ? findPart(m_addColorTarget) : nullptr;
	ColorObject *selected = part ? nullptr : selectedAddColorObject();
	if (!part && !selected) return;
	const bool bg = part ? m_addColorTarget.backgroundPart
		: (selected ? m_addColorObject.background : m_state.editBackground);
	const int layerId = part ? m_addColorTarget.layerId
		: (selected ? m_addColorObject.layerId : (bg ? background().id : card().id));
	ColorObject current;
	if (selected) {
		current = *selected;
	} else if (part) {
		current.type = part->isButton ? ColorObject::Type::Button : ColorObject::Type::Field;
		current.id = part->id;
		const auto &map = bg ? m_stack->colorBackgrounds : m_stack->colorCards;
		auto it = map.find(layerId);
		if (it != map.end()) {
			for (const ColorObject &object : it->second) {
				if (object.type == current.type && object.id == current.id) {
					current = object;
					break;
				}
			}
		}
	}
	QString title;
	switch (current.type) {
	case ColorObject::Type::Button: title = "Button Info"; break;
	case ColorObject::Type::Field: title = "Field Info"; break;
	case ColorObject::Type::Rectangle: title = "Rectangle Info"; break;
	case ColorObject::Type::Picture: title = "Picture Info"; break;
	}
	QDialog dialog(this);
	dialog.setWindowTitle(title);
	auto *layout = new QVBoxLayout(&dialog);
	auto *form = new QFormLayout;
	layout->addLayout(form);
	auto *red = new QSpinBox(&dialog);
	auto *green = new QSpinBox(&dialog);
	auto *blue = new QSpinBox(&dialog);
	for (QSpinBox *spin : { red, green, blue }) {
		spin->setRange(0, 65535);
		spin->setSingleStep(256);
	}
	red->setValue(current.color.red);
	green->setValue(current.color.green);
	blue->setValue(current.color.blue);
	form->addRow("Red", red);
	form->addRow("Green", green);
	form->addRow("Blue", blue);
	QSpinBox *bevel = new QSpinBox(&dialog);
	bevel->setRange(0, 6);
	bevel->setValue(current.bevel);
	if (current.type != ColorObject::Type::Picture) form->addRow("Bevel", bevel);
	QSpinBox *x = nullptr, *y = nullptr, *w = nullptr, *h = nullptr;
	QCheckBox *transparent = nullptr;
	if (current.type == ColorObject::Type::Rectangle || current.type == ColorObject::Type::Picture) {
		x = new QSpinBox(&dialog);
		y = new QSpinBox(&dialog);
		w = new QSpinBox(&dialog);
		h = new QSpinBox(&dialog);
		for (QSpinBox *spin : { x, y, w, h }) spin->setRange(-4000, 8000);
		int width = current.rect.width(), height = current.rect.height();
		if (current.type == ColorObject::Type::Picture && (width <= 0 || height <= 0)) {
			ColorObject probe = current;
			const QImage image = resolveColorPicture(probe);
			if (!image.isNull()) {
				width = image.width();
				height = image.height();
			}
		}
		x->setValue(current.rect.left);
		y->setValue(current.rect.top);
		w->setValue(std::max(0, width));
		h->setValue(std::max(0, height));
		form->addRow("X", x);
		form->addRow("Y", y);
		form->addRow("Width", w);
		form->addRow("Height", h);
		if (current.type == ColorObject::Type::Picture) {
			transparent = new QCheckBox("Transparent", &dialog);
			transparent->setChecked(current.transparent);
			form->addRow(transparent);
		}
	}
	auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dialog);
	QObject::connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
	QObject::connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
	layout->addWidget(buttons);
	if (dialog.exec() != QDialog::Accepted) return;
	beginUndo("Change Color Object");
	ColorObject *target = nullptr;
	std::vector<ColorObject> *objects = addColorObjects(bg, layerId);
	if (selected) {
		if (m_addColorObject.index >= 0
				&& m_addColorObject.index < int(objects->size())) {
			target = &(*objects)[size_t(m_addColorObject.index)];
		}
	} else if (part) {
		for (ColorObject &object : *objects) {
			if (object.type == current.type && object.id == current.id) {
				target = &object;
				break;
			}
		}
		if (!target) {
			objects->push_back(current);
			target = &objects->back();
		}
	}
	if (target) {
		target->color = ColorRGB{ uint16_t(red->value()), uint16_t(green->value()),
			uint16_t(blue->value()) };
		target->bevel = bevel->value();
		target->hidden = false;
		if (x && y && w && h) {
			target->rect = Rect{ y->value(), x->value(),
				y->value() + h->value(), x->value() + w->value() };
		}
		if (transparent) target->transparent = transparent->isChecked();
		m_colorDirty = true;
		touch();
		refresh();
		updateAddColorPalette();
	}
}

void ZacCardWindow::openPictEditor() {
	ColorObject *selected = selectedAddColorObject();
	const bool hasPicture = selected && selected->type == ColorObject::Type::Picture;
	QImage image;
	bool isResource = false;
	int resourceId = 0;
	std::string resourceName;
	QString filePath;
	QString title = "PICT Editor - Untitled";
	if (hasPicture) {
		ColorObject probe = *selected;
		image = resolveColorPicture(probe, &isResource);
		if (image.isNull()) {
			Alert::ask("The picture couldn't be opened.", "OK", QString());
			return;
		}
		title = "PICT Editor - " + toQString(selected->picture);
		if (isResource) {
			const Resource *res = m_stack->resources.findNamed(fourCC("PICT"), selected->picture);
			if (!res) {
				char *end = nullptr;
				const long id = std::strtol(selected->picture.c_str(), &end, 10);
				if (end && *end == 0 && end != selected->picture.c_str()) {
					res = m_stack->resources.find(fourCC("PICT"), int(id));
				}
			}
			if (res) {
				resourceId = res->id;
				resourceName = res->name;
			} else {
				isResource = false;
			}
		}
		if (!isResource) {
			filePath = resolveMacFile(toQString(selected->picture));
			if (filePath.isEmpty()) {
				Alert::ask("The picture file couldn't be found.", "OK", QString());
				return;
			}
		}
	} else {
		image = QImage(200, 150, QImage::Format_ARGB32);
		image.fill(Qt::white);
	}
	const bool newPicture = !hasPicture;
	if (newPicture) {
		int maxId = 127;
		for (const Resource &res : m_stack->resources.all()) {
			if (res.type == fourCC("PICT")) maxId = std::max(maxId, int(res.id));
		}
		resourceId = maxId + 1;
		int n = 1;
		while (m_stack->resources.findNamed(fourCC("PICT"), "Picture " + std::to_string(n))) n++;
		resourceName = "Picture " + std::to_string(n);
		title = "PICT Editor - " + toQString(resourceName);
	}
	QPointer<ZacCardWindow> self(this);
	auto *editor = new PictEditorWindow(this, title, image);
	if (newPicture || isResource) {
		editor->saveCallback = [self, resourceId, resourceName](const QImage &img,
				QString &error) -> bool {
			if (!self) return false;
			const QByteArray data = encodePict(img, false);
			if (data.isEmpty()) {
				error = "The picture is empty or too large.";
				return false;
			}
			self->m_stack->resources.set(fourCC("PICT"), resourceId, resourceName,
				Bytes(data.begin(), data.end()));
			self->m_colorDirty = true;
			self->touch();
			self->m_renderer.clearCache();
			self->refresh();
			self->updateAddColorPalette();
			return true;
		};
	} else {
		const bool pictFile = isPictFile(filePath);
		editor->saveCallback = [self, filePath, pictFile](const QImage &img,
				QString &error) -> bool {
			if (!self) return false;
			QSaveFile file(filePath);
			if (!file.open(QIODevice::WriteOnly)) {
				error = file.errorString();
				return false;
			}
			if (pictFile) {
				const QByteArray data = encodePict(img, true);
				if (data.isEmpty()) {
					error = "The picture is empty or too large.";
					return false;
				}
				if (file.write(data) != data.size()) {
					error = file.errorString();
					return false;
				}
			} else {
				QBuffer buffer;
				buffer.open(QIODevice::WriteOnly);
				const QByteArray suffix = QFileInfo(filePath).suffix().toLower().toLatin1();
				if (!img.save(&buffer, suffix.isEmpty() ? "PNG" : suffix.constData())) {
					error = "This image format can't be written.";
					return false;
				}
				if (file.write(buffer.data()) != buffer.data().size()) {
					error = file.errorString();
					return false;
				}
			}
			if (!file.commit()) {
				error = file.errorString();
				return false;
			}
			self->m_colorDirty = true;
			self->touch();
			self->m_renderer.clearCache();
			self->refresh();
			return true;
		};
	}
	editor->show();
	editor->raise();
	editor->activateWindow();
}

void ZacCardWindow::addColorDoubleClick(QPoint at) {
	if (!m_addColorActive) return;
	addColorClick(at);
	if (selectedAddColorObject() || m_addColorTarget.valid()) {
		editAddColorSelectionInfo();
		return;
	}
	if (m_addColorMode == 4) newAddColorRectangle();
	else if (m_addColorMode == 3) placeAddColorPictureDialog();
}

void ZacCardWindow::showAddColorPalette() {
	if (m_addColorPalette) {
		m_addColorPalette->show();
		m_addColorPalette->raise();
		m_addColorActive = true;
		setTool(Tool::Browse);
		updateAddColorPalette();
		return;
	}
	setTool(Tool::Browse);
	m_state.color = true;
	m_addColorMode = 1;
	m_addColorTarget = ObjectRef();
	m_addColorObject = {};
	auto *panel = new QWidget(this, Qt::Tool | Qt::FramelessWindowHint
		| Qt::WindowStaysOnTopHint);
	panel->setWindowTitle("AddColor");
	auto *layout = new QVBoxLayout(panel);
	layout->setContentsMargins(5, 5, 5, 5);
	layout->setSpacing(3);
	auto *hint = new QLabel(panel);
	hint->setWordWrap(true);
	hint->setMaximumWidth(220);
	m_addColorHint = hint;
	layout->addWidget(hint);
	auto *status = new QLabel("No color overlay selected.", panel);
	status->setObjectName("addColorStatus");
	status->setWordWrap(true);
	status->setMaximumWidth(220);
	m_addColorStatus = status;
	layout->addWidget(status);
	auto *modes = new QHBoxLayout;
	const auto setMode = [this](int mode) {
		const bool changed = m_addColorMode != mode;
		m_addColorMode = mode;
		if (changed) {
			m_addColorTarget = ObjectRef();
			m_addColorObject = {};
		}
		sendMessage(thisCard(), "AddColorMode", { std::to_string(mode) }, true);
		updateAddColorPalette();
	};
	struct ModeButton : QPushButton {
		using QPushButton::QPushButton;
		std::function<void()> onDoubleClick;
		void mouseDoubleClickEvent(QMouseEvent *event) override {
			if (onDoubleClick) onDoubleClick();
			else QPushButton::mouseDoubleClickEvent(event);
		}
	};
	for (const auto &[label, mode] : std::vector<std::pair<const char *, int>>{
			{ "Button", 1 }, { "Field", 2 }, { "Pict", 3 }, { "Rect", 4 } }) {
		auto *button = new ModeButton(label, panel);
		button->setObjectName(QString("addColorMode%1").arg(mode));
		button->setCheckable(true);
		QObject::connect(button, &QPushButton::clicked, panel, [setMode, mode] { setMode(mode); });
		if (mode == 3) button->onDoubleClick = [this] { placeAddColorPictureDialog(); };
		if (mode == 4) button->onDoubleClick = [this] { newAddColorRectangle(); };
		modes->addWidget(button);
	}
	layout->addLayout(modes);
	auto *actions = new QGridLayout;
	actions->setSpacing(2);
	const auto addAction = [&](const char *text, const char *name,
			std::function<void()> action) {
		auto *button = new QPushButton(toQString(text), panel);
		button->setObjectName(name);
		QObject::connect(button, &QPushButton::clicked, panel, std::move(action));
		return button;
	};
	actions->addWidget(addAction("New Rect", "addColorNewRect", [this] { newAddColorRectangle(); }), 0, 0);
	actions->addWidget(addAction("Place Picture…", "addColorPlacePicture",
		[this] { placeAddColorPictureDialog(); }), 0, 1);
	actions->addWidget(addAction("Item Info…", "addColorItemInfo",
		[this] { editAddColorSelectionInfo(); }), 1, 0);
	actions->addWidget(addAction("Delete", "addColorDelete",
		[this] { deleteAddColorSelection(); }), 1, 1);
	actions->addWidget(addAction("Front", "addColorFront",
		[this] { moveAddColorSelection("moveToFront"); }), 2, 0);
	actions->addWidget(addAction("Back", "addColorBack",
		[this] { moveAddColorSelection("moveToBack"); }), 2, 1);
	actions->addWidget(addAction("Forward", "addColorForward",
		[this] { moveAddColorSelection("moveForward"); }), 3, 0);
	actions->addWidget(addAction("Backward", "addColorBackward",
		[this] { moveAddColorSelection("moveBackward"); }), 3, 1);
	actions->addWidget(addAction("Paint…", "addColorPaint",
		[this] { openPictEditor(); }), 4, 0, 1, 2);
	layout->addLayout(actions);
	auto *grid = new QGridLayout;
	grid->setSpacing(0);
	std::vector<QColor> colors;
	for (int r = 0; r < 6; r++) {
		for (int g = 0; g < 6; g++) {
			for (int b = 0; b < 6; b++) {
				colors.emplace_back(r * 255 / 5, g * 255 / 5, b * 255 / 5);
			}
		}
	}
	for (int i = 0; i < 40; i++) {
		const int gray = i * 255 / 39;
		colors.emplace_back(gray, gray, gray);
	}
	for (int i = 0; i < int(colors.size()); i++) {
		const QColor color = colors[size_t(i)];
		auto *swatch = new QPushButton(panel);
		swatch->setObjectName(QString("addColorSwatch_%1").arg(color.name().mid(1)));
		swatch->setFixedSize(13, 13);
		swatch->setFlat(true);
		swatch->setStyleSheet(QString("background:%1; border:0;").arg(color.name()));
		QObject::connect(swatch, &QPushButton::clicked, panel, [this, color] {
			const int r = color.red() * 257, g = color.green() * 257, b = color.blue() * 257;
			sendMessage(thisCard(), "AddColorColor",
				{ std::to_string(r), std::to_string(g), std::to_string(b) }, true);
			/* Also apply through the native database, so a stack with no
			 * Color Tools handlers (or a handler that did not select an
			 * object) still colors the object that was clicked. */
			applyAddColorPaletteColor(color);
			refresh();
		});
		grid->addWidget(swatch, i / 16, i % 16);
	}
	layout->addLayout(grid);
	auto *custom = new QPushButton("Custom Color…", panel);
	custom->setObjectName("addColorCustom");
	QObject::connect(custom, &QPushButton::clicked, panel, [this, panel] {
		const QColor color = QColorDialog::getColor(m_addColorCurrent, panel, "Color");
		if (!color.isValid()) return;
		const int r = color.red() * 257, g = color.green() * 257, b = color.blue() * 257;
		sendMessage(thisCard(), "AddColorColor",
			{ std::to_string(r), std::to_string(g), std::to_string(b) }, true);
		applyAddColorPaletteColor(color);
		refresh();
	});
	layout->addWidget(custom);
	auto *close = new QPushButton("Close Palette", panel);
	QObject::connect(close, &QPushButton::clicked, panel, [this, panel] {
		sendMessage(thisCard(), "AddColorClose", { "0", "0" }, true);
		panel->hide();
		m_addColorActive = false;
		m_addColorTarget = ObjectRef();
		m_addColorObject = {};
	});
	layout->addWidget(close);
	panel->adjustSize();
	panel->move(geometry().right() - panel->width() - 20, geometry().bottom() - panel->height() - 20);
	panel->show();
	m_addColorPalette = panel;
	m_addColorActive = true;
	updateAddColorPalette();
}

namespace {
class CustomPaletteWidget : public QWidget {
public:
	CustomPaletteWidget(const QImage &image, const std::vector<ZacCardWindow::CustomPaletteButton> &buttons,
			int hiliteMode, int hilited, bool transitory, QWidget *parent)
		: QWidget(parent, Qt::Tool | Qt::WindowStaysOnTopHint),
			m_image(image), m_buttons(buttons), m_hiliteMode(hiliteMode),
			m_hilited(hilited), m_transitory(transitory) {
		setObjectName("customPaletteWindow");
		setAttribute(Qt::WA_DeleteOnClose);
		setFixedSize(image.size());
	}
	std::function<void(int)> onCommand;
	std::function<void()> onClose;
	int hilitedButton() const { return m_transitory ? -1 : m_hilited; }
	void setHilitedButton(int value) {
		if (m_transitory) return;
		m_hilited = std::clamp(value, 0, int(m_buttons.size()));
		update();
	}
protected:
	void paintEvent(QPaintEvent *) override {
		QPainter p(this);
		p.drawImage(0, 0, m_image);
		const int highlight = m_transitory ? (m_pressed >= 0 ? m_pressed + 1 : 0) : m_hilited;
		if (highlight > 0 && highlight <= int(m_buttons.size())) {
			const QRect r = m_buttons[size_t(highlight - 1)].rect;
			p.setCompositionMode(QPainter::CompositionMode_Difference);
			if (m_hiliteMode == 1) {
				p.setBrush(Qt::NoBrush);
				p.setPen(QPen(Qt::white, 1));
				p.drawRect(r.adjusted(0, 0, -1, -1));
			} else {
				p.fillRect(r, Qt::white);
			}
			p.setCompositionMode(QPainter::CompositionMode_SourceOver);
		}
	}
	void mousePressEvent(QMouseEvent *event) override {
		if (event->button() != Qt::LeftButton) return;
		const QPoint pos = event->position().toPoint();
		m_pressed = -1;
		for (int i = 0; i < int(m_buttons.size()); i++) {
			if (m_buttons[size_t(i)].rect.contains(pos)) {
				m_pressed = i;
				break;
			}
		}
		update();
	}
	void mouseReleaseEvent(QMouseEvent *event) override {
		if (event->button() != Qt::LeftButton) return;
		const int pressed = m_pressed;
		m_pressed = -1;
		const QPoint pos = event->position().toPoint();
		if (pressed >= 0 && pressed < int(m_buttons.size())
				&& m_buttons[size_t(pressed)].rect.contains(pos)) {
			if (!m_transitory) m_hilited = pressed + 1;
			update();
			if (onCommand) onCommand(pressed);
		} else {
			update();
		}
	}
	void closeEvent(QCloseEvent *event) override {
		if (onClose) onClose();
		QWidget::closeEvent(event);
	}
private:
	QImage m_image;
	std::vector<ZacCardWindow::CustomPaletteButton> m_buttons;
	int m_hiliteMode = 0;
	int m_hilited = 0;
	bool m_transitory = false;
	int m_pressed = -1;
};
}

ZacCardWindow::CustomPalette *ZacCardWindow::findCustomPalette(const std::string &name) {
	auto it = m_customPalettes.find(lowerAscii(trimmedAscii(name)));
	return it == m_customPalettes.end() ? nullptr : &it->second;
}

void ZacCardWindow::createCustomPaletteWidget(CustomPalette &palette) {
	if (palette.widget) return;
	auto *widget = new CustomPaletteWidget(palette.image, palette.buttons, palette.hiliteMode,
		palette.hilitedButton, palette.type < 0, this);
	widget->setWindowTitle(toQString(palette.name));
	const std::string key = lowerAscii(trimmedAscii(palette.name));
	widget->onCommand = [this, key](int index) {
		auto it = m_customPalettes.find(key);
		if (it == m_customPalettes.end()) return;
		CustomPalette &pal = it->second;
		if (index < 0 || index >= int(pal.buttons.size())) return;
		const std::string message = pal.buttons[size_t(index)].message;
		ZacCardWindow *target = ZacCardWindow::active();
		if (!target) target = this;
		if (!message.empty()) target->runMessageBox(message);
	};
	widget->onClose = [this, key] {
		auto it = m_customPalettes.find(key);
		if (it == m_customPalettes.end()) return;
		const std::string name = it->second.name;
		const int id = it->second.windowId;
		if (auto *cw = static_cast<CustomPaletteWidget *>(it->second.widget.data())) {
			it->second.hilitedButton = cw->hilitedButton();
		}
		it->second.widget = nullptr;
		sendMessage(thisCard(), "closePalette", { name, std::to_string(id) }, true);
	};
	QObject::connect(widget, &QObject::destroyed, this, [this, key] {
		auto it = m_customPalettes.find(key);
		if (it != m_customPalettes.end()) it->second.widget = nullptr;
	});
	palette.widget = widget;
}

bool ZacCardWindow::showCustomPalette(const std::string &name, int x, int y, bool hasPoint) {
	const std::string key = lowerAscii(trimmedAscii(name));
	CustomPalette *existing = findCustomPalette(name);
	if (!existing) {
		const Resource *plte = m_stack->resources.findNamed(fourCC("PLTE"), name);
		if (!plte) {
			char *end = nullptr;
			const long id = std::strtol(name.c_str(), &end, 10);
			if (end && *end == 0 && end != name.c_str()) {
				plte = m_stack->resources.find(fourCC("PLTE"), int(id));
			}
		}
		if (!plte) {
			for (ZacCardWindow *w : s_inUse) {
				if (!w || w == this) continue;
				plte = w->m_stack->resources.findNamed(fourCC("PLTE"), name);
				if (plte) break;
			}
		}
		if (!plte) {
			for (ZacCardWindow *w : s_windows) {
				if (!w || w == this) continue;
				plte = w->m_stack->resources.findNamed(fourCC("PLTE"), name);
				if (plte) break;
			}
		}
		if (!plte || plte->data.size() < 24) return false;
		const Bytes &data = plte->data;
		Reader r(data);
		if (r.u16(0) != 0) return false;
		CustomPalette palette;
		palette.name = name;
		palette.type = r.s16(4);
		palette.hiliteMode = r.u16(6);
		palette.pictId = r.u16(8);
		const int vOffset = r.u16(10), hOffset = r.u16(12);
		const int buttonCount = r.u16(22);
		size_t pos = 24;
		for (int i = 0; i < buttonCount; i++) {
			if (!r.has(pos, 11)) break;
			const size_t start = pos;
			const int top = r.u16(pos), left = r.u16(pos + 2);
			const int bottom = r.u16(pos + 4), right = r.u16(pos + 6);
			pos += 8;
			pos += 2; /* reserved */
			const int length = r.u8(pos++);
			if (!r.has(pos, size_t(length))) break;
			CustomPaletteButton button;
			button.rect = QRect(left - hOffset, top - vOffset,
				std::max(0, right - left), std::max(0, bottom - top));
			button.message.assign(reinterpret_cast<const char *>(data.data() + pos), size_t(length));
			pos += size_t(length);
			if ((pos - start) % 2) pos++;
			palette.buttons.push_back(std::move(button));
		}
		const Resource *pict = nullptr;
		if (palette.pictId) pict = m_stack->resources.find(fourCC("PICT"), palette.pictId);
		if (!pict) pict = m_stack->resources.findNamed(fourCC("PICT"), name);
		if (!pict) {
			for (ZacCardWindow *w : s_inUse) {
				if (!w || w == this) continue;
				if (palette.pictId) pict = w->m_stack->resources.find(fourCC("PICT"), palette.pictId);
				if (!pict) pict = w->m_stack->resources.findNamed(fourCC("PICT"), name);
				if (pict) break;
			}
		}
		if (!pict) {
			for (ZacCardWindow *w : s_windows) {
				if (!w || w == this) continue;
				if (palette.pictId) pict = w->m_stack->resources.find(fourCC("PICT"), palette.pictId);
				if (!pict) pict = w->m_stack->resources.findNamed(fourCC("PICT"), name);
				if (pict) break;
			}
		}
		if (!pict) return false;
		palette.image = decodePict(QByteArray(reinterpret_cast<const char *>(pict->data.data()),
			qsizetype(pict->data.size())));
		if (palette.image.isNull()) return false;
		palette.hilitedButton = palette.type > 0 ? palette.type : 0;
		if (palette.hilitedButton > int(palette.buttons.size())) palette.hilitedButton = 0;
		palette.windowId = 9000 + int(m_customPalettes.size());
		palette.lastLoc = QPoint(10, 20);
		existing = &m_customPalettes.emplace(key, std::move(palette)).first->second;
	}
	const bool wasVisible = existing->widget && existing->widget->isVisible();
	createCustomPaletteWidget(*existing);
	if (hasPoint) existing->lastLoc = QPoint(x, y);
	const QPoint origin = m_view ? m_view->mapToGlobal(QPoint(0, 0))
		: mapToGlobal(QPoint(0, 0));
	existing->widget->move(origin + existing->lastLoc);
	existing->widget->show();
	existing->widget->raise();
	if (!wasVisible) {
		sendMessage(thisCard(), "openPalette", { existing->name,
			std::to_string(existing->windowId) }, true);
	}
	return true;
}

void ZacCardWindow::closeCustomPalette(const std::string &key) {
	auto it = m_customPalettes.find(key);
	if (it == m_customPalettes.end()) return;
	CustomPalette &palette = it->second;
	if (auto *widget = static_cast<CustomPaletteWidget *>(palette.widget.data())) {
		palette.hilitedButton = widget->hilitedButton();
		QObject::disconnect(widget, nullptr, this, nullptr);
		palette.widget = nullptr;
		widget->hide();
		widget->deleteLater();
	}
	sendMessage(thisCard(), "closePalette", { palette.name,
		std::to_string(palette.windowId) }, true);
}

bool ZacCardWindow::customPaletteProperty(const std::string &name, const std::string &rawProp,
		std::string &value) {
	CustomPalette *palette = findCustomPalette(name);
	if (!palette) return false;
	const std::string prop = lowerAscii(rawProp);
	auto widget = static_cast<CustomPaletteWidget *>(palette->widget.data());
	if (prop == "buttoncount") {
		value = std::to_string(palette->buttons.size());
	} else if (prop == "commands") {
		std::string commands;
		for (size_t i = 0; i < palette->buttons.size(); i++) {
			if (i) commands += "\r";
			commands += palette->buttons[i].message;
		}
		value = commands;
	} else if (prop == "hilitedbutton") {
		value = std::to_string(widget ? widget->hilitedButton() : palette->hilitedButton);
	} else if (prop == "properties") {
		value = "buttonCount,commands,hilitedButton,properties,rect,loc,visible";
	} else if (prop == "visible") {
		value = widget && widget->isVisible() ? "true" : "false";
	} else if (prop == "rect" || prop == "rectangle" || prop == "loc" || prop == "location") {
		QPoint pos = palette->lastLoc;
		QSize size = palette->image.size();
		if (widget) {
			const QPoint origin = m_view ? m_view->mapToGlobal(QPoint(0, 0))
				: mapToGlobal(QPoint(0, 0));
			pos = widget->mapToGlobal(QPoint(0, 0)) - origin;
			size = widget->size();
		}
		if (prop == "loc" || prop == "location") {
			value = std::to_string(pos.x()) + "," + std::to_string(pos.y());
		} else {
			value = std::to_string(pos.x()) + "," + std::to_string(pos.y()) + ","
				+ std::to_string(pos.x() + size.width()) + ","
				+ std::to_string(pos.y() + size.height());
		}
	} else {
		return false;
	}
	return true;
}

bool ZacCardWindow::setCustomPaletteProperty(const std::string &name, const std::string &rawProp,
		const std::string &value, std::string &error) {
	CustomPalette *palette = findCustomPalette(name);
	if (!palette) return false;
	const std::string prop = lowerAscii(rawProp);
	if (prop == "visible") {
		if (value == "true" || value == "1" || value == "yes") showWindow(name);
		else hideWindow(name);
		return true;
	}
	if (prop == "hilitedbutton") {
		double n = 0;
		if (toNumber(value, n)) {
			const int number = int(n);
			palette->hilitedButton = std::clamp(number, 0, int(palette->buttons.size()));
			if (auto *widget = static_cast<CustomPaletteWidget *>(palette->widget.data())) {
				widget->setHilitedButton(palette->hilitedButton);
			}
		}
		return true;
	}
	if (prop == "loc" || prop == "location" || prop == "rect" || prop == "rectangle") {
		QPoint pos = palette->lastLoc;
		if (prop == "loc" || prop == "location") {
			std::vector<int> n;
			if (!parseInts(value, n) || n.size() < 2) {
				error = "Expected a point here.";
				return true;
			}
			pos = QPoint(n[0], n[1]);
		} else {
			QRect r;
			if (!parsePictureRect(value, r)) {
				error = "Expected a rectangle here.";
				return true;
			}
			pos = r.topLeft();
		}
		palette->lastLoc = pos;
		if (palette->widget) {
			const QPoint origin = m_view ? m_view->mapToGlobal(QPoint(0, 0))
				: mapToGlobal(QPoint(0, 0));
			palette->widget->move(origin + pos);
		}
		return true;
	}
	return false;
}

namespace {
class PatternButton : public QPushButton {
public:
	PatternButton(int number, QWidget *parent) : QPushButton(parent), pattern(number) {
		setObjectName(QString("patternSwatch%1").arg(number));
		setFixedSize(28, 28);
		setFlat(true);
		setFocusPolicy(Qt::NoFocus);
		setToolTip(QString("Pattern %1 (double-click to edit)").arg(number));
	}
	int pattern = 1;
	std::array<uint8_t, 8> rows{};
	bool selected = false;
	std::function<void()> onDoubleClick;
protected:
	void paintEvent(QPaintEvent *) override {
		QPainter p(this);
		p.fillRect(rect(), Qt::white);
		const QRect inner = rect().adjusted(2, 2, -2, -2);
		for (int y = 0; y < 8; y++) {
			for (int x = 0; x < 8; x++) {
				if (rows[size_t(y)] & (0x80u >> x)) {
					p.fillRect(QRect(inner.left() + x * 3, inner.top() + y * 3, 3, 3), Qt::black);
				}
			}
		}
		p.setBrush(Qt::NoBrush);
		p.setPen(QPen(selected ? QColor(0, 0, 200) : QColor(110, 110, 110), selected ? 2 : 1));
		p.drawRect(rect().adjusted(0, 0, -1, -1));
	}
	void mouseDoubleClickEvent(QMouseEvent *event) override {
		if (onDoubleClick) onDoubleClick();
		else QPushButton::mouseDoubleClickEvent(event);
	}
};
}

void ZacCardWindow::ensurePatternsPalette() {
	if (m_patternsPalette) return;
	auto *panel = new QWidget(this, Qt::Tool | Qt::FramelessWindowHint
		| Qt::WindowStaysOnTopHint);
	panel->setObjectName("patternsPalette");
	panel->setWindowTitle("Patterns");
	auto *layout = new QVBoxLayout(panel);
	layout->setContentsMargins(4, 4, 4, 4);
	layout->setSpacing(3);
	auto *title = new QLabel("Patterns", panel);
	QFont titleFont = title->font();
	titleFont.setBold(true);
	title->setFont(titleFont);
	layout->addWidget(title);
	auto *grid = new QGridLayout;
	grid->setSpacing(2);
	for (int p = 1; p <= 40; p++) {
		auto *button = new PatternButton(p, panel);
		QObject::connect(button, &QPushButton::clicked, panel, [this, p] {
			m_state.pattern = p;
			refresh();
			updatePatternsPalette();
		});
		button->onDoubleClick = [this, p] { editPattern(p); };
		grid->addWidget(button, (p - 1) % 10, (p - 1) / 10);
	}
	layout->addLayout(grid);
	panel->adjustSize();
	panel->move(geometry().right() - panel->width() - 20, geometry().top() + 40);
	m_patternsPalette = panel;
	updatePatternsPalette();
}

void ZacCardWindow::updatePatternsPalette() {
	if (!m_patternsPalette) return;
	for (int p = 1; p <= 40; p++) {
		auto *button = static_cast<PatternButton *>(m_patternsPalette->findChild<QPushButton *>(
			QString("patternSwatch%1").arg(p)));
		if (!button) continue;
		for (int row = 0; row < 8; row++) {
			button->rows[size_t(row)] = stackPatternRow(*m_stack, p, row);
		}
		button->selected = m_state.pattern == p;
		button->update();
	}
}

void ZacCardWindow::editPattern(int pattern) {
	pattern = std::clamp(pattern, 1, 40);
	QDialog dialog(this);
	dialog.setObjectName("patternEditorDialog");
	dialog.setWindowTitle(QString("Edit Pattern %1").arg(pattern));
	auto *layout = new QVBoxLayout(&dialog);
	layout->addWidget(new QLabel("Click a square to toggle it.", &dialog));
	auto *grid = new QGridLayout;
	grid->setSpacing(1);
	std::vector<QPushButton *> cells;
	cells.reserve(64);
	for (int row = 0; row < 8; row++) {
		const uint8_t bits = stackPatternRow(*m_stack, pattern, row);
		for (int col = 0; col < 8; col++) {
			auto *cell = new QPushButton(&dialog);
			cell->setObjectName(QString("patternCell_%1_%2").arg(row).arg(col));
			cell->setFixedSize(22, 22);
			cell->setCheckable(true);
			cell->setChecked((bits & (0x80u >> col)) != 0);
			const auto style = [](QPushButton *button) {
				button->setStyleSheet(button->isChecked()
					? "background:black; border:1px solid #404040;"
					: "background:white; border:1px solid #808080;");
			};
			style(cell);
			QObject::connect(cell, &QPushButton::toggled, &dialog, [cell, style] { style(cell); });
			grid->addWidget(cell, row, col);
			cells.push_back(cell);
		}
	}
	layout->addLayout(grid);
	auto *tools = new QHBoxLayout;
	auto *clear = new QPushButton("Clear", &dialog);
	clear->setObjectName("patternEditorClear");
	auto *invert = new QPushButton("Invert", &dialog);
	invert->setObjectName("patternEditorInvert");
	tools->addWidget(clear);
	tools->addWidget(invert);
	tools->addStretch(1);
	layout->addLayout(tools);
	QObject::connect(clear, &QPushButton::clicked, &dialog, [&cells] {
		for (QPushButton *cell : cells) cell->setChecked(false);
	});
	QObject::connect(invert, &QPushButton::clicked, &dialog, [&cells] {
		for (QPushButton *cell : cells) cell->setChecked(!cell->isChecked());
	});
	auto *buttons = new QHBoxLayout;
	buttons->addStretch(1);
	auto *cancel = new QPushButton("Cancel", &dialog);
	cancel->setObjectName("patternEditorCancel");
	auto *ok = new QPushButton("OK", &dialog);
	ok->setObjectName("patternEditorOk");
	ok->setDefault(true);
	buttons->addWidget(cancel);
	buttons->addWidget(ok);
	layout->addLayout(buttons);
	QObject::connect(cancel, &QPushButton::clicked, &dialog, &QDialog::reject);
	QObject::connect(ok, &QPushButton::clicked, &dialog, &QDialog::accept);
	if (dialog.exec() != QDialog::Accepted) return;
	beginUndo("Edit Pattern");
	for (int row = 0; row < 8; row++) {
		uint8_t bits = 0;
		for (int col = 0; col < 8; col++) {
			if (cells[size_t(row * 8 + col)]->isChecked()) bits |= uint8_t(0x80u >> col);
		}
		m_stack->patterns[size_t(pattern - 1)][size_t(row)] = bits;
	}
	touch();
	refresh();
	updatePatternsPalette();
}

void ZacCardWindow::ensureDebugger() {
	if (m_debugger) return;
	auto *panel = new QWidget(this, Qt::Tool | Qt::WindowStaysOnTopHint);
	panel->setObjectName("debuggerWindow");
	panel->setWindowTitle("Debugger");
	panel->setAttribute(Qt::WA_DeleteOnClose);
	auto *layout = new QVBoxLayout(panel);
	layout->setContentsMargins(5, 5, 5, 5);
	layout->setSpacing(4);
	auto *status = new QLabel("Paused.", panel);
	status->setObjectName("debuggerStatus");
	status->setWordWrap(true);
	layout->addWidget(status);
	auto *list = new QListWidget(panel);
	list->setObjectName("debuggerList");
	list->setFont(QFont("Nimbus Mono PS", 10));
	list->setMinimumSize(440, 240);
	layout->addWidget(list, 1);
	auto *buttons = new QHBoxLayout;
	const auto addButton = [&](const char *text, const char *name, DebugAction action) {
		auto *button = new QPushButton(QString::fromLatin1(text), panel);
		button->setObjectName(name);
		QObject::connect(button, &QPushButton::clicked, panel,
			[this, action] { finishDebugBreak(action); });
		buttons->addWidget(button);
		return button;
	};
	addButton("Continue", "debuggerContinue", DebugAction::Continue);
	addButton("Step", "debuggerStep", DebugAction::Step);
	addButton("Trace", "debuggerTrace", DebugAction::Trace);
	addButton("Stop", "debuggerStop", DebugAction::Stop);
	buttons->addStretch(1);
	layout->addLayout(buttons);
	m_debugger = panel;
	m_debuggerList = list;
	m_debuggerStatus = status;
	QObject::connect(panel, &QObject::destroyed, this, [this] {
		m_debuggerList = nullptr;
		m_debuggerStatus = nullptr;
		if (m_debuggerPaused) {
			m_debuggerAction = DebugAction::Continue;
			m_debuggerPaused = false;
			if (m_debuggerLoop) m_debuggerLoop->quit();
		}
	});
}

void ZacCardWindow::finishDebugBreak(DebugAction action) {
	m_debuggerAction = action;
	m_debuggerPaused = false;
	if (m_debuggerLoop) m_debuggerLoop->quit();
	if (m_debugger && (action == DebugAction::Continue || action == DebugAction::Stop)) {
		m_debugger->hide();
	}
}

DebugAction ZacCardWindow::debugBreak(const ObjectRef &object, const std::string &handler,
		int line, const std::string &script, const std::string &reason) {
	ensureDebugger();
	if (!m_debugger) return DebugAction::Continue;
	std::string objectName;
	property(object, "name", objectName);
	std::string kind = "HyperCard";
	switch (object.kind) {
	case ObjectRef::Kind::Button: kind = "Button"; break;
	case ObjectRef::Kind::Field: kind = "Field"; break;
	case ObjectRef::Kind::Card: kind = "Card"; break;
	case ObjectRef::Kind::Background: kind = "Background"; break;
	case ObjectRef::Kind::Stack: kind = "Stack"; break;
	case ObjectRef::Kind::Family: kind = "Family"; break;
	case ObjectRef::Kind::None: break;
	}
	if (m_debuggerStatus) {
		QString status = reason == "checkpoint" ? "Checkpoint" : "Paused";
		status += QString(" in %1").arg(toQString(handler));
		if (!objectName.empty()) {
			status += QString(" of %1 \"%2\"").arg(toQString(kind), toQString(objectName));
		}
		status += QString(" (line %1)").arg(line);
		m_debuggerStatus->setText(status);
	}
	if (m_debuggerList) {
		m_debuggerList->clear();
		QString text = toQString(script);
		text.replace('\r', '\n');
		const QStringList lines = text.split('\n');
		if (lines.size() == 1 && lines[0].isEmpty()) {
			m_debuggerList->addItem("(no script text)");
		} else {
			for (const QString &sourceLine : lines) m_debuggerList->addItem(sourceLine);
			const int row = std::clamp(line - 1, 0, m_debuggerList->count() - 1);
			m_debuggerList->setCurrentRow(row);
			if (QListWidgetItem *item = m_debuggerList->item(row)) {
				m_debuggerList->scrollToItem(item);
			}
		}
	}
	m_debugger->show();
	m_debugger->raise();
	m_debugger->activateWindow();
	m_debuggerAction = DebugAction::Continue;
	m_debuggerPaused = true;
	QEventLoop loop;
	m_debuggerLoop = &loop;
	if (m_debuggerPaused) loop.exec();
	m_debuggerLoop = nullptr;
	m_debuggerPaused = false;
	return m_debuggerAction;
}

namespace {
constexpr int kMessageWatcherMaxLines = 150;

QString watcherRectString(const QWidget *widget, const std::string &fallback) {
	if (widget && widget->isVisible()) {
		const QRect r = widget->geometry();
		return QString("%1,%2,%3,%4").arg(r.left()).arg(r.top())
			.arg(r.right() + 1).arg(r.bottom() + 1);
	}
	return toQString(fallback.empty() ? "100,100,360,320" : fallback);
}

void applyWatcherRect(QWidget *widget, const std::string &text) {
	QRect r;
	if (parsePictureRect(text, r)) widget->setGeometry(r);
}

bool isWatcherName(const std::string &raw, bool &message) {
	const std::string l = lowerAscii(trimmedAscii(raw));
	if (l == "message watcher") { message = true; return true; }
	if (l == "variable watcher") { message = false; return true; }
	return false;
}
}

void ZacCardWindow::ensureMessageWatcher() {
	if (m_messageWatcher) return;
	auto *panel = new QWidget(this, Qt::Tool | Qt::WindowStaysOnTopHint);
	panel->setObjectName("messageWatcherWindow");
	panel->setWindowTitle("Message Watcher");
	auto *layout = new QVBoxLayout(panel);
	layout->setContentsMargins(4, 4, 4, 4);
	layout->setSpacing(3);
	auto *checks = new QHBoxLayout;
	auto *hideUnused = new QCheckBox("Hide unused messages", panel);
	hideUnused->setObjectName("hideUnusedMessages");
	hideUnused->setChecked(m_watcherHideUnused);
	auto *hideIdle = new QCheckBox("Hide idle", panel);
	hideIdle->setObjectName("hideIdleMessages");
	hideIdle->setChecked(m_watcherHideIdle);
	QObject::connect(hideUnused, &QCheckBox::toggled, panel, [this](bool on) {
		m_watcherHideUnused = on;
		rebuildMessageWatcher();
	});
	QObject::connect(hideIdle, &QCheckBox::toggled, panel, [this](bool on) {
		m_watcherHideIdle = on;
		rebuildMessageWatcher();
	});
	checks->addWidget(hideUnused);
	checks->addWidget(hideIdle);
	layout->addLayout(checks);
	auto *list = new QListWidget(panel);
	list->setObjectName("messageWatcherList");
	list->setFont(QFont("Nimbus Mono PS", 10));
	list->setMinimumSize(280, 180);
	layout->addWidget(list, 1);
	if (m_messageWatcherRect.empty()) m_messageWatcherRect = "100,100,380,300";
	applyWatcherRect(panel, m_messageWatcherRect);
	m_messageWatcher = panel;
	m_messageList = list;
	rebuildMessageWatcher();
}

void ZacCardWindow::ensureVariableWatcher() {
	if (m_variableWatcher) return;
	auto *panel = new QWidget(this, Qt::Tool | Qt::WindowStaysOnTopHint);
	panel->setObjectName("variableWatcherWindow");
	panel->setWindowTitle("Variable Watcher");
	auto *layout = new QVBoxLayout(panel);
	layout->setContentsMargins(4, 4, 4, 4);
	layout->setSpacing(3);
	auto *header = new QLabel("Global and local variables", panel);
	layout->addWidget(header);
	auto *list = new QListWidget(panel);
	list->setObjectName("variableWatcherList");
	list->setFont(QFont("Nimbus Mono PS", 10));
	list->setMinimumSize(240, 200);
	layout->addWidget(list, 1);
	if (m_variableWatcherRect.empty()) m_variableWatcherRect = "120,140,380,380";
	applyWatcherRect(panel, m_variableWatcherRect);
	m_variableWatcher = panel;
	m_variableList = list;
	rebuildVariableWatcher();
}

void ZacCardWindow::rebuildMessageWatcher() {
	if (!m_messageList) return;
	m_messageList->clear();
	for (const MessageTraceEntry &entry : m_messageTrace) {
		if (m_watcherHideIdle && entry.idle) continue;
		if (m_watcherHideUnused && !entry.handled) continue;
		m_messageList->addItem(toQString(entry.text));
	}
	m_messageList->scrollToBottom();
}

void ZacCardWindow::rebuildVariableWatcher() {
	if (!m_variableList) return;
	m_variableList->clear();
	for (const auto &[name, value] : m_watchedVariables) {
		m_variableList->addItem(toQString(name + " = " + value));
	}
}

void ZacCardWindow::traceMessage(const ObjectRef &target, const std::string &message,
		const std::vector<std::string> &args, bool function, bool handled) {
	(void)function;
	std::string targetName;
	switch (target.kind) {
	case ObjectRef::Kind::Button:
		targetName = std::string(target.backgroundPart ? "bkgnd button id " : "card button id ")
			+ std::to_string(target.partId);
		break;
	case ObjectRef::Kind::Field:
		targetName = std::string(target.backgroundPart ? "bkgnd field id " : "card field id ")
			+ std::to_string(target.partId);
		break;
	case ObjectRef::Kind::Card:
		targetName = "card id " + std::to_string(target.layerId);
		break;
	case ObjectRef::Kind::Background:
		targetName = "bkgnd id " + std::to_string(target.layerId);
		break;
	case ObjectRef::Kind::Stack:
		targetName = "stack";
		break;
	case ObjectRef::Kind::Family:
		targetName = "family " + std::to_string(target.partId);
		break;
	case ObjectRef::Kind::None:
		targetName = "HyperCard";
		break;
	}
	std::string line = targetName + " " + message;
	for (size_t i = 0; i < args.size(); i++) {
		line += (i == 0 ? " " : ",") + args[i];
	}
	if (!handled) line = "(" + line + ")";
	MessageTraceEntry entry;
	entry.text = line;
	entry.idle = lowerAscii(message) == "idle";
	entry.handled = handled;
	m_messageTrace.push_back(std::move(entry));
	if (m_messageTrace.size() > size_t(kMessageWatcherMaxLines)) {
		m_messageTrace.erase(m_messageTrace.begin());
	}
	if (m_messageWatcher && m_messageList && m_messageWatcher->isVisible()) {
		const MessageTraceEntry &last = m_messageTrace.back();
		if (!(m_watcherHideIdle && last.idle) && !(m_watcherHideUnused && !last.handled)) {
			m_messageList->addItem(toQString(last.text));
			while (m_messageList->count() > kMessageWatcherMaxLines) {
				delete m_messageList->takeItem(0);
			}
			m_messageList->scrollToBottom();
		}
	}
}

void ZacCardWindow::traceVariable(const std::string &name, const std::string &value, bool global) {
	(void)global;
	m_watchedVariables[name] = value;
	if (m_variableWatcher && m_variableList && m_variableWatcher->isVisible()) {
		rebuildVariableWatcher();
	}
}

bool ZacCardWindow::watcherWindowProperty(const std::string &name,
		const std::string &rawProp, std::string &value) {
	bool message = false;
	if (!isWatcherName(name, message)) return false;
	const std::string prop = lowerAscii(rawProp);
	if (prop == "visible") {
		QWidget *widget = message ? m_messageWatcher : m_variableWatcher;
		value = widget && widget->isVisible() ? "true" : "false";
		return true;
	}
	if (prop == "rect" || prop == "rectangle") {
		value = fromQString(watcherRectString(message ? m_messageWatcher : m_variableWatcher,
			message ? m_messageWatcherRect : m_variableWatcherRect));
		return true;
	}
	if (prop == "loc" || prop == "location") {
		QRect r;
		const std::string rect = fromQString(watcherRectString(message ? m_messageWatcher : m_variableWatcher,
			message ? m_messageWatcherRect : m_variableWatcherRect));
		if (!parsePictureRect(rect, r)) return false;
		value = std::to_string(r.left()) + "," + std::to_string(r.top());
		return true;
	}
	if (message) {
		if (prop == "hideidle") value = m_watcherHideIdle ? "true" : "false";
		else if (prop == "hideunused") value = m_watcherHideUnused ? "true" : "false";
		else return false;
		return true;
	}
	if (prop == "hbarloc") value = std::to_string(m_watcherHBarLoc);
	else if (prop == "vbarloc") value = std::to_string(m_watcherVBarLoc);
	else return false;
	return true;
}

bool ZacCardWindow::setWatcherWindowProperty(const std::string &name,
		const std::string &rawProp, const std::string &value, std::string &error) {
	bool message = false;
	if (!isWatcherName(name, message)) return false;
	const std::string prop = lowerAscii(rawProp);
	auto setBool = [&](bool &target) {
		const std::string l = lowerAscii(value);
		target = l == "true" || l == "1" || l == "yes";
	};
	if (message && (prop == "hideidle" || prop == "hideunused")) {
		if (prop == "hideidle") setBool(m_watcherHideIdle);
		else setBool(m_watcherHideUnused);
		if (m_messageWatcher) {
			if (auto *box = m_messageWatcher->findChild<QCheckBox *>(
					prop == "hideidle" ? "hideIdleMessages" : "hideUnusedMessages")) {
				QSignalBlocker block(box);
				box->setChecked(prop == "hideidle" ? m_watcherHideIdle : m_watcherHideUnused);
			}
		}
		rebuildMessageWatcher();
		return true;
	}
	if (prop == "visible") {
		if (value == "true" || value == "1" || value == "yes") {
			showWindow(message ? "Message Watcher" : "Variable Watcher");
		} else {
			hideWindow(message ? "Message Watcher" : "Variable Watcher");
		}
		return true;
	}
	if (prop == "rect" || prop == "rectangle") {
		QRect r;
		if (!parsePictureRect(value, r)) {
			error = "Expected a rectangle here.";
			return true;
		}
		const std::string normalized = std::to_string(r.left()) + "," + std::to_string(r.top())
			+ "," + std::to_string(r.right() + 1) + "," + std::to_string(r.bottom() + 1);
		if (message) {
			m_messageWatcherRect = normalized;
			if (m_messageWatcher) applyWatcherRect(m_messageWatcher, normalized);
		} else {
			m_variableWatcherRect = normalized;
			if (m_variableWatcher) applyWatcherRect(m_variableWatcher, normalized);
		}
		return true;
	}
	if (prop == "loc" || prop == "location") {
		std::vector<int> n;
		if (!parseInts(value, n) || n.size() < 2) {
			error = "Expected a point here.";
			return true;
		}
		QWidget *widget = message ? m_messageWatcher : m_variableWatcher;
		std::string &saved = message ? m_messageWatcherRect : m_variableWatcherRect;
		QRect r;
		if (!parsePictureRect(fromQString(watcherRectString(widget, saved)), r)) {
			r = message ? QRect(100, 100, 280, 200) : QRect(120, 140, 260, 240);
		}
		r.moveTopLeft(QPoint(n[0], n[1]));
		saved = std::to_string(r.left()) + "," + std::to_string(r.top())
			+ "," + std::to_string(r.right() + 1) + "," + std::to_string(r.bottom() + 1);
		if (widget) applyWatcherRect(widget, saved);
		return true;
	}
	if (!message && (prop == "hbarloc" || prop == "vbarloc")) {
		double n = 0;
		if (toNumber(value, n)) {
			if (prop == "hbarloc") m_watcherHBarLoc = std::clamp(int(n), 0, 1000);
			else m_watcherVBarLoc = std::clamp(int(n), 0, 1000);
		}
		return true;
	}
	return false;
}

bool ZacCardWindow::showPalette(const std::string &name, int x, int y, bool hasPoint) {
	if (showPowerPalette(name)) return true;
	return showCustomPalette(name, x, y, hasPoint);
}

bool ZacCardWindow::showPowerPalette(const std::string &name) {
	const QString which = QString::fromStdString(name).trimmed();
	if (which.compare("Super Grouper", Qt::CaseInsensitive) == 0) {
		if (m_superGrouper) {
			m_superGrouper->show();
			m_superGrouper->raise();
		} else {
			showSuperGrouper();
		}
		return true;
	}
	if (which.compare("Window Mgr.", Qt::CaseInsensitive) == 0
			|| which.compare("Window Manager", Qt::CaseInsensitive) == 0) {
		if (m_windowManager) {
			m_windowManager->show();
			m_windowManager->raise();
			refreshWindowList();
		} else {
			showWindowManager();
		}
		return true;
	}
	return false;
}

/* HyperCard's external table is global to the running HyperCard, not to one
 * stack: Click Me calls PlayMovie, a resource loaded from Home.  The current
 * stack comes first, then library stacks in message-passing order, then other
 * open windows (including a hidden Home helper). */
static ZacCardWindow *findExternalOwner(ZacCardWindow *self, const std::string &name,
		bool function, const Resource *&resource) {
	resource = nullptr;
	const auto check = [&](ZacCardWindow *w) {
		if (!w) return false;
		resource = findExternal(w->stack(), name, function);
		return resource != nullptr;
	};
	if (self && check(self)) return self;
	for (ZacCardWindow *w : s_inUse) {
		if (w != self && check(w)) return w;
	}
	for (ZacCardWindow *w : s_windows) {
		if (w != self && check(w)) return w;
	}
	resource = nullptr;
	return nullptr;
}

bool ZacCardWindow::hasExternal(const std::string &name, bool function) {
	const Resource *resource = nullptr;
	return findExternalOwner(this, name, function, resource) != nullptr;
}

static QStorageInfo stackStorage(const QString &path) {
	if (path.isEmpty()) return QStorageInfo(QDir::rootPath());
	return QStorageInfo(QFileInfo(path).absolutePath());
}

static std::string xcmdVolumeRoot(const QString &path) {
	if (const char *env = std::getenv("ZACCARD_XCMD_VOLUME_ROOT")) {
		if (*env) return env;
	}
	const QStorageInfo info = stackStorage(path);
	return info.isValid() ? info.rootPath().toStdString() : std::string();
}

static std::string xcmdVolumeName(const QString &path) {
	if (const char *env = std::getenv("ZACCARD_XCMD_VOLUME_NAME")) {
		if (*env) return env;
	}
	const QStorageInfo info = stackStorage(path);
	if (info.isValid()) {
		const QString name = info.name();
		if (!name.isEmpty()) return name.toStdString();
	}
	/* The helper needs a volume name for paths and XDiskSpace even when
	 * the Linux mount reports none (tmpfs). */
	return "Macintosh HD";
}

bool ZacCardWindow::ensureXcmd(std::string &error) {
	if (!m_xcmd) m_xcmd = std::make_unique<XcmdClient>();
	if (m_xcmd->running()) return true;
	const std::string workingDir = m_path.isEmpty()
		? std::string()
		: QFileInfo(m_path).absolutePath().toStdString();
	return m_xcmd->start(xcmdVolumeRoot(m_path), xcmdVolumeName(m_path), workingDir, error);
}

bool ZacCardWindow::refreshXcmdSurface() {
	if (!m_xcmd || !m_xcmd->running()) return false;
	int width = 0, height = 0;
	Bytes rgb, audio;
	bool audioClear = false;
	std::string error;
	if (!m_xcmd->screen(width, height, rgb, audioClear, audio, error)) {
		qWarning().noquote() << "XCMD helper screen:" << QString::fromStdString(error);
		return false;
	}
	if (audioClear && m_audio) m_audio->flush();
	if (!audio.empty()) {
		if (!m_audio) m_audio = std::make_unique<AudioOutput>();
		m_audio->push(audio);
	}
	if (width <= 0 || height <= 0 || rgb.size() < size_t(width) * size_t(height) * 3) return false;
	QImage image(m_stack->width, m_stack->height, QImage::Format_RGB32);
	image.fill(qRgb(255, 255, 255));
	const int w = std::min(width, m_stack->width);
	const int h = std::min(height, m_stack->height);
	for (int y = 0; y < h; y++) {
		const uint8_t *src = rgb.data() + size_t(y) * size_t(width) * 3;
		QRgb *dst = reinterpret_cast<QRgb *>(image.scanLine(y));
		for (int x = 0; x < w; x++) {
			dst[x] = qRgb(src[size_t(x) * 3], src[size_t(x) * 3 + 1], src[size_t(x) * 3 + 2]);
		}
	}
	if (m_state.externalOverlay == image) return false;
	m_state.externalOverlay = image;
	return true;
}

void ZacCardWindow::postXcmdEvent(int16_t what, uint32_t message, int16_t h, int16_t v,
		uint16_t modifiers) {
	if (!m_xcmd || !m_xcmd->running()) return;
	std::string error;
	if (!m_xcmd->postEventLive(what, message, h, v, modifiers, error)) {
		qWarning().noquote() << "XCMD helper event:" << QString::fromStdString(error);
	}
}

bool ZacCardWindow::forwardXcmdWindowEvent(const std::string &title, int16_t what,
		uint32_t message, uint32_t when, int16_t h, int16_t v, uint16_t modifiers,
		std::string &hitTitle) {
	hitTitle.clear();
	if (!m_xcmd || !m_xcmd->running() || m_xcmdBusy) return false;
	bool captured = false;
	std::vector<std::string> messages;
	std::string helperError;
	if (!m_xcmd->sendWindowEvent(title, what, message, when, h, v, modifiers,
			captured, hitTitle, messages, helperError)) {
		qWarning().noquote() << "XCMD window event:" << toQString(helperError);
		return false;
	}
	if (!captured) return false;
	refreshXcmdSurface();
	refresh();
	for (const std::string &text : messages) {
		Result r = m_engine.sendTextMessage(text);
		if (!r.ok) reportError(r, true);
	}
	return true;
}

bool ZacCardWindow::external(const std::string &name, const std::vector<std::string> &args,
		bool function, std::string &value, std::string &error) {
	const Resource *resource = nullptr;
	ZacCardWindow *owner = findExternalOwner(this, name, function, resource);
	if (!resource || !owner) return false;
	/* The Expanded Books CSTR readers run through the 68k helper by
	 * default, but its string transport turns MacRoman bytes into UTF-8
	 * replacement characters. Read the resource directly so scripts keep
	 * their MacRoman not-equal signs and quotes. */
	if (function && (lowerAscii(name) == "getstr" || lowerAscii(name) == "get1str")) {
		const std::string wanted = args.empty() ? std::string() : args[0];
		const auto find = [&](ZacCardWindow *w) -> const Resource * {
			if (!w) return nullptr;
			return w->m_stack->resources.findNamed(fourCC("CSTR"), wanted);
		};
		const Resource *found = nullptr;
		if (lowerAscii(name) == "get1str") {
			found = find(s_active.data());
			if (!found) found = find(this);
			for (ZacCardWindow *w : s_windows) {
				if (!found && w != s_active.data() && w != this) found = find(w);
			}
			if (!found) found = find(owner);
		} else {
			found = find(owner);
			if (!found) found = find(this);
			if (!found) found = find(s_active.data());
			for (ZacCardWindow *w : s_windows) {
				if (!found && w != s_active.data() && w != this) found = find(w);
			}
		}
		value.clear();
		error.clear();
		if (found) {
			value.assign(reinterpret_cast<const char *>(found->data.data()), found->data.size());
			const size_t nul = value.find('\0');
			if (nul != std::string::npos) value.resize(nul);
		}
		return true;
	}
	/* Farallon's HyperSound FPlay XCMD installs a `.SndDriver` DRVR and
	 * talks to it through Device Manager Control/Status calls.  ZacCard
	 * decodes `snd ` resources natively for the play command, so handle the
	 * sound-name/stop/continuous arguments here instead of taking the 68k
	 * driver path. */
	if (!function && lowerAscii(name) == "fplay"
			&& containsText(resource->data, "Farallon Computing")) {
		value.clear();
		error.clear();
		for (const std::string &arg : args) {
			const std::string sound = trimmedAscii(arg);
			if (sound.empty()) continue;
			const std::string lower = lowerAscii(sound);
			if (lower == "stop") stopSound();
			else if (lower == "continuous") continue; /* driver playback mode */
			else playSound(sound);
		}
		return true;
	}
	/* CopyFile copies a mounted Mac file to a path chosen in the save
	 * dialog. The sandboxed 68k helper can read the volume but cannot
	 * write the user's folder, so do the copy in ZacCard. */
	if (!function && lowerAscii(name) == "copyfile" && args.size() >= 2) {
		const QString source = owner->resolveMacFile(toQString(args[0]));
		const QString destination = hostDestinationPath(toQString(args[1]));
		if (!source.isEmpty() && !destination.isEmpty() && QFileInfo(source).isFile()) {
			if (QFileInfo::exists(destination) && !QFile::remove(destination)) {
				error = "The existing file couldn't be replaced.";
				return true;
			}
			if (!QFile::copy(source, destination)) {
				error = "The file couldn't be copied to " + fromQString(destination) + ".";
				return true;
			}
			value.clear();
			error.clear();
			return true;
		}
	}
	std::string helperError;
	if (!ensureXcmd(helperError)) {
		error = "ZacCard couldn't start the XCMD helper: " + helperError;
		return true;
	}
	/* HyperTalk file paths are ":home:user:Stack" while the helper's
	 * colon paths name the volume first ("ZacData:.local:Stack").  The
	 * helper rejects a leading colon, so translate path arguments that
	 * point inside its mounted volume.  Power Tools' Resource Mover
	 * passes the result of "answer file" straight to Resources/CopyRes. */
	std::vector<std::string> helperArgs = args;
	const std::string volumeName = [&] {
		std::string n = xcmdVolumeName(m_path);
		return n.empty() ? std::string("Macintosh HD") : n;
	}();
	const QString volumeRoot = QString::fromStdString(xcmdVolumeRoot(m_path));
	for (std::string &arg : helperArgs) {
		if (arg.empty() || arg[0] != ':') continue;
		QString host = toQString(arg);
		host.replace(':', '/');
		QFileInfo targetInfo(host);
		QFileInfo rootInfo(volumeRoot);
		const QString target = targetInfo.exists() ? targetInfo.canonicalFilePath()
			: targetInfo.absoluteFilePath();
		const QString root = rootInfo.exists() ? rootInfo.canonicalFilePath()
			: rootInfo.absoluteFilePath();
		if (root.isEmpty() || target == root) {
			if (target == root) arg = volumeName;
			continue;
		}
		const QString prefix = root.endsWith('/') ? root : root + '/';
		if (!target.startsWith(prefix)) continue;
		QString relative = target.mid(prefix.size());
		relative.replace('/', ':');
		arg = volumeName + ":" + fromQString(relative);
	}
	if (lowerAscii(name) == "xdiskspace"
			&& (helperArgs.empty() || helperArgs[0].empty() || helperArgs[0][0] == ':')) {
		if (helperArgs.empty()) helperArgs.push_back(volumeName);
		else helperArgs[0] = volumeName;
	}
	const std::string forkId = owner->m_path.isEmpty()
		? "window-" + std::to_string(reinterpret_cast<uintptr_t>(owner))
		: QFileInfo(owner->m_path).canonicalFilePath().toStdString();
	Bytes fork = owner->m_info.resourceFork;
	if (fork.empty()) {
		std::string serializeError;
		fork = owner->m_stack->resources.serialize(serializeError);
	}
	if (!m_xcmd->loadFork(forkId, fork, helperError)) {
		error = "ZacCard couldn't load the stack resources into the XCMD helper: " + helperError;
		return true;
	}
	const std::string resourceName = resource->name.empty() ? name : resource->name;
	XcmdClient::InvokeResult result;
	m_xcmdBusy = true;
	m_xcmd->setIdlePump([this] {
		QApplication::processEvents(QEventLoop::AllEvents, 5);
	});
	const bool invoked = m_xcmd->invoke(resourceName, function, helperArgs, result, helperError,
		m_engine.externalIt(), m_stack->width, m_stack->height);
	m_xcmd->setIdlePump({});
	m_xcmdBusy = false;
	if (!invoked) {
		error = "The XCMD helper failed: " + helperError;
		return true;
	}
	if (!result.ok) {
		error = "The " + std::string(function ? "XFCN" : "XCMD") + " \""
			+ macRomanToUtf8(resource->name) + "\" failed: " + result.error;
		return true;
	}
	value = result.value;
	if (result.flushNeeded) {
		/* Give the helper the real 1-bit card bitmap HyperCard's patched
		 * CopyBits would have received, so its overlay is built against the
		 * current card rather than a blank white buffer. */
		RenderState bwState = m_state;
		bwState.color = false;
		bwState.externalOverlay = QImage();
		bwState.tool = Tool::Browse;
		bwState.pressedPart = 0;
		bwState.selectedPart = 0;
		const QImage bwImage = m_renderer.render(m_current, bwState);
		const int width = std::max(1, int(m_stack->width));
		const int height = std::max(1, int(m_stack->height));
		const int rowBytes = ((width + 15) / 16) * 2;
		Bytes mono(size_t(rowBytes) * size_t(height), 0);
		for (int y = 0; y < height && y < bwImage.height(); y++) {
			const QRgb *line = reinterpret_cast<const QRgb *>(bwImage.constScanLine(y));
			for (int x = 0; x < width && x < bwImage.width(); x++) {
				if ((line[x] & 0xFFFFFF) == 0) {
					mono[size_t(y) * size_t(rowBytes) + size_t(x >> 3)]
						|= uint8_t(0x80u >> (x & 7));
				}
			}
		}
		std::string flushError;
		if (!m_xcmd->flush(width, height, rowBytes, mono, flushError)) {
			qWarning().noquote() << "XCMD helper flush:" << QString::fromStdString(flushError);
		}
	}
	refreshXcmdSurface();
	refresh();
	return true;
}

bool ZacCardWindow::sendWindowMessage(const std::string &rawWindow, const std::string &message,
		std::string &value, std::string &error) {
	const std::string window = resolveWindowName(rawWindow);
	/* HyperCard treats a message to a window that has gone away as a no-op.
	 * Pyramids' showTextWin/hideTextWin send VisibleOn/Off to every numbered
	 * text window even after one was closed from its title bar. */
	if (!hasWindow(window)) return true;
	if (!m_xcmd || !m_xcmd->running()) return false;
	if (lowerAscii(message) == "print") {
		return printXcmdWindow(window, error);
	}
	std::string helperError;
	if (!m_xcmd->sendWindowMessage(window, message, value, helperError)) {
		error = "The XCMD helper couldn't send to window \"" + window + "\": " + helperError;
		return true;
	}
	refreshXcmdSurface();
	refresh();
	return true;
}

bool ZacCardWindow::printXcmdWindow(const std::string &window, std::string &error) {
	int width = 0, height = 0;
	Bytes rgb;
	bool found = false;
	std::string helperError;
	if (!m_xcmd || !m_xcmd->running()) return false;
	if (!m_xcmd->windowSnapshot(window, width, height, rgb, found, helperError)) {
		qWarning().noquote() << "XCMD window snapshot:" << toQString(helperError);
		return true;
	}
	if (!found || width <= 0 || height <= 0 || rgb.size() < size_t(width) * size_t(height) * 3) {
		return true;
	}
	QImage image(width, height, QImage::Format_RGB32);
	for (int y = 0; y < height; y++) {
		const uint8_t *src = rgb.data() + size_t(y) * size_t(width) * 3;
		QRgb *dst = reinterpret_cast<QRgb *>(image.scanLine(y));
		for (int x = 0; x < width; x++) {
			dst[x] = qRgb(src[size_t(x) * 3], src[size_t(x) * 3 + 1], src[size_t(x) * 3 + 2]);
		}
	}
	QPrinter printer(QPrinter::HighResolution);
	printer.setColorMode(QPrinter::GrayScale);
	QPrintDialog dialog(&printer, this);
	dialog.setWindowTitle("Print Text Window");
	if (dialog.exec() != QDialog::Accepted) {
		return true;
	}
	QPainter painter(&printer);
	if (!painter.isActive()) {
		error = "The printer couldn’t be opened.";
		return true;
	}
	const QRect page = printer.pageLayout().paintRectPixels(printer.resolution());
	const QSize size = image.size().scaled(page.size(), Qt::KeepAspectRatio);
	const QRect target(page.center() - QPoint(size.width() / 2, size.height() / 2), size);
	painter.drawImage(target, image);
	return true;
}

bool ZacCardWindow::windowProperty(const std::string &rawWindow, const std::string &property,
		std::string &value) {
	const std::string window = resolveWindowName(rawWindow);
	if (ZacPictureWindow *picture = findPictureWindow(window)) {
		const std::string prop = lowerAscii(property);
		if (prop == "name") value = picture->name;
		else if (prop == "owner") value = "Picture";
		else if (prop == "id") value = std::to_string(picture->id);
		else if (prop == "rect" || prop == "rectangle") value = picture->rect;
		else if (prop == "globalrect") {
			QRect local;
			if (parsePictureRect(picture->rect, local) && m_view) {
				const QPoint origin = m_view->mapToGlobal(QPoint(0, 0));
				value = std::to_string(origin.x() + local.left()) + ","
					+ std::to_string(origin.y() + local.top()) + ","
					+ std::to_string(origin.x() + local.right() + 1) + ","
					+ std::to_string(origin.y() + local.bottom() + 1);
			} else {
				value = picture->rect;
			}
		} else if (prop == "visible") value = picture->visible ? "true" : "false";
		else if (prop == "loc" || prop == "location") {
			QRect local;
			if (parsePictureRect(picture->rect, local)) {
				value = std::to_string(local.left()) + "," + std::to_string(local.top());
			}
		} else if (prop == "globalloc") {
			QRect local;
			if (parsePictureRect(picture->rect, local) && m_view) {
				const QPoint origin = m_view->mapToGlobal(QPoint(0, 0));
				value = std::to_string(origin.x() + local.left()) + ","
					+ std::to_string(origin.y() + local.top());
			}
		} else if (prop == "scroll") {
			value = std::to_string(picture->scrollX) + "," + std::to_string(picture->scrollY);
		} else if (prop == "scale") value = std::to_string(picture->scale);
		else if (prop == "zoomed") value = picture->zoomed ? "true" : "false";
		else if (prop == "zoom") value = picture->zoomed ? "out" : "in";
		else if (prop == "dithering") value = picture->dithering ? "true" : "false";
		else if (prop == "bitdepth") value = std::to_string(picture->depth);
		else if (prop == "picturewidth") value = std::to_string(picture->image.width());
		else if (prop == "pictureheight") value = std::to_string(picture->image.height());
		else if (prop == "properties")
			value = "rect,globalRect,loc,globalLoc,scroll,scale,zoom,dithering,bitDepth,pictureWidth,pictureHeight,visible";
		else value = {};
		return true;
	}
	if (customPaletteProperty(window, property, value)) return true;
	if (watcherWindowProperty(window, property, value)) return true;
	if (m_xcmd && m_xcmd->running()) {
		bool found = false;
		std::string helperError;
		if (m_xcmd->getWindowProperty(window, property, value, found, helperError) && found) {
			return true;
		}
	}
	const std::string prop = lowerAscii(property);
	if (prop == "name") {
		value = window;
		return true;
	}
	if (prop == "owner") {
		value = "HyperCard";
		return true;
	}
	QWidget *target = nullptr;
	for (QWidget *widget : QApplication::topLevelWidgets()) {
		if (widget->windowTitle().compare(toQString(window), Qt::CaseInsensitive) == 0) {
			target = widget;
			break;
		}
	}
	if (!target) {
		for (QWidget *widget : QApplication::topLevelWidgets()) {
			if (widget->isVisible() && widget->windowTitle().compare(toQString(window), Qt::CaseInsensitive) == 0) {
				target = widget;
				break;
			}
		}
	}
	if (!target) {
		for (ZacCardWindow *w : s_windows) {
			if (w->windowTitle().compare(toQString(window), Qt::CaseInsensitive) == 0) {
				target = w;
				break;
			}
		}
	}
	if (!target) return false;
	const QPoint origin = target->mapToGlobal(QPoint(0, 0));
	const QRect geo(origin, target->size());
	const std::string rectText = std::to_string(geo.left()) + "," + std::to_string(geo.top())
		+ "," + std::to_string(geo.right() + 1) + "," + std::to_string(geo.bottom() + 1);
	if (prop == "visible") value = target->isVisible() ? "true" : "false";
	else if (prop == "rect" || prop == "rectangle" || prop == "globalrect") value = rectText;
	else if (prop == "loc" || prop == "location" || prop == "globalloc") {
		value = std::to_string(geo.left()) + "," + std::to_string(geo.top());
	} else if (prop == "width") value = std::to_string(geo.width());
	else if (prop == "height") value = std::to_string(geo.height());
	else if (prop == "left") value = std::to_string(geo.left());
	else if (prop == "top") value = std::to_string(geo.top());
	else if (prop == "right") value = std::to_string(geo.right() + 1);
	else if (prop == "bottom") value = std::to_string(geo.bottom() + 1);
	else return false;
	return true;
}

bool ZacCardWindow::setWindowProperty(const std::string &rawWindow, const std::string &property,
		const std::string &value, std::string &error) {
	const std::string window = resolveWindowName(rawWindow);
	if (ZacPictureWindow *picture = findPictureWindow(window)) {
		const std::string prop = lowerAscii(property);
		if (prop == "rect" || prop == "rectangle") {
			QRect check;
			if (!parsePictureRect(value, check)) {
				error = "Expected a rectangle here.";
				return true;
			}
			picture->rect = value;
			picture->rectSet = true;
		} else if (prop == "globalrect") {
			QRect global;
			if (parsePictureRect(value, global) && m_view) {
				const QPoint origin = m_view->mapToGlobal(QPoint(0, 0));
				global.translate(-origin);
				picture->rect = std::to_string(global.left()) + "," + std::to_string(global.top())
					+ "," + std::to_string(global.right() + 1) + "," + std::to_string(global.bottom() + 1);
				picture->rectSet = true;
			}
		} else if (prop == "loc" || prop == "location" || prop == "globalloc") {
			std::vector<int> n;
			QRect current;
			if (parseInts(value, n) && n.size() >= 2 && parsePictureRect(picture->rect, current)) {
				int x = n[0], y = n[1];
				if (prop == "globalloc" && m_view) {
					const QPoint origin = m_view->mapToGlobal(QPoint(0, 0));
					x -= origin.x();
					y -= origin.y();
				}
				picture->rect = std::to_string(x) + "," + std::to_string(y) + ","
					+ std::to_string(x + current.width()) + "," + std::to_string(y + current.height());
				picture->rectSet = true;
			}
		} else if (prop == "visible") {
			picture->visible = value == "true" || value == "1";
		} else if (prop == "scroll") {
			std::vector<int> n;
			if (parseInts(value, n) && n.size() >= 2) {
				picture->scrollX = n[0];
				picture->scrollY = n[1];
			}
		} else if (prop == "scale") {
			double n = 0;
			if (toNumber(value, n)) picture->scale = std::clamp(int(n), -5, 5);
		} else if (prop == "zoom") {
			const std::string v = lowerAscii(value);
			picture->zoomed = v == "out" || v == "true";
		} else if (prop == "dithering") {
			picture->dithering = value == "true" || value == "1";
		} else if (prop == "menubarvisible" || prop == "controllerVisible") {
			/* ignored by picture windows */
		}
		syncPictureWindow(*picture);
		return true;
	}
	if (setCustomPaletteProperty(window, property, value, error)) return true;
	if (setWatcherWindowProperty(window, property, value, error)) return true;
	if (!m_xcmd || !m_xcmd->running()) return false;
	if (!hasWindow(window)) {
		error = "No such window.";
		return true;
	}
	bool found = false;
	std::string helperError;
	if (!m_xcmd->setWindowProperty(window, property, value, found, helperError)) {
		error = "The XCMD helper couldn't set that window property: " + helperError;
		return true;
	}
	if (!found) {
		error = "No such window.";
		return true;
	}
	refreshXcmdSurface();
	refresh();
	return true;
}

std::string ZacCardWindow::addColor(const std::string &rawSelector,
		const std::vector<std::string> &args) {
	const std::string selector = lowerAscii(trimmedAscii(rawSelector));
	const auto arg = [&](size_t i) { return i < args.size() ? args[i] : std::string(); };
	if (!m_addColorEnabled && selector != "enable" && selector != "disable"
			&& selector != "install" && selector != "remove" && selector != "depth") {
		return {};
	}
	const auto isBackground = [](const std::string &layer) {
		const std::string l = lowerAscii(trimmedAscii(layer));
		return l == "bg" || l == "bkgnd" || l == "background";
	};
	int layerId = 0;
	const auto layer = [&](const std::string &name) -> std::vector<ColorObject> * {
		if (isBackground(name)) {
			layerId = background().id;
			return &m_stack->colorBackgrounds[layerId];
		}
		layerId = card().id;
		return &m_stack->colorCards[layerId];
	};
	const auto layerFor = [&](int id, bool bg) -> const Layer * {
		if (bg) return m_stack->background(id);
		const int i = m_stack->cardIndexById(id);
		return i >= 0 ? &m_stack->cards[size_t(i)] : nullptr;
	};
	const auto partRect = [&](const ColorObject &object, bool bg, QRect &rect) {
		const Layer *l = layerFor(layerId, bg);
		if (!l) return false;
		for (const Part &part : l->parts) {
			if (part.id == object.id) {
				rect = QRect(part.rect.left, part.rect.top, part.rect.width(), part.rect.height());
				return true;
			}
		}
		return false;
	};
	const auto objectRect = [&](const ColorObject &object, bool bg, QRect &rect) {
		if (object.type == ColorObject::Type::Button || object.type == ColorObject::Type::Field) {
			return partRect(object, bg, rect);
		}
		rect = QRect(object.rect.left, object.rect.top, object.rect.width(), object.rect.height());
		return true;
	};
	const auto parseColor = [](const std::string &text, ColorRGB &color) {
		std::vector<int> values;
		if (!parseInts(text, values) || values.size() < 3) return false;
		color.red = uint16_t(std::clamp(values[0], 0, 65535));
		color.green = uint16_t(std::clamp(values[1], 0, 65535));
		color.blue = uint16_t(std::clamp(values[2], 0, 65535));
		return true;
	};
	const auto parseRect = [](const std::string &text, Rect &rect) {
		std::vector<int> v;
		if (!parseInts(text, v) || v.size() < 4) return false;
		/* AddColor's rectangles are left,top,right,bottom. */
		rect = Rect{ v[1], v[0], v[3], v[2] };
		return true;
	};
	const auto colorText = [](const ColorRGB &color) {
		return std::to_string(color.red) + "," + std::to_string(color.green) + ","
			+ std::to_string(color.blue);
	};
	const auto findPictResource = [&](const std::string &name) -> const Resource * {
		if (name.empty()) return nullptr;
		const Resource *res = m_stack->resources.findNamed(fourCC("PICT"), name);
		if (!res) {
			char *end = nullptr;
			const long id = std::strtol(name.c_str(), &end, 10);
			if (end && *end == 0 && end != name.c_str()) {
				res = m_stack->resources.find(fourCC("PICT"), int(id));
			}
		}
		return res;
	};
	const auto isPictureFile = [&](const std::string &name) {
		return findPictResource(name) == nullptr;
	};
	const auto objectTypeNumber = [&](const ColorObject &object) {
		switch (object.type) {
		case ColorObject::Type::Button: return 1;
		case ColorObject::Type::Field: return 2;
		case ColorObject::Type::Rectangle: return 3;
		case ColorObject::Type::Picture:
			return isPictureFile(object.picture) ? 5 : 4;
		}
		return 0;
	};
	const auto typeText = [&](const ColorObject &object) -> std::string {
		switch (object.type) {
		case ColorObject::Type::Button: return "buttonType";
		case ColorObject::Type::Field: return "fieldType";
		case ColorObject::Type::Rectangle: return "rectType";
		case ColorObject::Type::Picture:
			return isPictureFile(object.picture) ? "pictFileType" : "pictType";
		}
		return {};
	};
	const auto indexOf = [](const std::vector<ColorObject> &objects, int index) {
		if (index < 1 || index > int(objects.size())) return -1;
		return index - 1;
	};
	const auto insertAt = [](std::vector<ColorObject> &objects, ColorObject object, int index) {
		if (index < 0 || index >= int(objects.size())) {
			objects.push_back(std::move(object));
		} else {
			objects.insert(objects.begin() + index, std::move(object));
		}
	};
	const auto changed = [this] {
		m_colorDirty = true;
		touch();
		refresh();
	};
	const auto isPart = [](const ColorObject &object) {
		return object.type == ColorObject::Type::Button || object.type == ColorObject::Type::Field;
	};
	const auto naturalPicture = [&](const std::string &name, bool asFile) -> QSize {
		ColorObject probe;
		probe.type = ColorObject::Type::Picture;
		probe.picture = name;
		probe.pictureFile = asFile;
		const QImage image = resolveColorPicture(probe);
		return image.isNull() ? QSize() : image.size();
	};
	const auto parsePictureBounds = [&](const std::string &text, const std::string &name,
			bool asFile, Rect &rect) -> bool {
		std::vector<int> values;
		if (!parseInts(text, values)) return false;
		if (values.size() >= 4) {
			rect = Rect{ values[1], values[0], values[3], values[2] };
			return true;
		}
		if (values.size() >= 2) {
			const QSize size = naturalPicture(name, asFile);
			rect = Rect{ values[1], values[0], values[1] + std::max(size.height(), 0),
				values[0] + std::max(size.width(), 0) };
			return true;
		}
		return false;
	};
	const auto previewsFor = [&](const std::string &layerName) -> std::vector<ColorObject> & {
		if (isBackground(layerName)) {
			layerId = background().id;
			return m_colorBackgroundPreviews[layerId];
		}
		layerId = card().id;
		return m_colorCardPreviews[layerId];
	};
	const auto parseEffect = [](const std::string &name) -> VisualEffect {
		VisualEffect effect;
		const std::string l = lowerAscii(name);
		if (l == "fromleft") effect.effect = "wipe left";
		else if (l == "fromright") effect.effect = "wipe right";
		else if (l == "fromtop") effect.effect = "wipe down";
		else if (l == "frombottom") effect.effect = "wipe up";
		else if (l == "fromtopleft" || l == "frombottomright") effect.effect = "wipe left";
		else if (l == "fromtopright" || l == "frombottomleft") effect.effect = "wipe right";
		else if (l == "dissolve") effect.effect = "dissolve";
		else if (l == "irisopen") effect.effect = "iris open";
		else if (l == "irisclose") effect.effect = "iris close";
		else if (l == "checkerboardopen" || l == "checkerboardclose"
				|| l == "circlecheckeropen" || l == "circlecheckerclose") effect.effect = "checkerboard";
		else if (l == "barndooropen") effect.effect = "barn door open";
		else if (l == "barndoorclose") effect.effect = "barn door close";
		else if (l == "combvertical" || l == "combhorizontal"
				|| l == "venetianblindshorizontal" || l == "venetianblindsvertical") {
			effect.effect = "venetian blinds";
		} else if (l == "rectopen" || l == "rakehorizopen" || l == "rakevertopen") {
			effect.effect = "iris open";
		} else if (l == "rectclose" || l == "rakehorizclose" || l == "rakevertclose") {
			effect.effect = "iris close";
		} else if (l == "stamp" || l.empty()) {
			effect.effect = "plain";
		} else {
			effect.effect = l;
		}
		return effect;
	};

	if (selector == "install") {
		double depth = 8;
		if (!arg(0).empty()) toNumber(arg(0), depth);
		if (std::isfinite(depth)) m_addColorDepth = std::clamp(int(depth), 1, 32);
		else m_addColorDepth = 8;
		m_addColorEnabled = true;
		m_state.color = true;
		refresh();
		return {};
	}
	if (selector == "remove") {
		m_addColorEnabled = false;
		m_state.color = false;
		m_addColorActive = false;
		m_state.colorCardPreviews.clear();
		m_state.colorBackgroundPreviews.clear();
		m_colorCardPreviews.clear();
		m_colorBackgroundPreviews.clear();
		refresh();
		return {};
	}
	if (selector == "enable") {
		m_addColorEnabled = true;
		m_state.color = true;
		refresh();
		return {};
	}
	if (selector == "disable") {
		m_addColorEnabled = false;
		m_state.color = false;
		refresh();
		return {};
	}
	if (selector == "depth") return std::to_string(m_addColorDepth);
	if (selector == "colorcard" || selector == "colorcardlayered" || selector == "colorbackground") {
		const std::string effectName = arg(0);
		int duration = 60;
		if (!arg(1).empty()) {
			double n = 0;
			if (toNumber(arg(1), n)) duration = std::max(0, int(n));
		}
		const bool animate = !effectName.empty() && m_view
			&& QGuiApplication::platformName() != "offscreen";
		const QImage before = animate ? m_renderer.render(m_current, m_state) : QImage();
		m_colorCardPreviews.erase(card().id);
		m_colorBackgroundPreviews.erase(background().id);
		m_state.colorCardPreviews.clear();
		m_state.colorBackgroundPreviews.clear();
		if (selector == "colorbackground") {
			m_state.colorCardVisible = false;
			m_state.colorLayered = false;
		} else {
			m_state.colorCardVisible = true;
			m_state.colorLayered = selector == "colorcardlayered";
		}
		syncColorState();
		if (animate && !before.isNull()) {
			VisualEffect effect = parseEffect(effectName);
			effect.durationMs = std::clamp(duration * 1000 / 60, 1, 5000);
			const QImage after = m_renderer.render(m_current, m_state);
			m_view->playVisualEffects({ effect }, before, after);
		}
		refresh();
		return {};
	}
	if (selector == "compact") {
		const std::string layerName = arg(0);
		std::vector<ColorObject> &objects = *layer(layerName);
		const bool bg = isBackground(layerName);
		const Layer *l = layerFor(layerId, bg);
		if (!l) return {};
		beginUndo("Compact Color Database");
		const size_t before = objects.size();
		objects.erase(std::remove_if(objects.begin(), objects.end(),
			[l, &isPart](const ColorObject &object) {
				if (!isPart(object)) return false;
				const Part *part = l->part(object.id);
				return !part || part->isButton != (object.type == ColorObject::Type::Button);
			}), objects.end());
		if (objects.size() != before) changed();
		return {};
	}
	if (selector == "sort") {
		std::vector<ColorObject> &objects = *layer(arg(0));
		beginUndo("Sort Color Database");
		std::stable_partition(objects.begin(), objects.end(),
			[](const ColorObject &object) {
				return object.type == ColorObject::Type::Rectangle
					|| object.type == ColorObject::Type::Picture;
			});
		changed();
		return {};
	}
	if (selector == "getbitscall") return {};
	if (selector == "ispictureduplicate" || selector == "isduplicatepicture"
			|| selector == "isduplicatepicturefile") {
		const std::string name = arg(0);
		int refs = 0;
		auto countIn = [&](const std::map<int, std::vector<ColorObject>> &db) {
			for (const auto &[id, objects] : db) {
				(void)id;
				for (const ColorObject &object : objects) {
					if (object.type == ColorObject::Type::Picture
							&& lowerAscii(object.picture) == lowerAscii(name)) refs++;
				}
			}
		};
		countIn(m_stack->colorCards);
		countIn(m_stack->colorBackgrounds);
		return refs > 1 ? "true" : "false";
	}
	if (selector == "palette") {
		showAddColorPalette();
		return {};
	}
	if (selector == "mode") {
		if (!arg(0).empty()) {
			const int mode = std::atoi(arg(0).c_str());
			if (mode != m_addColorMode) {
				m_addColorTarget = ObjectRef();
				m_addColorObject = {};
			}
			m_addColorMode = mode;
			updateAddColorPalette();
		}
		return {};
	}
	if (selector == "close") {
		if (m_addColorPalette) m_addColorPalette->hide();
		m_addColorActive = false;
		m_addColorTarget = ObjectRef();
		m_addColorObject = {};
		updateAddColorPalette();
		return {};
	}

	if (selector == "getbuttonindex" || selector == "getfieldindex") {
		const bool wantButton = selector == "getbuttonindex";
		std::vector<ColorObject> &objects = *layer(arg(0));
		for (size_t i = 0; i < objects.size(); i++) {
			const ColorObject &object = objects[i];
			if ((wantButton ? object.type == ColorObject::Type::Button : object.type == ColorObject::Type::Field)
					&& object.id == std::atoi(arg(1).c_str())) {
				return std::to_string(i + 1);
			}
		}
		return "-1";
	}

	if (selector == "getobjectclicked") {
		std::vector<ColorObject> &objects = *layer(arg(0));
		const bool bg = isBackground(arg(0));
		std::vector<int> point;
		if (!parseInts(arg(1), point) || point.size() < 2) return "-1,-1";
		std::string filter = lowerAscii(arg(2));
		filter.erase(std::remove_if(filter.begin(), filter.end(), [](char c) {
			return !std::isalnum(uint8_t(c));
		}), filter.end());
		int wanted = 0;
		if (filter == "buttontype" || filter == "btn" || filter == "button") wanted = 1;
		else if (filter == "fieldtype" || filter == "fld" || filter == "field") wanted = 2;
		else if (filter == "recttype" || filter == "rect" || filter == "rectangle") wanted = 3;
		else if (filter == "picttype" || filter == "pict") wanted = 4;
		else if (filter == "pictfiletype" || filter == "pictfile") wanted = 5;
		for (int i = int(objects.size()) - 1; i >= 0; i--) {
			const ColorObject &object = objects[size_t(i)];
			if (object.hidden) continue;
			const int typeNum = objectTypeNumber(object);
			if (wanted && typeNum != wanted) continue;
			QRect rect;
			if (!objectRect(object, bg, rect) || !rect.contains(point[0], point[1])) continue;
			return std::to_string(i + 1) + "," + std::to_string(typeNum);
		}
		return "-1,-1";
	}

	if (selector == "getobjectbounds" || selector == "getobjectcolor" || selector == "getobjectbevel"
			|| selector == "getobjecttype" || selector == "getpictname") {
		std::vector<ColorObject> &objects = *layer(arg(0));
		const int i = indexOf(objects, std::atoi(arg(1).c_str()));
		if (i < 0) return {};
		const ColorObject &object = objects[size_t(i)];
		if (selector == "getobjectcolor") {
			const std::string colors = colorText(object.color);
			if (object.type == ColorObject::Type::Picture) {
				return colors + "," + (object.transparent ? "t" : "o");
			}
			return colors;
		}
		if (selector == "getobjectbevel") return std::to_string(object.bevel);
		if (selector == "getobjecttype") return typeText(object);
		if (selector == "getpictname") {
			return object.type == ColorObject::Type::Picture ? object.picture : std::string();
		}
		QRect rect;
		if (!objectRect(object, isBackground(arg(0)), rect)) return {};
		return std::to_string(rect.left()) + "," + std::to_string(rect.top()) + ","
			+ std::to_string(rect.right() + 1) + "," + std::to_string(rect.bottom() + 1);
	}

	if (selector == "addbutton" || selector == "addfield") {
		std::vector<ColorObject> &objects = *layer(arg(0));
		ColorObject object;
		object.type = selector == "addbutton" ? ColorObject::Type::Button : ColorObject::Type::Field;
		object.id = std::atoi(arg(1).c_str());
		parseColor(arg(2), object.color);
		object.bevel = std::atoi(arg(3).c_str());
		beginUndo("Color Object");
		int index = arg(4).empty() ? -1 : std::atoi(arg(4).c_str());
		insertAt(objects, object, index < 0 ? -1 : std::max(index - 1, 0));
		changed();
		return {};
	}
	if (selector == "addrect") {
		std::vector<ColorObject> &objects = *layer(arg(0));
		ColorObject object;
		object.type = ColorObject::Type::Rectangle;
		parseRect(arg(1), object.rect);
		parseColor(arg(2), object.color);
		object.bevel = std::atoi(arg(3).c_str());
		beginUndo("Color Rectangle");
		int index = arg(4).empty() ? -1 : std::atoi(arg(4).c_str());
		insertAt(objects, object, index < 0 ? -1 : std::max(index - 1, 0));
		changed();
		return {};
	}
	if (selector == "addpict" || selector == "addpictfile") {
		std::vector<ColorObject> &objects = *layer(arg(0));
		ColorObject object;
		object.type = ColorObject::Type::Picture;
		object.picture = arg(1);
		object.pictureFile = selector == "addpictfile";
		if (!parsePictureBounds(arg(2), object.picture, object.pictureFile, object.rect)) {
			object.rect = Rect{};
		}
		object.transparent = lowerAscii(arg(3)) == "t";
		beginUndo("Color Picture");
		int index = arg(4).empty() ? -1 : std::atoi(arg(4).c_str());
		insertAt(objects, object, index < 0 ? -1 : std::max(index - 1, 0));
		changed();
		return {};
	}

	if (selector == "colorrect" || selector == "colorbutton" || selector == "colorfield"
			|| selector == "colorpict" || selector == "colorpictfile") {
		std::vector<ColorObject> &previews = previewsFor(arg(0));
		ColorObject object;
		if (selector == "colorbutton" || selector == "colorfield") {
			object.type = selector == "colorbutton" ? ColorObject::Type::Button : ColorObject::Type::Field;
			object.id = std::atoi(arg(1).c_str());
			parseColor(arg(2), object.color);
			object.bevel = std::atoi(arg(3).c_str());
		} else if (selector == "colorrect") {
			object.type = ColorObject::Type::Rectangle;
			parseRect(arg(1), object.rect);
			parseColor(arg(2), object.color);
			object.bevel = std::atoi(arg(3).c_str());
		} else {
			object.type = ColorObject::Type::Picture;
			object.picture = arg(1);
			object.pictureFile = selector == "colorpictfile";
			if (!parsePictureBounds(arg(2), object.picture, object.pictureFile, object.rect)) {
				object.rect = Rect{};
			}
			object.transparent = lowerAscii(arg(3)) == "t";
		}
		previews.push_back(std::move(object));
		refresh();
		return {};
	}

	if (selector == "removeobject" || selector == "removebutton" || selector == "removefield") {
		std::vector<ColorObject> &objects = *layer(arg(0));
		beginUndo("Remove Color Object");
		if (selector == "removeobject") {
			const int i = indexOf(objects, std::atoi(arg(1).c_str()));
			if (i >= 0) objects.erase(objects.begin() + i);
		} else {
			const bool button = selector == "removebutton";
			const int id = std::atoi(arg(1).c_str());
			objects.erase(std::remove_if(objects.begin(), objects.end(),
				[button, id](const ColorObject &object) {
					return object.id == id
						&& (button ? object.type == ColorObject::Type::Button
							: object.type == ColorObject::Type::Field);
				}), objects.end());
		}
		changed();
		return {};
	}

	if (selector == "changeobjectcolor" || selector == "changeobjectbounds"
			|| selector == "changeobjectbevel" || selector == "changeobjecttransparency") {
		std::vector<ColorObject> &objects = *layer(arg(0));
		const int i = indexOf(objects, std::atoi(arg(1).c_str()));
		if (i < 0) return {};
		ColorObject &object = objects[size_t(i)];
		beginUndo("Change Color Object");
		if (selector == "changeobjectcolor") parseColor(arg(2), object.color);
		else if (selector == "changeobjectbounds") parsePictureBounds(arg(2),
			object.picture, object.pictureFile, object.rect);
		else if (selector == "changeobjectbevel") object.bevel = std::atoi(arg(2).c_str());
		else object.transparent = lowerAscii(arg(2)) == "t";
		changed();
		return {};
	}

	if (selector == "enableobject" || selector == "disableobject") {
		std::vector<ColorObject> &objects = *layer(arg(0));
		const int i = indexOf(objects, std::atoi(arg(1).c_str()));
		if (i < 0) return {};
		objects[size_t(i)].hidden = selector == "disableobject";
		changed();
		return {};
	}

	if (selector == "moveforward" || selector == "movebackward" || selector == "movetofront"
			|| selector == "movetoback") {
		std::vector<ColorObject> &objects = *layer(arg(0));
		const int i = indexOf(objects, std::atoi(arg(1).c_str()));
		if (i < 0) return {};
		beginUndo("Move Color Object");
		ColorObject object = objects[size_t(i)];
		objects.erase(objects.begin() + i);
		int newIndex = 0;
		if (selector == "movetofront") {
			objects.push_back(object);
			newIndex = int(objects.size()) - 1;
		} else if (selector == "movetoback") {
			objects.insert(objects.begin(), object);
			newIndex = 0;
		} else if (selector == "moveforward") {
			newIndex = std::min(i + 1, int(objects.size()));
			objects.insert(objects.begin() + newIndex, object);
		} else {
			newIndex = std::max(i - 1, 0);
			objects.insert(objects.begin() + newIndex, object);
		}
		changed();
		return std::to_string(newIndex + 1);
	}

	return {};
}

void ZacCardWindow::showSuperGrouper() {
	auto *panel = new QWidget(this, Qt::Tool | Qt::FramelessWindowHint
		| Qt::WindowStaysOnTopHint);
	panel->setWindowTitle("Super Grouper");
	auto *layout = new QVBoxLayout(panel);
	layout->setContentsMargins(6, 6, 6, 6);
	layout->setSpacing(4);
	auto *title = new QLabel("Super Grouper", panel);
	QFont titleFont = title->font();
	titleFont.setBold(true);
	title->setFont(titleFont);
	layout->addWidget(title);
	auto *status = new QLabel("No objects grouped.", panel);
	status->setWordWrap(true);
	m_groupStatus = status;
	layout->addWidget(status);
	auto *group = new QPushButton("Group Objects", panel);
	group->setObjectName("groupButton");
	QObject::connect(group, &QPushButton::clicked, panel, [this] {
		if (m_groupSelecting) {
			finishGroupSelection();
		} else {
			m_group.clear();
			m_groupSelecting = true;
			updateGroupPalette();
			refresh();
		}
	});
	layout->addWidget(group);
	auto *clear = new QPushButton("Clear Group", panel);
	QObject::connect(clear, &QPushButton::clicked, panel, [this] {
		m_group.clear();
		m_groupSelecting = false;
		updateGroupPalette();
		refresh();
	});
	layout->addWidget(clear);
	const auto addAction = [&](const char *text, const char *name,
			void (ZacCardWindow::*action)()) {
		auto *button = new QPushButton(toQString(text), panel);
		button->setObjectName(name);
		QObject::connect(button, &QPushButton::clicked, panel, [this, action] { (this->*action)(); });
		layout->addWidget(button);
		return button;
	};
	addAction("Move…", "moveGroup", &ZacCardWindow::groupMove);
	addAction("Align…", "alignGroup", &ZacCardWindow::groupAlign);
	addAction("Space…", "spaceGroup", &ZacCardWindow::groupSpace);
	addAction("Duplicate", "duplicateGroup", &ZacCardWindow::groupDuplicate);
	addAction("Delete", "deleteGroup", &ZacCardWindow::groupDelete);
	auto *close = new QPushButton("Close", panel);
	QObject::connect(close, &QPushButton::clicked, panel, [this, panel] {
		m_groupSelecting = false;
		m_group.clear();
		panel->hide();
		panel->deleteLater();
		m_superGrouper = nullptr;
		m_groupStatus = nullptr;
		refresh();
	});
	layout->addWidget(close);
	panel->adjustSize();
	panel->move(geometry().right() - panel->width() - 20, geometry().top() + 60);
	panel->show();
	m_superGrouper = panel;
	updateGroupPalette();
}

void ZacCardWindow::finishGroupSelection() {
	m_groupSelecting = false;
	updateGroupPalette();
	refresh();
}

void ZacCardWindow::toggleGroupPart(const ObjectRef &part) {
	if (!m_groupSelecting) return;
	for (auto it = m_group.begin(); it != m_group.end(); ++it) {
		if (*it == part) {
			m_group.erase(it);
			updateGroupPalette();
			return;
		}
	}
	m_group.push_back(part);
	updateGroupPalette();
}

std::vector<QRect> ZacCardWindow::groupOutlines() {
	std::vector<QRect> out;
	for (const ObjectRef &ref : m_group) {
		const Part *part = findPart(ref);
		if (part) out.push_back(QRect(part->rect.left, part->rect.top,
			part->rect.width(), part->rect.height()));
	}
	return out;
}

void ZacCardWindow::updateGroupPalette() {
	if (!m_superGrouper) return;
	if (m_groupStatus) {
		if (m_groupSelecting) {
			m_groupStatus->setText(QString("Selecting: click buttons and fields on the card. %1 chosen.")
				.arg(m_group.size()));
		} else if (m_group.empty()) {
			m_groupStatus->setText("No objects grouped.");
		} else {
			m_groupStatus->setText(QString("%1 object(s) grouped.").arg(m_group.size()));
		}
	}
	if (auto *group = m_superGrouper->findChild<QPushButton *>("groupButton")) {
		group->setText(m_groupSelecting ? "Done Selecting" : "Group Objects");
	}
	for (const char *name : { "moveGroup", "alignGroup", "spaceGroup", "duplicateGroup", "deleteGroup" }) {
		if (auto *button = m_superGrouper->findChild<QPushButton *>(name)) {
			button->setEnabled(!m_group.empty());
		}
	}
}

void ZacCardWindow::groupMove() {
	if (m_group.empty()) return;
	bool ok = false;
	const QString text = QInputDialog::getText(this, "Super Grouper",
		"Move the group by (x,y) pixels:", QLineEdit::Normal, "10,10", &ok);
	if (!ok) return;
	std::vector<int> delta;
	if (!parseInts(fromQString(text), delta) || delta.size() != 2) return;
	beginUndo("Move Group");
	for (const ObjectRef &ref : m_group) {
		Part *part = findPart(ref);
		if (!part) continue;
		part->rect.left += delta[0];
		part->rect.right += delta[0];
		part->rect.top += delta[1];
		part->rect.bottom += delta[1];
	}
	touch();
	refresh();
}

void ZacCardWindow::groupAlign() {
	if (m_group.empty()) return;
	bool ok = false;
	const QString edge = QInputDialog::getItem(this, "Super Grouper", "Align the group:",
		{ "Left", "Center", "Right", "Top", "Middle", "Bottom" }, 0, false, &ok);
	if (!ok) return;
	QRect box;
	bool first = true;
	for (const ObjectRef &ref : m_group) {
		if (const Part *part = findPart(ref)) {
			const QRect r(part->rect.left, part->rect.top, part->rect.width(), part->rect.height());
			box = first ? r : box.united(r);
			first = false;
		}
	}
	if (first) return;
	beginUndo("Align Group");
	for (const ObjectRef &ref : m_group) {
		Part *part = findPart(ref);
		if (!part) continue;
		const int w = part->rect.width(), h = part->rect.height();
		if (edge == "Left") {
			part->rect.left = box.left();
			part->rect.right = part->rect.left + w;
		} else if (edge == "Right") {
			part->rect.right = box.right();
			part->rect.left = part->rect.right - w;
		} else if (edge == "Center") {
			const int center = box.center().x();
			part->rect.left = center - w / 2;
			part->rect.right = part->rect.left + w;
		} else if (edge == "Top") {
			part->rect.top = box.top();
			part->rect.bottom = part->rect.top + h;
		} else if (edge == "Bottom") {
			part->rect.bottom = box.bottom();
			part->rect.top = part->rect.bottom - h;
		} else {
			const int middle = box.center().y();
			part->rect.top = middle - h / 2;
			part->rect.bottom = part->rect.top + h;
		}
	}
	touch();
	refresh();
}

void ZacCardWindow::groupSpace() {
	if (m_group.size() < 2) return;
	bool ok = false;
	const QString direction = QInputDialog::getItem(this, "Super Grouper", "Adjust spacing:",
		{ "Horizontal", "Vertical" }, 0, false, &ok);
	if (!ok) return;
	const int spacing = QInputDialog::getInt(this, "Super Grouper",
		"Distance between objects in pixels:", 5, -500, 500, 1, &ok);
	if (!ok) return;
	const bool horizontal = direction == "Horizontal";
	std::vector<ObjectRef> ordered = m_group;
	std::sort(ordered.begin(), ordered.end(), [this, horizontal](const ObjectRef &a, const ObjectRef &b) {
		const Part *pa = findPart(a);
		const Part *pb = findPart(b);
		if (!pa || !pb) return pa != nullptr;
		return horizontal ? pa->rect.left < pb->rect.left : pa->rect.top < pb->rect.top;
	});
	beginUndo("Space Group");
	for (size_t i = 1; i < ordered.size(); i++) {
		Part *previous = findPart(ordered[i - 1]);
		Part *part = findPart(ordered[i]);
		if (!previous || !part) continue;
		if (horizontal) {
			const int left = previous->rect.right + spacing;
			part->rect.right = left + part->rect.width();
			part->rect.left = left;
		} else {
			const int top = previous->rect.bottom + spacing;
			part->rect.bottom = top + part->rect.height();
			part->rect.top = top;
		}
	}
	touch();
	refresh();
}

void ZacCardWindow::groupDuplicate() {
	if (m_group.empty()) return;
	beginUndo("Duplicate Group");
	std::vector<ObjectRef> copies;
	for (const ObjectRef &ref : m_group) {
		Layer *layer = nullptr;
		Part *part = findPart(ref, &layer);
		if (!part || !layer) continue;
		int id = std::max(layer->nextPartId, 1);
		for (const Part &existing : layer->parts) id = std::max(id, existing.id + 1);
		Part copy = *part;
		copy.id = id;
		copy.rect.left += 10;
		copy.rect.right += 10;
		copy.rect.top += 10;
		copy.rect.bottom += 10;
		const Card &context = cardForRef(ref);
		const PartContent *oldContent = partText(*m_stack, context, *part, ref.backgroundPart);
		const std::string oldText = oldContent ? oldContent->text : std::string();
		const std::vector<StyleRun> oldRuns = oldContent ? oldContent->runs : std::vector<StyleRun>();
		layer->nextPartId = id + 1;
		layer->parts.push_back(copy);
		if (oldContent) {
			setPartText(*m_stack, const_cast<Card &>(context), layer->parts.back(),
				ref.backgroundPart, oldText);
			const bool cardPartText = !ref.backgroundPart;
			Layer *textLayer = cardPartText || !(copy.isButton || copy.sharedText)
				? &const_cast<Card &>(context) : layer;
			if (PartContent *madeContent = textLayer->content(cardPartText, id)) {
				madeContent->runs = oldRuns;
			}
		}
		ObjectRef made = ref;
		made.partId = id;
		copies.push_back(made);
	}
	m_group = copies;
	touch();
	refresh();
	updateGroupPalette();
}

void ZacCardWindow::groupDelete() {
	if (m_group.empty()) return;
	beginUndo("Delete Group");
	std::vector<std::pair<Layer *, int>> doomed;
	for (const ObjectRef &ref : m_group) {
		Layer *layer = nullptr;
		Part *part = findPart(ref, &layer);
		if (part && layer) doomed.push_back({ layer, part->id });
	}
	for (const auto &[layer, id] : doomed) {
		layer->parts.erase(std::remove_if(layer->parts.begin(), layer->parts.end(),
			[id](const Part &part) { return part.id == id; }), layer->parts.end());
	}
	m_group.clear();
	m_groupSelecting = false;
	touch();
	refresh();
	updateGroupPalette();
}

void ZacCardWindow::showWindowManager() {
	auto *panel = new QWidget(this, Qt::Tool | Qt::FramelessWindowHint
		| Qt::WindowStaysOnTopHint);
	panel->setWindowTitle("Window Mgr.");
	auto *layout = new QVBoxLayout(panel);
	layout->setContentsMargins(6, 6, 6, 6);
	layout->setSpacing(4);
	auto *title = new QLabel("Window Manager", panel);
	QFont titleFont = title->font();
	titleFont.setBold(true);
	title->setFont(titleFont);
	layout->addWidget(title);
	m_windowList = new QListWidget(panel);
	m_windowList->setMinimumWidth(220);
	m_windowList->setMinimumHeight(130);
	layout->addWidget(m_windowList);
	QObject::connect(m_windowList, &QListWidget::itemDoubleClicked, panel, [this] {
		if (ZacCardWindow *w = selectedWindow()) {
			w->show();
			w->raise();
			w->activateWindow();
		}
	});
	auto *row1 = new QHBoxLayout;
	auto *show = new QPushButton("Show", panel);
	auto *close = new QPushButton("Close", panel);
	auto *refresh = new QPushButton("Refresh", panel);
	QObject::connect(show, &QPushButton::clicked, panel, [this] {
		if (ZacCardWindow *w = selectedWindow()) {
			w->show();
			w->raise();
			w->activateWindow();
		}
	});
	QObject::connect(close, &QPushButton::clicked, panel, [this] {
		if (ZacCardWindow *w = selectedWindow()) {
			w->close();
			refreshWindowList();
		}
	});
	QObject::connect(refresh, &QPushButton::clicked, panel, [this] { refreshWindowList(); });
	row1->addWidget(show);
	row1->addWidget(close);
	row1->addWidget(refresh);
	layout->addLayout(row1);
	auto *cascade = new QPushButton("Cascade Windows", panel);
	QObject::connect(cascade, &QPushButton::clicked, panel, [] {
		if (QScreen *screen = QGuiApplication::primaryScreen()) {
			const QRect area = screen->availableGeometry();
			int step = 0;
			for (ZacCardWindow *w : s_windows) {
				w->move(area.left() + 20 + step * 24, area.top() + 20 + step * 24);
				w->raise();
				step++;
			}
		}
	});
	layout->addWidget(cascade);
	auto *row2 = new QHBoxLayout;
	for (const char *where : { "Center", "Top", "Left", "Right", "Bottom" }) {
		auto *button = new QPushButton(where, panel);
		const std::string place = where;
		QObject::connect(button, &QPushButton::clicked, panel, [this, place] {
			ZacCardWindow *target = selectedWindow();
			if (!target) target = this;
			if (QScreen *screen = QGuiApplication::primaryScreen()) {
				const QRect area = screen->availableGeometry();
				const QSize size = target->frameGeometry().size();
				int x = target->x(), y = target->y();
				if (place == "Center") {
					x = area.center().x() - size.width() / 2;
					y = area.center().y() - size.height() / 2;
				} else if (place == "Top") {
					x = area.center().x() - size.width() / 2;
					y = area.top() + 20;
				} else if (place == "Left") {
					x = area.left() + 20;
					y = area.center().y() - size.height() / 2;
				} else if (place == "Right") {
					x = area.right() - size.width() - 20;
					y = area.center().y() - size.height() / 2;
				} else {
					x = area.center().x() - size.width() / 2;
					y = area.bottom() - size.height() - 20;
				}
				target->move(x, y);
				target->raise();
			}
		});
		row2->addWidget(button);
	}
	layout->addLayout(row2);
	auto *closePalette = new QPushButton("Close Palette", panel);
	QObject::connect(closePalette, &QPushButton::clicked, panel, [this, panel] {
		panel->hide();
		panel->deleteLater();
		m_windowManager = nullptr;
		m_windowList = nullptr;
	});
	layout->addWidget(closePalette);
	panel->adjustSize();
	panel->move(geometry().right() - panel->width() - 20, geometry().top() + 100);
	panel->show();
	m_windowManager = panel;
	refreshWindowList();
}

void ZacCardWindow::refreshWindowList() {
	if (!m_windowList) return;
	const QString selected = m_windowList->currentItem()
		? m_windowList->currentItem()->text() : QString();
	m_windowList->clear();
	for (ZacCardWindow *w : s_windows) {
		m_windowList->addItem(w->windowTitle());
	}
	for (int i = 0; i < m_windowList->count(); i++) {
		if (m_windowList->item(i)->text() == selected) {
			m_windowList->setCurrentRow(i);
			break;
		}
	}
}

ZacCardWindow *ZacCardWindow::selectedWindow() {
	if (!m_windowList || !m_windowList->currentItem()) return this;
	const QString wanted = m_windowList->currentItem()->text();
	for (ZacCardWindow *w : s_windows) {
		if (w->windowTitle() == wanted) return w;
	}
	return this;
}

ZacPictureWindow *ZacCardWindow::findPictureWindow(const std::string &name) {
	const std::string wanted = lowerAscii(name);
	for (auto &entry : m_pictureWindows) {
		if (entry && lowerAscii(entry->name) == wanted) return entry.get();
	}
	return nullptr;
}

const ZacPictureWindow *ZacCardWindow::findPictureWindow(const std::string &name) const {
	const std::string wanted = lowerAscii(name);
	for (const auto &entry : m_pictureWindows) {
		if (entry && lowerAscii(entry->name) == wanted) return entry.get();
	}
	return nullptr;
}

ZacPictureWindow *ZacCardWindow::newPictureWindow(const std::string &name) {
	auto entry = std::make_unique<ZacPictureWindow>();
	entry->id = m_nextPictureId++;
	entry->name = name;
	entry->title = toQString(name);
	m_pictureWindows.push_back(std::move(entry));
	return m_pictureWindows.back().get();
}

void ZacCardWindow::removePictureWindow(int id) {
	auto it = std::find_if(m_pictureWindows.begin(), m_pictureWindows.end(),
		[id](const std::unique_ptr<ZacPictureWindow> &entry) { return entry && entry->id == id; });
	if (it == m_pictureWindows.end()) return;
	if ((*it)->widget) {
		QWidget *widget = (*it)->widget;
		(*it)->widget = nullptr;
		widget->hide();
		widget->deleteLater();
	}
	m_pictureWindows.erase(it);
}

void ZacCardWindow::closePictureViewer(ZacPictureWindow &pw, bool notify) {
	if (pw.widget) {
		QWidget *widget = pw.widget;
		pw.widget = nullptr;
		widget->hide();
		widget->deleteLater();
	}
	pw.visible = false;
	if (notify && !m_closing) {
		sendMessage(thisCard(), "closePicture", {}, true);
	}
}

void ZacCardWindow::closeAllPictureWindows() {
	for (auto &entry : m_pictureWindows) {
		if (entry && entry->widget) {
			QWidget *widget = entry->widget;
			entry->widget = nullptr;
			widget->hide();
			widget->deleteLater();
		}
	}
}

void ZacCardWindow::syncPictureWindow(ZacPictureWindow &pw) {
	if (pw.style == "rect") {
		if (pw.widget) closePictureViewer(pw, false);
		refresh();
		return;
	}
	if (!pw.widget) {
		const int id = pw.id;
		auto *viewer = new PictureViewer(pw.title, pw.image, [this, id] {
			ZacPictureWindow *target = nullptr;
			for (auto &entry : m_pictureWindows) {
				if (entry && entry->id == id) target = entry.get();
			}
			if (!target) return;
			target->visible = false;
			target->widget = nullptr;
			if (!m_closing) sendMessage(thisCard(), "closePicture", {}, true);
			QTimer::singleShot(0, this, [this, id] { removePictureWindow(id); });
		});
		pw.widget = viewer;
		const QImage &image = pw.image;
		if (pw.rectSet) {
			QRect local;
			if (parsePictureRect(pw.rect, local) && m_view) {
				const QPoint origin = m_view->mapToGlobal(QPoint(0, 0));
				viewer->setGeometry(origin.x() + local.left(), origin.y() + local.top(),
					local.width(), local.height());
			}
		} else if (!image.isNull()) {
			QScreen *screen = nullptr;
			if (QWindow *handle = windowHandle()) screen = handle->screen();
			if (!screen) screen = QGuiApplication::primaryScreen();
			QSize size = image.size();
			if (screen) {
				const QRect available = screen->availableGeometry();
				const QSize limit(std::max(200, available.width() - 80),
					std::max(150, available.height() - 100));
				if (size.width() > limit.width() || size.height() > limit.height()) {
					size = size.scaled(limit, Qt::KeepAspectRatio);
				}
				const QRect target = geometry();
				QPoint at(target.center().x() - size.width() / 2,
					target.center().y() - size.height() / 2);
				at.setX(std::clamp(at.x(), available.left() + 10, available.right() - size.width() - 10));
				at.setY(std::clamp(at.y(), available.top() + 10, available.bottom() - size.height() - 10));
				viewer->resize(size);
				viewer->move(at);
			} else {
				viewer->resize(size);
			}
		} else {
			viewer->resize(320, 240);
		}
	}
	if (auto *viewer = dynamic_cast<PictureViewer *>(pw.widget.data())) {
		viewer->updateView(pw.image, pw.scale, pw.scrollX, pw.scrollY);
		if (pw.rectSet) {
			QRect local;
			if (parsePictureRect(pw.rect, local) && m_view) {
				const QPoint origin = m_view->mapToGlobal(QPoint(0, 0));
				viewer->setGeometry(origin.x() + local.left(), origin.y() + local.top(),
					local.width(), local.height());
			}
		}
	}
	if (pw.widget) {
		if (pw.visible) {
			pw.widget->show();
			pw.widget->raise();
		} else {
			pw.widget->hide();
		}
	}
}

std::string ZacCardWindow::showPicture(const std::string &file, const std::string &source,
		const std::string &style, bool visible, int depth, bool floating) {
	const std::string src = lowerAscii(source.empty() ? "file" : source);
	const std::string styleName = lowerAscii(style.empty() ? "zoom" : style);
	std::string name = file;
	const size_t sep = name.find_last_of(":/");
	if (sep != std::string::npos) name = name.substr(sep + 1);
	if (name.empty()) name = "Picture";

	QImage image;
	QString error;
	QString path;
	if (src == "resource") {
		const Resource *resource = nullptr;
		double number = 0;
		if (toNumber(file, number)) {
			for (ZacCardWindow *w : s_windows) {
				if (!w->m_stack) continue;
				resource = w->m_stack->resources.find(fourCC("PICT"), int(number));
				if (resource) break;
			}
		} else {
			for (ZacCardWindow *w : s_windows) {
				if (!w->m_stack) continue;
				resource = w->m_stack->resources.findNamed(fourCC("PICT"), file);
				if (resource) break;
			}
		}
		if (!resource) {
			error = "Couldn't display picture: there is no PICT resource \"" + toQString(file) + "\".";
		} else {
			image = decodePict(QByteArray(reinterpret_cast<const char *>(resource->data.data()),
				qsizetype(resource->data.size())), &error);
			if (image.isNull() && error.isEmpty()) error = "Couldn't display picture.";
			else if (image.isNull()) error = "Couldn't display picture: " + error;
		}
	} else if (src == "clipboard") {
		image = QGuiApplication::clipboard()->image();
		if (image.isNull()) error = "Couldn't display picture: the clipboard has no picture.";
	} else {
		path = resolveMacFile(toQString(file));
		if (path.isEmpty()) {
			error = "Couldn't display picture: \"" + toQString(file) + "\" wasn't found.";
		} else {
			image = loadPictureFile(path, &error);
			if (image.isNull()) {
				if (error.isEmpty()) error = "Couldn't display picture.";
				else error = "Couldn't display picture: " + error;
			}
		}
	}
	ZacPictureWindow *picture = findPictureWindow(name);
	if (!picture || picture->style != styleName) {
		picture = newPictureWindow(name);
		QRect defaultRect(0, 0, image.isNull() ? 100 : image.width(), image.isNull() ? 100 : image.height());
		picture->rect = std::to_string(defaultRect.left()) + "," + std::to_string(defaultRect.top()) + ","
			+ std::to_string(defaultRect.right() + 1) + "," + std::to_string(defaultRect.bottom() + 1);
	}
	/* Showing the same picture again updates its window instead of making
	 * a duplicate with the same name (History of Psychology's Show Picture
	 * button can be pressed repeatedly). */
	picture->path = path;
	picture->image = image;
	picture->style = styleName;
	picture->visible = visible;
	picture->floating = floating;
	picture->depth = depth;
	picture->error = fromQString(error);
	syncPictureWindow(*picture);
	refresh();
	return fromQString(error);
}

void ZacCardWindow::showWindow(const std::string &rawName) {
	const std::string name = resolveWindowName(rawName);
	const QString wanted = toQString(name);
	if (ZacPictureWindow *picture = findPictureWindow(name)) {
		picture->visible = true;
		syncPictureWindow(*picture);
		return;
	}
	if (m_templatePalette && wanted.compare("StackTemplatePal", Qt::CaseInsensitive) == 0) {
		m_templatePalette->show();
		m_templatePalette->raise();
	} else if (m_generalPalette && wanted.compare("GeneralPalette", Qt::CaseInsensitive) == 0) {
		m_generalPalette->show();
		m_generalPalette->raise();
	} else if (m_superGrouper && wanted.compare("Super Grouper", Qt::CaseInsensitive) == 0) {
		m_superGrouper->show();
		m_superGrouper->raise();
	} else if (m_windowManager && (wanted.compare("Window Mgr.", Qt::CaseInsensitive) == 0
			|| wanted.compare("Window Manager", Qt::CaseInsensitive) == 0)) {
		m_windowManager->show();
		m_windowManager->raise();
		refreshWindowList();
	} else if (wanted.compare("Message Watcher", Qt::CaseInsensitive) == 0) {
		ensureMessageWatcher();
		rebuildMessageWatcher();
		m_messageWatcher->show();
		m_messageWatcher->raise();
	} else if (wanted.compare("Variable Watcher", Qt::CaseInsensitive) == 0) {
		ensureVariableWatcher();
		rebuildVariableWatcher();
		m_variableWatcher->show();
		m_variableWatcher->raise();
	} else if (wanted.compare("Patterns", Qt::CaseInsensitive) == 0) {
		ensurePatternsPalette();
		updatePatternsPalette();
		m_patternsPalette->show();
		m_patternsPalette->raise();
	} else if (CustomPalette *palette = findCustomPalette(name)) {
		createCustomPaletteWidget(*palette);
		if (palette->widget) {
			palette->widget->show();
			palette->widget->raise();
		}
	} else if (m_addColorPalette && wanted.compare("AddColor", Qt::CaseInsensitive) == 0) {
		m_addColorPalette->show();
		m_addColorPalette->raise();
		m_addColorActive = true;
		updateAddColorPalette();
	} else if (m_xcmd && m_xcmd->running()) {
		std::string helperError;
		m_xcmd->showWindow(name, true, helperError);
		refreshXcmdSurface();
		refresh();
	}
}

void ZacCardWindow::hideWindow(const std::string &rawName) {
	const std::string name = resolveWindowName(rawName);
	const QString wanted = toQString(name);
	if (ZacPictureWindow *picture = findPictureWindow(name)) {
		picture->visible = false;
		syncPictureWindow(*picture);
		return;
	}
	if (m_templatePalette && wanted.compare("StackTemplatePal", Qt::CaseInsensitive) == 0) {
		m_templatePalette->hide();
	} else if (m_generalPalette && wanted.compare("GeneralPalette", Qt::CaseInsensitive) == 0) {
		m_generalPalette->hide();
	} else if (m_superGrouper && wanted.compare("Super Grouper", Qt::CaseInsensitive) == 0) {
		m_superGrouper->hide();
	} else if (m_windowManager && (wanted.compare("Window Mgr.", Qt::CaseInsensitive) == 0
			|| wanted.compare("Window Manager", Qt::CaseInsensitive) == 0)) {
		m_windowManager->hide();
	} else if (wanted.compare("Message Watcher", Qt::CaseInsensitive) == 0) {
		if (m_messageWatcher) m_messageWatcher->hide();
	} else if (wanted.compare("Variable Watcher", Qt::CaseInsensitive) == 0) {
		if (m_variableWatcher) m_variableWatcher->hide();
	} else if (wanted.compare("Patterns", Qt::CaseInsensitive) == 0) {
		if (m_patternsPalette) m_patternsPalette->hide();
	} else if (CustomPalette *palette = findCustomPalette(name)) {
		if (palette->widget) palette->widget->hide();
	} else if (m_addColorPalette && wanted.compare("AddColor", Qt::CaseInsensitive) == 0) {
		m_addColorPalette->hide();
		m_addColorActive = false;
	} else if (m_xcmd && m_xcmd->running()) {
		std::string helperError;
		m_xcmd->showWindow(name, false, helperError);
		refreshXcmdSurface();
		refresh();
	}
}

void ZacCardWindow::closeWindow(const std::string &rawName) {
	const std::string name = resolveWindowName(rawName);
	const QString wanted = toQString(name);
	if (ZacPictureWindow *picture = findPictureWindow(name)) {
		const int id = picture->id;
		removePictureWindow(id);
		refresh();
		return;
	}
	for (QWidget *widget : QApplication::topLevelWidgets()) {
		if (widget != this && widget->objectName() == "textDocumentWindow"
				&& widget->windowTitle().compare(wanted, Qt::CaseInsensitive) == 0) {
			widget->close();
			return;
		}
	}
	if (m_templatePalette && wanted.compare("StackTemplatePal", Qt::CaseInsensitive) == 0) {
		m_templatePalette->hide();
		m_templatePalette->deleteLater();
		m_templatePalette = nullptr;
	} else if (m_generalPalette && wanted.compare("GeneralPalette", Qt::CaseInsensitive) == 0) {
		m_generalPalette->hide();
		m_generalPalette->deleteLater();
		m_generalPalette = nullptr;
	} else if (m_superGrouper && wanted.compare("Super Grouper", Qt::CaseInsensitive) == 0) {
		m_groupSelecting = false;
		m_group.clear();
		m_superGrouper->hide();
		m_superGrouper->deleteLater();
		m_superGrouper = nullptr;
		m_groupStatus = nullptr;
		refresh();
	} else if (m_windowManager && (wanted.compare("Window Mgr.", Qt::CaseInsensitive) == 0
			|| wanted.compare("Window Manager", Qt::CaseInsensitive) == 0)) {
		m_windowManager->hide();
		m_windowManager->deleteLater();
		m_windowManager = nullptr;
		m_windowList = nullptr;
	} else if (wanted.compare("Message Watcher", Qt::CaseInsensitive) == 0) {
		if (m_messageWatcher) {
			m_messageWatcher->hide();
			m_messageWatcher->deleteLater();
		}
		m_messageWatcher = nullptr;
		m_messageList = nullptr;
	} else if (wanted.compare("Variable Watcher", Qt::CaseInsensitive) == 0) {
		if (m_variableWatcher) {
			m_variableWatcher->hide();
			m_variableWatcher->deleteLater();
		}
		m_variableWatcher = nullptr;
		m_variableList = nullptr;
	} else if (wanted.compare("Patterns", Qt::CaseInsensitive) == 0) {
		if (m_patternsPalette) {
			m_patternsPalette->hide();
			m_patternsPalette->deleteLater();
		}
		m_patternsPalette = nullptr;
	} else if (findCustomPalette(name)) {
		closeCustomPalette(lowerAscii(trimmedAscii(name)));
	} else if (m_addColorPalette && wanted.compare("AddColor", Qt::CaseInsensitive) == 0) {
		m_addColorPalette->hide();
		m_addColorPalette->deleteLater();
		m_addColorPalette = nullptr;
		m_addColorHint = nullptr;
		m_addColorStatus = nullptr;
		m_addColorActive = false;
		m_addColorTarget = ObjectRef();
		m_addColorObject = {};
	} else if (m_xcmd && m_xcmd->running()) {
		std::string helperError;
		m_xcmd->closeWindow(name, helperError);
		refreshXcmdSurface();
		refresh();
	}
}

bool ZacCardWindow::askFile(const std::string &prompt, const std::string &initial,
		std::string &path) {
	QString start = toQString(initial);
	if (start.isEmpty()) start = shortStackName();
	const QString selected = QFileDialog::getSaveFileName(this,
		prompt.empty() ? QString("Save stack") : toQString(prompt),
		QFileInfo(m_path).absolutePath() + "/" + start,
		"HyperCard stacks (*.stack);;All files (*)");
	if (selected.isEmpty()) return false;
	path = fromQString(QString(selected).replace('/', ':'));
	return true;
}

bool ZacCardWindow::createStackFromBackground(const std::string &path, int backgroundId) {
	QString native = toQString(path);
	native.replace(':', '/');
	if (native.isEmpty()) return false;
	const Background *source = backgroundId ? m_stack->background(backgroundId) : &background();
	if (!source) return false;
	Stack copy = *m_stack;
	copy.script.clear();
	const Background bg = *source;
	copy.backgrounds.clear();
	copy.backgrounds.push_back(bg);
	/* One blank card of the template's background: its layout and picture,
	 * with empty fields rather than the sample data. */
	Card fresh;
	fresh.id = 1;
	fresh.backgroundId = bg.id;
	fresh.bitmapId = 0;
	copy.cards.clear();
	copy.cards.push_back(fresh);
	/* The stack's own script (palette, template menu) does not belong in
	 * the new stack. */
	copy.backgrounds[0].cardCount = 1;
	std::string error;
	const Bytes data = writeStack(copy, error);
	if (data.empty()) return false;
	QSaveFile file(native);
	if (!file.open(QIODevice::WriteOnly)
			|| file.write(reinterpret_cast<const char *>(data.data()), qint64(data.size()))
				!= qint64(data.size())
			|| !file.commit()) {
		return false;
	}
	closeWindow("StackTemplatePal");
	ZacCardWindow *opened = ZacCardWindow::open(native);
	return opened != nullptr;
}

void ZacCardWindow::chooseTool(const std::string &name) {
	if (m_view) m_view->commitPaintText();
	const std::string t = lowerAscii(name);
	auto has = [&t](const char *word) { return t.find(word) != std::string::npos; };
	if (has("browse")) setTool(Tool::Browse);
	else if (has("button")) setTool(Tool::Button);
	else if (has("field")) setTool(Tool::Field);
	else if (has("select")) setTool(Tool::Select);
	else if (has("lasso")) setTool(Tool::Lasso);
	else if (has("pencil")) setTool(Tool::Pencil);
	else if (has("brush")) setTool(Tool::Brush);
	else if (has("eraser")) setTool(Tool::Eraser);
	else if (has("line")) setTool(Tool::Line);
	else if (has("spray")) setTool(Tool::Spray);
	else if (has("round rect") || has("rounded")) setTool(Tool::RoundRect);
	else if (has("rect")) setTool(Tool::Rectangle);
	else if (has("bucket") || has("fill")) setTool(Tool::Bucket);
	else if (has("oval")) setTool(Tool::Oval);
	else if (has("curve")) setTool(Tool::Curve);
	else if (has("regular polygon")) setTool(Tool::RegularPolygon);
	else if (has("polygon")) setTool(Tool::Polygon);
	else if (has("text")) setTool(Tool::Text);
	else if (has("browse") || has("hand")) setTool(Tool::Browse);
}

std::string ZacCardWindow::currentToolName() const {
	static const char *names[] = {
		"Browse", "Button", "Field", "Select", "Lasso", "Pencil", "Brush", "Eraser",
		"Line", "Spray", "Rectangle", "Round Rectangle", "Bucket", "Oval", "Curve",
		"Text", "Regular Polygon", "Polygon",
	};
	const int index = int(tool());
	if (index < 0 || index >= int(sizeof(names) / sizeof(names[0]))) return "Browse Tool";
	return std::string(names[index]) + " Tool";
}

void ZacCardWindow::showHome() {
	/* HyperCard's Home stack, when it is there: Go > Home and "go home"
	 * should land on Apple's Home cards, not on ZacCard's own dialog. */
	if (shortStackName().compare("Home", Qt::CaseInsensitive) == 0) {
		goToCard(0);
		return;
	}
	for (ZacCardWindow *w : s_windows) {
		if (w->shortStackName().compare("Home", Qt::CaseInsensitive) == 0) {
			w->show();
			w->raise();
			w->activateWindow();
			s_active = w;
			w->goToCard(0);
			return;
		}
	}
	if (openStack("Home")) {
		for (ZacCardWindow *w : s_windows) {
			if (w->shortStackName().compare("Home", Qt::CaseInsensitive) == 0) {
				w->show();
				w->raise();
				w->activateWindow();
				s_active = w;
				w->goToCard(0);
				return;
			}
		}
	}
	QDialog dialog(this);
	dialog.setWindowTitle("Home");
	auto *layout = new QVBoxLayout(&dialog);
	auto *welcome = new QLabel("ZacCard\n\nOpen a stack, make a new one, or read a short help card.", &dialog);
	welcome->setAlignment(Qt::AlignCenter);
	layout->addWidget(welcome);
	auto *newButton = new QPushButton("New Stack…", &dialog);
	auto *openButton = new QPushButton("Open Stack…", &dialog);
	auto *helpButton = new QPushButton("ZacCard Help", &dialog);
	auto *closeButton = new QPushButton("Close", &dialog);
	layout->addWidget(newButton);
	layout->addWidget(openButton);
	layout->addWidget(helpButton);
	layout->addWidget(closeButton);
	QObject::connect(newButton, &QPushButton::clicked, &dialog, [this, &dialog] {
		dialog.accept();
		newStackDialog(this);
	});
	QObject::connect(openButton, &QPushButton::clicked, &dialog, [this, &dialog] {
		dialog.accept();
		openDialog(this);
	});
	QObject::connect(helpButton, &QPushButton::clicked, &dialog, [this] { showHelp(); });
	QObject::connect(closeButton, &QPushButton::clicked, &dialog, &QDialog::accept);
	dialog.exec();
}

void ZacCardWindow::closeStack() {
	close();
}

/* A colon path from "long name of this stack" can be rooted at the filesystem
 * root ("/home/me/Desktop/Book" is ":home:me:Desktop:Book"), while the XCMD
 * sandbox's volume root can be a mount like /home/me.  Try both: otherwise a
 * book under the home mount cannot find sibling stacks such as The Library. */
static QStringList colonPathRoots(const QString &stackPath) {
	QStringList roots;
	const QString volume = toQString(xcmdVolumeRoot(stackPath));
	if (!volume.isEmpty()) roots << volume;
	const QString root = QDir::rootPath();
	if (!roots.contains(root)) roots << root;
	return roots;
}

QString ZacCardWindow::resolveMacFile(const QString &name) const {
	const QString wanted = name.trimmed();
	if (wanted.isEmpty()) return {};
	if (QFileInfo(wanted).isFile()) return wanted;
	if (wanted.contains(':')) {
		const QStringList parts = wanted.split(':', Qt::SkipEmptyParts);
		for (const QString &rootPath : colonPathRoots(m_path)) {
			for (int start = 0; start < std::min(2, int(parts.size())); start++) {
				QString current = rootPath;
				bool ok = true;
				for (int i = start; i < parts.size() && ok; i++) {
					QDir dir(current);
					if (!dir.exists()) { ok = false; break; }
					const bool last = i + 1 == parts.size();
					QString found;
					for (const QFileInfo &entry : dir.entryInfoList(
							QDir::AllEntries | QDir::NoDotAndDotDot, QDir::Name)) {
						const QString fileName = entry.fileName();
						if (fileName.startsWith('.')) continue;
						const bool match = last
							? (fileName.compare(parts[i], Qt::CaseInsensitive) == 0
								|| entry.completeBaseName().compare(parts[i], Qt::CaseInsensitive) == 0)
							: fileName.compare(parts[i], Qt::CaseInsensitive) == 0;
						if (match) { found = entry.absoluteFilePath(); break; }
					}
					if (found.isEmpty()) ok = false;
					else current = found;
				}
				if (ok && QFileInfo(current).isFile()) return current;
			}
		}
	}
	QString best;
	int bestDepth = 1 << 30;
	for (const QString &dirPath : stackSearchDirs(m_path)) {
		const QDir root(dirPath);
		if (!root.exists()) continue;
		const QFileInfo direct(root.absoluteFilePath(wanted));
		if (direct.isFile()) return direct.absoluteFilePath();
		QDirIterator it(dirPath, QDir::Files | QDir::Readable, QDirIterator::Subdirectories);
		while (it.hasNext()) {
			const QString path = it.next();
			const QString relative = root.relativeFilePath(path);
			const QStringList parts = relative.split('/');
			if (parts.size() > 5) continue;
			bool skip = false;
			for (const QString &part : parts) {
				if (part == ".rsrc" || part == ".finf" || part == "__MACOSX") skip = true;
			}
			if (skip) continue;
			const QFileInfo info(path);
			if (info.fileName().compare(wanted, Qt::CaseInsensitive) != 0
					&& info.completeBaseName().compare(wanted, Qt::CaseInsensitive) != 0) continue;
			const int depth = int(parts.size());
			if (depth < bestDepth) { best = path; bestDepth = depth; }
		}
	}
	return best;
}

QString ZacCardWindow::findStackFile(const QString &name) const {
	const QString wanted = name.trimmed();
	if (wanted.isEmpty()) return {};
	if (QFileInfo(wanted).isFile()) return wanted;
	/* HyperCard paths are colon-separated and may begin with a volume
	 * name ("Pyramids:Egypt data:Egypt:Wonder").  Map them
	 * case-insensitively into the mounted volume before name search. */
	if (wanted.contains(':')) {
		const QStringList parts = wanted.split(':', Qt::SkipEmptyParts);
		for (const QString &rootPath : colonPathRoots(m_path)) {
			for (int start = 0; start < std::min(2, int(parts.size())); start++) {
				QString current = rootPath;
				bool ok = true;
				for (int i = start; i < parts.size() && ok; i++) {
					QDir dir(current);
					if (!dir.exists()) { ok = false; break; }
					const bool last = i + 1 == parts.size();
					QString found;
					for (const QFileInfo &entry : dir.entryInfoList(QDir::AllEntries | QDir::NoDotAndDotDot,
							QDir::Name)) {
						const QString fileName = entry.fileName();
						if (fileName.startsWith('.')) continue;
						const bool match = last
							? (fileName.compare(parts[i], Qt::CaseInsensitive) == 0
								|| entry.completeBaseName().compare(parts[i], Qt::CaseInsensitive) == 0)
							: fileName.compare(parts[i], Qt::CaseInsensitive) == 0;
						if (match) { found = entry.absoluteFilePath(); break; }
					}
					if (found.isEmpty()) ok = false;
					else current = found;
				}
				if (ok && QFileInfo(current).isFile()) return current;
			}
		}
	}
	/* Home's stacks live in folders such as "HyperCard Stacks" and
	 * "More Stacks"; HyperCard searched the paths, so look below each
	 * search folder too.  Shallow matches win. */
	QString best;
	int bestDepth = 1 << 30;
	for (const QString &dirPath : stackSearchDirs(m_path)) {
		const QDir root(dirPath);
		if (!root.exists()) continue;
		QDirIterator it(dirPath, QDir::Files | QDir::Readable, QDirIterator::Subdirectories);
		while (it.hasNext()) {
			const QString path = it.next();
			const QString relative = root.relativeFilePath(path);
			const QStringList parts = relative.split('/');
			if (parts.size() > 5) continue;
			bool skip = false;
			for (const QString &part : parts) {
				if (part == ".rsrc" || part == ".finf" || part == "__MACOSX") skip = true;
			}
			if (skip) continue;
			const QFileInfo entryInfo(path);
			const QString suffix = entryInfo.suffix().toLower();
			/* Skip .rsrc and other sidecars: "Home.rsrc" is not Home. */
			if (!suffix.isEmpty() && suffix != "stack" && suffix != "stak") continue;
			if (entryInfo.fileName().compare(wanted, Qt::CaseInsensitive) != 0
					&& entryInfo.completeBaseName().compare(wanted, Qt::CaseInsensitive) != 0) {
				continue;
			}
			const int depth = int(parts.size());
			if (depth < bestDepth) {
				best = path;
				bestDepth = depth;
			}
		}
	}
	return best;
}

bool ZacCardWindow::openStack(const std::string &name) {
	const QString wanted = toQString(name).trimmed();
	if (wanted.isEmpty()) return false;
	/* A stack name that is already open comes forward instead of opening a
	 * second copy: Home's scripts go to stacks by name. */
	if (shortStackName().compare(wanted, Qt::CaseInsensitive) == 0 ||
			stackName().compare(wanted, Qt::CaseInsensitive) == 0) {
		return true;
	}
	/* Going to another stack sends the current stack's close messages, with
	 * `the destination` naming the stack being entered. */
	const auto leaveFor = [&](const QString &destination) {
		if (m_engine.messagesLocked()) return;
		if (m_view) m_view->commitFieldEdit();
		const std::string previous = m_destination;
		m_destination = macPath(destination);
		sendMessage(thisCard(), "closeCard", {}, true);
		sendMessage(parent(thisCard()), "closeBackground", {}, true);
		sendMessage(ObjectRef{ ObjectRef::Kind::Stack }, "closeStack", {}, true);
		sendMessage(ObjectRef{ ObjectRef::Kind::Stack }, "suspendStack", {}, true);
		m_destination = previous;
	};
	for (ZacCardWindow *w : s_windows) {
		if (w == this) continue;
		if (w->shortStackName().compare(wanted, Qt::CaseInsensitive) == 0 ||
				w->stackName().compare(wanted, Qt::CaseInsensitive) == 0) {
			leaveFor(w->m_path);
			w->show();
			w->raise();
			w->activateWindow();
			s_active = w;
			return true;
		}
	}
	const QString path = findStackFile(wanted);
	if (path.isEmpty()) return false;
	leaveFor(path);
	return open(path) != nullptr;
}

void ZacCardWindow::showHelp() {
	/* Apple's Help stack, when it is next to the stack being browsed. */
	for (ZacCardWindow *w : s_windows) {
		if (w->shortStackName().compare("HyperCard Help", Qt::CaseInsensitive) == 0 ||
				w->shortStackName().compare("Help", Qt::CaseInsensitive) == 0) {
			w->raise();
			w->activateWindow();
			s_active = w;
			return;
		}
	}
	if (openStack("HyperCard Help") || openStack("Help")) {
		return;
	}
	Alert::ask("ZacCard opens, edits and saves HyperCard stacks.\n\n"
		"Browse: click buttons and edit unlocked fields.\n"
		"Button/Field tools: drag out a part, double-click it for Info.\n"
		"Paint tools: draw on the card, or turn on Edit > Background.\n"
		"File: New Stack, Open, Save, Print.\n"
		"Edit: Undo, Cut/Copy/Paste, New/Delete Card, Text Style.\n"
		"Go > Home opens the Home stack when it is nearby; Go > Message opens the Message Box.\n\n"
		"Dedicated to Bill Atkinson (1951–2025), creator of HyperCard.",
		"OK", QString());
}

bool ZacCardWindow::goTo(const ObjectRef &target) {
	const auto comeForward = [this] {
		/* A script that visited a start-using library comes back through
		 * "pop card"; the auto-opened library belongs hidden behind it. */
		if (s_active && s_active != this && s_active->m_autoLibrary) s_active->hide();
		if (!isVisible()) show();
		raise();
		activateWindow();
		s_active = this;
	};
	if (target.stackWindow && target.stackWindow != m_windowId) {
		ZacCardWindow *other = nullptr;
		for (ZacCardWindow *w : s_windows) {
			if (w->m_windowId == target.stackWindow) other = w;
		}
		if (!other) {
			m_visualEffects.clear();
			return false;
		}
		if (!m_visualEffects.empty()) {
			other->m_visualEffects = m_visualEffects;
			m_visualEffects.clear();
		}
		int index = -1;
		if (target.kind == ObjectRef::Kind::Card) {
			index = other->m_stack->cardIndexById(target.layerId);
			if (index < 0) return false;
		}
		/* Going to another stack leaves the current card, so HyperCard sends
		 * its close messages before switching windows.  `the destination`
		 * names the stack being entered for those handlers. */
		if (!m_engine.messagesLocked()) {
			if (m_view) m_view->commitFieldEdit();
			const std::string previous = m_destination;
			m_destination = macPath(other->m_path);
			sendMessage(thisCard(), "closeCard", {}, true);
			sendMessage(parent(thisCard()), "closeBackground", {}, true);
			sendMessage(ObjectRef{ ObjectRef::Kind::Stack }, "closeStack", {}, true);
			sendMessage(ObjectRef{ ObjectRef::Kind::Stack }, "suspendStack", {}, true);
			m_destination = previous;
		}
		ObjectRef local = target;
		local.stackWindow = 0;
		other->show();
		other->raise();
		other->activateWindow();
		s_active = other;
		if (index >= 0 && index == other->m_current) {
			/* "go to card X of stack Other" when Other already displays X
			 * still reopens it: Pyramids returns to Main Menu after a movie,
			 * then selects Maps, whose target General Button card is still
			 * the current card of the hidden Home window. */
			if (other->m_view) other->m_view->commitFieldEdit();
			other->m_state.pressedPart = 0;
			other->m_state.selectedPart = 0;
			other->m_state.fieldScroll.clear();
			other->m_state.externalOverlay = QImage();
			other->m_visualEffects.clear();
			other->refresh();
			if (!other->m_engine.messagesLocked()) {
				other->sendMessage(other->parent(other->thisCard()), "openBackground", {}, true);
				other->sendMessage(other->thisCard(), "openCard", {}, true);
			}
			other->updateMenus();
			return true;
		}
		if (index >= 0) {
			/* The background window's old card was already closed when that
			 * window stopped being active; opening another card there must not
			 * re-send closeCard (Pyramids' Home card caches `whichOne` for the
			 * next Slideshow/Video card). */
			other->goToCard(index, false, false);
			other->updateMenus();
			return true;
		}
		return other->goTo(local);
	}
	/* Same-window "go card" / "pop card" still brings this stack back to
	 * the front after a script visited another stack (Expanded Books pushes
	 * the book card, goes stack "the library", then pops back). */
	if (target.kind == ObjectRef::Kind::Background) {
		/* the first card of that background, after this one */
		const int n = int(m_stack->cards.size());
		for (int k = 1; k <= n; k++) {
			const int i = (m_current + k) % n;
			if (m_stack->cards[size_t(i)].backgroundId == target.layerId) {
				comeForward();
				goToCard(i);
				return true;
			}
		}
		return false;
	}
	const int i = m_stack->cardIndexById(target.layerId);
	if (i < 0) return false;
	comeForward();
	goToCard(i);
	return true;
}

bool ZacCardWindow::goBack() {
	while (!m_history.empty()) {
		const int id = m_history.back();
		m_history.pop_back();
		const int i = m_stack->cardIndexById(id);
		if (i >= 0 && i != m_current) {
			m_forward.push_back(card().id);
			if (m_forward.size() > 100) m_forward.erase(m_forward.begin());
			goToCard(i, false);
			updateMenus();
			return true;
		}
	}
	updateMenus();
	return false;
}

bool ZacCardWindow::goForth() {
	while (!m_forward.empty()) {
		const int id = m_forward.back();
		m_forward.pop_back();
		const int i = m_stack->cardIndexById(id);
		if (i >= 0 && i != m_current) {
			m_history.push_back(card().id);
			if (m_history.size() > 100) m_history.erase(m_history.begin());
			goToCard(i, false);
			updateMenus();
			return true;
		}
	}
	updateMenus();
	return false;
}

int ZacCardWindow::count(ObjectSpec::Type type, ObjectSpec::Layer layer) {
	switch (type) {
	case ObjectSpec::Type::Card:
		if (layer == ObjectSpec::Layer::Background) {
			return int(std::count_if(m_stack->cards.begin(), m_stack->cards.end(),
				[this](const Card &c) { return c.backgroundId == card().backgroundId; }));
		}
		return int(m_stack->cards.size());
	case ObjectSpec::Type::Background:
		return int(m_stack->backgrounds.size());
	case ObjectSpec::Type::Button:
	case ObjectSpec::Type::Field: {
		const bool button = type == ObjectSpec::Type::Button;
		const bool bg = layer == ObjectSpec::Layer::Unspecified ? !button : layer == ObjectSpec::Layer::Background;
		const Layer &l = bg ? static_cast<const Layer &>(background()) : static_cast<const Layer &>(card());
		return int(std::count_if(l.parts.begin(), l.parts.end(), [button](const Part &p) { return p.isButton == button; }));
	}
	default:
		return 0;
	}
}

int ZacCardWindow::countCardsInBackground(const ObjectRef &background) {
	if (!background.valid() || background.kind != ObjectRef::Kind::Background) return 0;
	if (background.stackWindow != 0 && background.stackWindow != m_windowId) {
		for (ZacCardWindow *w : s_windows) {
			if (w->m_windowId != background.stackWindow) continue;
			ObjectRef local = background;
			local.stackWindow = 0;
			return w->countCardsInBackground(local);
		}
		return 0;
	}
	const int id = background.layerId;
	return int(std::count_if(m_stack->cards.begin(), m_stack->cards.end(),
		[id](const Card &c) { return c.backgroundId == id; }));
}

std::string ZacCardWindow::answer(const std::string &prompt, const std::vector<std::string> &buttons) {
	/* HyperCard put the last button on the right, as the default. */
	const QString message = toQString(prompt);
	if (buttons.size() <= 1) {
		Alert::ask(message, toQString(buttons.empty() ? "OK" : buttons[0]), QString());
		return buttons.empty() ? "OK" : buttons[0];
	}
	if (buttons.size() == 2) {
		return Alert::ask(message, toQString(buttons[1]), toQString(buttons[0])) ? buttons[1] : buttons[0];
	}
	switch (Alert::choose(message, toQString(buttons[2]), toQString(buttons[1]), toQString(buttons[0]))) {
	case Alert::Ok: return buttons[2];
	case Alert::Other: return buttons[0];
	default: return buttons[1];
	}
}

bool ZacCardWindow::ask(const std::string &prompt, const std::string &initial, std::string &reply) {
	bool ok = false;
	const QString text = QInputDialog::getText(this, QString(), toQString(prompt), QLineEdit::Normal,
		toQString(initial), &ok);
	reply = fromQString(text);
	return ok;
}

void ZacCardWindow::beep() {
	QApplication::beep();
}

std::string ZacCardWindow::messageBox() {
	return fromQString(MessageBox::instance()->text());
}

void ZacCardWindow::setMessageBox(const std::string &t) {
	MessageBox::instance()->setText(toQString(t));
}

void ZacCardWindow::showMessageBox(bool show) {
	MessageBox *box = MessageBox::instance();
	if (show != box->isVisible()) box->toggle();
}

bool ZacCardWindow::messageBoxVisible() {
	return MessageBox::instance()->isVisible();
}

void ZacCardWindow::wait(int ticks) {
	/* processEvents, not a blocking sleep: the window keeps drawing */
	refresh();
	QElapsedTimer timer;
	timer.start();
	while (timer.elapsed() < qint64(ticks) * 1000 / 60) {
		QApplication::processEvents(QEventLoop::AllEvents, 10);
	}
}

/* ---- events ---- */

void ZacCardWindow::closeEvent(QCloseEvent *event) {
	if (m_modified) {
		m_autoSave.stop();
		if (m_path.isEmpty()) {
			/* A new stack has no file yet; HyperCard asked where to put it. */
			const Alert::Choice choice = Alert::choose(
				QString("Save “%1” before closing?").arg(stackName()),
				"Save", "Cancel", "Don’t Save");
			if (choice == Alert::Cancel) {
				event->ignore();
				return;
			}
			if (choice == Alert::Ok && !save()) {
				event->ignore();
				return;
			}
		} else if (!m_stack->cantModify && QFileInfo(m_path).isWritable()) {
			/* Existing writable stacks save themselves; no prompt.  A
			 * read-only CD or locked file keeps scripted changes in
			 * memory only, so closing it must not try to write and fail. */
			if (!save()) {
				event->ignore();
				return;
			}
		}
	}
	m_closing = true;
	if (!m_engine.messagesLocked()) {
		sendMessage(thisCard(), "closeCard", {}, true);
		sendMessage(thisCard(), "closeBackground", {}, true);
		sendMessage(ObjectRef{ ObjectRef::Kind::Stack }, "closeStack", {}, true);
	}
	closeAllPictureWindows();
	event->accept();
	if (s_windows.size() == 1) {
		MessageBox::instance()->hide();
		ToolsPalette::instance()->hide();
	}
}

void ZacCardWindow::changeEvent(QEvent *event) {
	if (event->type() == QEvent::ActivationChange && isActiveWindow()) {
		s_active = this;
	}
	QMainWindow::changeEvent(event);
}

/* ---- Info ---- */

void ZacCardWindow::showPartInfo(bool background, Layer &layer, Card &context, int partId) {
	const Part *p = layer.part(partId);
	if (!p) return;
	Part edited = *p;
	QString text;
	if (const PartContent *content = partText(*m_stack, context, *p, background)) {
		text = toQString(content->text);
	}
	std::vector<std::pair<int, std::string>> icons;
	for (const Resource &resource : m_stack->resources.all()) {
		if (resource.type == fourCC("ICON")) {
			icons.push_back({ resource.id, resource.name.empty()
				? "ID " + std::to_string(resource.id) : resource.name });
		}
	}
	if (!editPartDialog(this, toQString(p->name) + " Info", edited, text,
			[this](const QString &source) { return m_engine.check(source.toStdString()); },
			m_stack->fonts, icons)) {
		return;
	}
	beginUndo("Part Info");
	Part *part = const_cast<Part *>(p);
	*part = edited;
	if (!edited.isButton) {
		setPartText(*m_stack, context, *part, background, fromQString(text));
	}
	touch();
	refresh();
}

void ZacCardWindow::showInfo(bool background, int partId) {
	if (background) {
		showPartInfo(true, const_cast<Layer &>(static_cast<const Layer &>(this->background())),
			card(), partId);
	} else {
		showPartInfo(false, static_cast<Layer &>(card()), card(), partId);
	}
}

void ZacCardWindow::showCardInfo() {
	showCardInfoFor(m_current);
}

void ZacCardWindow::showCardInfoFor(int index) {
	if (index < 0 || index >= int(m_stack->cards.size())) return;
	Card &c = m_stack->cards[size_t(index)];
	int buttons = 0, fields = 0;
	for (const Part &p : c.parts) (p.isButton ? buttons : fields)++;
	QString facts = QString("Card %1 out of %2, ID %3\n%4 card fields, %5 card buttons\n%6")
		.arg(index + 1).arg(m_stack->cards.size()).arg(c.id).arg(fields).arg(buttons)
		.arg(QString(c.marked ? "Marked  " : "") + (c.dontSearch ? "Don't Search  " : "")
			+ (c.cantDelete ? "Can't Delete" : ""));
	QString name = toQString(c.name), script = toQString(c.script);
	if (editInfoDialog(this, "Card Info", facts, name, script, true,
			[this](const QString &source) { return m_engine.check(source.toStdString()); })) {
		beginUndo("Card Info");
		c.name = fromQString(name);
		c.script = fromQString(script);
		touch();
	}
}

void ZacCardWindow::showBackgroundInfo() {
	const Background *bg = m_stack->background(card().backgroundId);
	if (bg) showBackgroundInfoFor(bg->id);
}

void ZacCardWindow::showBackgroundInfoFor(int backgroundId) {
	Background *found = m_stack->background(backgroundId);
	if (!found) return;
	Background &bg = *found;
	int buttons = 0, fields = 0;
	for (const Part &p : bg.parts) (p.isButton ? buttons : fields)++;
	int shared = 0;
	for (const Card &c : m_stack->cards) if (c.backgroundId == bg.id) shared++;
	std::string number;
	property(ObjectRef{ ObjectRef::Kind::Background, false, bg.id, 0 }, "number", number);
	QString facts = QString("Background %1 out of %2, ID %3\nShared by %4 cards\n%5 background fields, %6 background buttons")
		.arg(QString::fromStdString(number)).arg(m_stack->backgrounds.size()).arg(bg.id)
		.arg(shared).arg(fields).arg(buttons);
	QString name = toQString(bg.name), script = toQString(bg.script);
	if (editInfoDialog(this, "Background Info", facts, name, script, true,
			[this](const QString &source) { return m_engine.check(source.toStdString()); })) {
		beginUndo("Background Info");
		bg.name = fromQString(name);
		bg.script = fromQString(script);
		touch();
	}
}

void ZacCardWindow::editScript(const ObjectRef &object) {
	if (object.stackWindow != 0 && object.stackWindow != m_windowId) {
		for (ZacCardWindow *w : s_windows) {
			if (w->m_windowId != object.stackWindow) continue;
			ObjectRef local = object;
			local.stackWindow = 0;
			w->show();
			w->raise();
			w->activateWindow();
			s_active = w;
			w->editScript(local);
			return;
		}
		return;
	}
	switch (object.kind) {
	case ObjectRef::Kind::Button:
	case ObjectRef::Kind::Field: {
		Layer *layer = nullptr;
		if (object.backgroundPart) {
			layer = m_stack->background(object.layerId);
		} else {
			const int i = m_stack->cardIndexById(object.layerId);
			if (i >= 0) layer = &m_stack->cards[size_t(i)];
		}
		if (!layer) return;
		Card &context = object.backgroundPart ? cardForRef(object)
			: m_stack->cards[size_t(m_stack->cardIndexById(object.layerId))];
		showPartInfo(object.backgroundPart, *layer, context, object.partId);
		break;
	}
	case ObjectRef::Kind::Card: {
		const int i = m_stack->cardIndexById(object.layerId);
		if (i >= 0) showCardInfoFor(i);
		break;
	}
	case ObjectRef::Kind::Background:
		showBackgroundInfoFor(object.layerId);
		break;
	case ObjectRef::Kind::Stack:
		showStackInfo();
		break;
	default:
		break;
	}
}

void ZacCardWindow::showStackInfo() {
	Stack &s = *m_stack;
	auto version = [](uint32_t v) {
		const std::string str = versionString(v);
		return str.empty() ? QString("unknown") : "HyperCard " + QString::fromStdString(str);
	};
	QString protection;
	if (s.cantModify) protection += "Can't Modify  ";
	if (s.cantDelete) protection += "Can't Delete  ";
	if (s.cantAbort) protection += "Can't Abort  ";
	if (s.cantPeek) protection += "Can't Peek  ";
	if (s.hasPassword) protection += "Password  ";
	if (s.privateAccess) protection += "Private Access  ";
	const int icons = s.resources.count(fourCC("ICON"));
	QString facts = QString("%1\n%2\nHyperCard %3 stack (format %4), from its %5\nCreated by %6; last changed by %7\n"
		"%8 cards, %9 backgrounds; %10 × %11\nResources: %12\nProtection: %13")
		.arg(stackName(), QFileInfo(m_path).absolutePath(),
			s.isV2() ? "2.x" : "1.x").arg(s.formatVersion)
		.arg(QString::fromStdString(m_info.container), version(s.createdVersion),
			version(s.modifiedVersion)).arg(s.cards.size()).arg(s.backgrounds.size())
		.arg(s.width).arg(s.height)
		.arg(s.resources.all().empty() ? QString("none found")
			: QString("%1 resources, %2 icons (from %3)").arg(s.resources.all().size()).arg(icons)
				.arg(QString::fromStdString(m_info.resourceForkSource)))
		.arg(protection.isEmpty() ? QString("none") : protection.trimmed());
	QStringList notes;
	for (const std::string &w : s.warnings) notes << QString::fromStdString(w);
	for (const std::string &e : m_renderer.pictureErrors()) notes << QString::fromStdString(e);
	if (!m_renderer.missingIcons().empty()) {
		QStringList ids;
		for (int id : m_renderer.missingIcons()) ids << QString::number(id);
		notes << QString("Icons not in this stack's resources (HyperCard's own icons aren't available): %1")
			.arg(ids.join(", "));
	}
	if (!notes.isEmpty()) {
		facts += "\n\n" + notes.join("\n");
	}
	QString name;
	QString script = toQString(s.script);
	if (editInfoDialog(this, "Stack Info", facts, name, script, false,
			[this](const QString &source) { return m_engine.check(source.toStdString()); })) {
		beginUndo("Stack Info");
		s.script = fromQString(script);
		touch();
	}
}
