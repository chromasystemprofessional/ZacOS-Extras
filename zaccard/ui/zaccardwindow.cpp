#include "zaccardwindow.h"

#include "alert.h"
#include "cardview.h"
#include "palettes.h"

#include <QApplication>
#include <QCloseEvent>
#include <QElapsedTimer>
#include <QFileDialog>
#include <QFileInfo>
#include <QInputDialog>
#include <QLayout>
#include <QMenuBar>
#include <random>

using namespace zaccard;
using namespace zaccard::hypertalk;

namespace {

std::vector<ZacCardWindow *> s_windows;
QPointer<ZacCardWindow> s_active;
Tool s_tool = Tool::Browse;

std::string lowerAscii(std::string s) {
	for (char &c : s) c = char(std::tolower(uint8_t(c)));
	return s;
}

std::string quote(const std::string &s) {
	return "\"" + s + "\"";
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

const char *const kAlign[] = { "left", "center", "right" };

std::string styleString(uint8_t bits) {
	static const char *names[] = { "bold", "italic", "underline", "outline", "shadow", "condense", "extend", "group" };
	std::string s;
	for (int i = 0; i < 8; i++) {
		if (bits & (1 << i)) s += (s.empty() ? "" : ",") + std::string(names[i]);
	}
	return s.empty() ? "plain" : s;
}

} // namespace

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
		w->m_state.selectedPart = 0;
		w->refresh();
	}
	ToolsPalette::instance()->update();
}

ZacCardWindow *ZacCardWindow::open(const QString &path) {
	/* Already open: bring it forward, as HyperCard did. */
	const QString canonical = QFileInfo(path).canonicalFilePath();
	for (ZacCardWindow *w : s_windows) {
		if (QFileInfo(w->m_path).canonicalFilePath() == canonical) {
			w->raise();
			w->activateWindow();
			return w;
		}
	}
	MacFile info;
	std::string error;
	std::unique_ptr<Stack> stack = openStackFile(QFile::encodeName(path).toStdString(), info, error);
	if (!stack) {
		Alert::ask(QString("The stack “%1” couldn't be opened. %2")
			.arg(QFileInfo(path).fileName(), QString::fromStdString(error)), "OK", QString());
		return nullptr;
	}
	auto *w = new ZacCardWindow(path, std::move(stack), info);
	w->show();
	/* HyperCard's opening messages, in order. */
	if (!w->m_engine.messagesLocked()) {
		w->sendMessage(ObjectRef{ ObjectRef::Kind::Stack }, "openStack", {}, true);
		w->sendMessage(w->thisCard(), "openBackground", {}, true);
		w->sendMessage(w->thisCard(), "openCard", {}, true);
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
	m_info.resourceFork.clear();
	setAttribute(Qt::WA_DeleteOnClose);
	setWindowTitle(stackName());
	m_view = new CardView(this);
	setCentralWidget(m_view);
	buildMenus();
	updateMenus();
	/* HyperCard's card window is exactly the card: no resizing, no zooming past it */
	layout()->setSizeConstraint(QLayout::SetFixedSize);
	m_view->setFocus();
	s_windows.push_back(this);
	s_active = this;
}

ZacCardWindow::~ZacCardWindow() {
	s_windows.erase(std::remove(s_windows.begin(), s_windows.end(), this), s_windows.end());
}

QString ZacCardWindow::stackName() const {
	return QFileInfo(m_path).fileName();
}

void ZacCardWindow::buildMenus() {
	QMenu *file = menuBar()->addMenu("File");
	auto disabled = [](QMenu *menu, const QString &title, const QKeySequence &key = {}) {
		QAction *a = menu->addAction(title);
		a->setShortcut(key);
		a->setEnabled(false);
		return a;
	};
	disabled(file, "New Stack…");
	file->addAction("Open Stack…", QKeySequence("Ctrl+O"), this, [this] { openDialog(this); });
	file->addAction("Close Stack", QKeySequence("Ctrl+W"), this, [this] { close(); });
	disabled(file, "Save a Copy…");
	file->addSeparator();
	disabled(file, "Compact Stack");
	disabled(file, "Protect Stack…");
	disabled(file, "Delete Stack…");
	file->addSeparator();
	QAction *scripts = file->addAction("Run Stack Scripts");
	scripts->setCheckable(true);
	scripts->setChecked(scriptsEnabled);
	connect(scripts, &QAction::toggled, this, [](bool on) { scriptsEnabled = on; });
	file->addSeparator();
	disabled(file, "Page Setup…");
	disabled(file, "Print Card", QKeySequence("Ctrl+P"));
	disabled(file, "Print Stack…");
	disabled(file, "Print Report…");
	file->addSeparator();
	file->addAction("Quit ZacCard", QKeySequence("Ctrl+Q"), qApp, [] {
		for (ZacCardWindow *w : std::vector<ZacCardWindow *>(s_windows)) w->close();
		qApp->quit();
	});

	QMenu *edit = menuBar()->addMenu("Edit");
	disabled(edit, "Undo", QKeySequence("Ctrl+Z"));
	edit->addSeparator();
	disabled(edit, "Cut", QKeySequence("Ctrl+X"));
	disabled(edit, "Copy", QKeySequence("Ctrl+C"));
	disabled(edit, "Paste", QKeySequence("Ctrl+V"));
	disabled(edit, "Clear");
	edit->addSeparator();
	disabled(edit, "New Card", QKeySequence("Ctrl+N"));
	disabled(edit, "Delete Card");
	disabled(edit, "Cut Card");
	disabled(edit, "Copy Card");
	edit->addSeparator();
	disabled(edit, "Text Style…", QKeySequence("Ctrl+T"));
	disabled(edit, "Background", QKeySequence("Ctrl+B"));
	disabled(edit, "Icon…");

	QMenu *go = menuBar()->addMenu("Go");
	m_back = go->addAction("Back", QKeySequence("Ctrl+`"), this, [this] { goBack(); });
	disabled(go, "Home", QKeySequence("Ctrl+H"));
	disabled(go, "Help", QKeySequence("Ctrl+?"));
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

	QMenu *tools = menuBar()->addMenu("Tools");
	tools->addAction("Show Tools Palette", this, [] {
		ToolsPalette *p = ToolsPalette::instance();
		p->show();
		p->raise();
	});
	tools->addSeparator();
	static const char *names[3] = { "Browse", "Button", "Field" };
	for (int i = 0; i < 3; i++) {
		QAction *a = tools->addAction(names[i], this, [i] { setTool(Tool(i)); });
		a->setShortcut(QKeySequence(i == 0 ? "Ctrl+Tab" : QString()));
	}
	tools->addSeparator();
	for (const char *paint : { "Select", "Lasso", "Pencil", "Brush", "Eraser", "Line", "Spray",
			"Rectangle", "Round Rectangle", "Bucket", "Oval", "Curve", "Text", "Regular Polygon", "Polygon" }) {
		disabled(tools, paint);
	}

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
	disabled(objects, "Bring Closer");
	disabled(objects, "Send Farther");
	disabled(objects, "New Button");
	disabled(objects, "New Field");
	disabled(objects, "New Background");
}

void ZacCardWindow::updateMenus() {
	const bool many = m_stack->cards.size() > 1;
	m_first->setEnabled(many);
	m_prev->setEnabled(many);
	m_next->setEnabled(many);
	m_last->setEnabled(many);
	m_back->setEnabled(!m_history.empty());
}

void ZacCardWindow::refresh() {
	m_view->refresh();
}

void ZacCardWindow::goToCard(int index, bool remember) {
	if (index < 0 || index >= int(m_stack->cards.size()) || index == m_current) {
		return;
	}
	const bool messages = !m_engine.messagesLocked();
	const int fromBg = card().backgroundId;
	const int toBg = m_stack->cards[size_t(index)].backgroundId;
	if (messages) {
		sendMessage(thisCard(), "closeCard", {}, true);
		if (fromBg != toBg) sendMessage(thisCard(), "closeBackground", {}, true);
	}
	if (remember) {
		m_history.push_back(card().id);
		if (m_history.size() > 100) m_history.erase(m_history.begin());
	}
	m_current = index;
	m_state.pressedPart = 0;
	m_state.selectedPart = 0;
	m_state.fieldScroll.clear();
	refresh();
	if (messages) {
		if (fromBg != toBg) sendMessage(thisCard(), "openBackground", {}, true);
		sendMessage(thisCard(), "openCard", {}, true);
	}
	updateMenus();
}

Result ZacCardWindow::sendMessage(const ObjectRef &target, const std::string &message,
		const std::vector<std::string> &args, bool system) {
	if (!scriptsEnabled) {
		return Result{};
	}
	(void)system;
	Result r = m_engine.send(target, message, args);
	if (!r.ok) {
		reportError(r);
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

void ZacCardWindow::reportError(const Result &r) {
	QString where;
	if (!r.errorObject.empty()) {
		where = QString("\n\nIn %1, line %2.").arg(toQString(r.errorObject)).arg(r.errorLine);
	}
	Alert::ask(toQString(r.error) + where, "OK", QString());
}

ObjectRef ZacCardWindow::partRef(const Part &part, bool background) const {
	ObjectRef r;
	r.kind = part.isButton ? ObjectRef::Kind::Button : ObjectRef::Kind::Field;
	r.backgroundPart = background;
	r.layerId = background ? card().backgroundId : card().id;
	r.partId = part.id;
	return r;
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
	using Type = ObjectSpec::Type;
	switch (spec.type) {
	case Type::Stack:
		if (spec.by == ObjectSpec::By::This
				|| (spec.by == ObjectSpec::By::Name && sameName(spec.value, fromQString(stackName())))) {
			out = ObjectRef{ ObjectRef::Kind::Stack };
			return true;
		}
		return false;
	case Type::Card: {
		const int count = int(m_stack->cards.size());
		int index = -1;
		if (spec.by == ObjectSpec::By::Id || spec.by == ObjectSpec::By::Name) {
			for (int i = 0; i < count; i++) {
				const Card &c = m_stack->cards[size_t(i)];
				if (spec.by == ObjectSpec::By::Id ? std::to_string(c.id) == spec.value : sameName(c.name, spec.value)) {
					index = i;
					break;
				}
			}
			if (index < 0) return false;
		} else if (!pick(count, m_current, index)) {
			return false;
		}
		out = ObjectRef{ ObjectRef::Kind::Card, false, m_stack->cards[size_t(index)].id, 0 };
		return true;
	}
	case Type::Background: {
		const int count = int(m_stack->backgrounds.size());
		int current = 0, index = -1;
		for (int i = 0; i < count; i++) {
			if (m_stack->backgrounds[size_t(i)].id == card().backgroundId) current = i;
		}
		if (spec.by == ObjectSpec::By::Id || spec.by == ObjectSpec::By::Name) {
			for (int i = 0; i < count; i++) {
				const Background &b = m_stack->backgrounds[size_t(i)];
				if (spec.by == ObjectSpec::By::Id ? std::to_string(b.id) == spec.value : sameName(b.name, spec.value)) {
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
		/* HyperTalk's defaults: "button" is a card button, "field" a background field */
		const bool background = spec.layer == ObjectSpec::Layer::Unspecified ? !button
			: spec.layer == ObjectSpec::Layer::Background;
		const Layer &layer = background ? static_cast<const Layer &>(this->background())
			: static_cast<const Layer &>(card());
		std::vector<const Part *> parts;
		for (const Part &p : layer.parts) {
			if (p.isButton == button) parts.push_back(&p);
		}
		const Part *found = nullptr;
		if (spec.by == ObjectSpec::By::Id || spec.by == ObjectSpec::By::Name) {
			for (const Part *p : parts) {
				if (spec.by == ObjectSpec::By::Id ? std::to_string(p->id) == spec.value : sameName(p->name, spec.value)) {
					found = p;
					break;
				}
			}
		} else {
			int index = -1;
			if (pick(int(parts.size()), 0, index)) found = parts[size_t(index)];
		}
		if (!found) return false;
		out = partRef(*found, background);
		return true;
	}
	}
	return false;
}

bool ZacCardWindow::property(const ObjectRef &o, const std::string &rawName, std::string &value) {
	const std::string name = lowerAscii(rawName);
	switch (o.kind) {
	case ObjectRef::Kind::Stack:
		if (name == "name" || name == "abbr name") value = "stack " + quote(fromQString(stackName()));
		else if (name == "short name") value = fromQString(stackName());
		else if (name == "long name") value = "stack " + quote(fromQString(m_path));
		else if (name == "script") value = m_stack->script;
		else if (name == "size") value = std::to_string(m_stack->fileSize);
		else if (name == "freesize") value = std::to_string(m_stack->freeSize);
		else if (name == "cantmodify") value = "true"; /* read-only in ZacCard */
		else if (name == "cantpeek") value = m_stack->cantPeek ? "true" : "false";
		else if (name == "cantabort") value = m_stack->cantAbort ? "true" : "false";
		else if (name == "version") value = versionString(m_stack->createdVersion);
		else if (name == "rect" || name == "rectangle") value = "0,0," + std::to_string(m_stack->width) + "," + std::to_string(m_stack->height);
		else return false;
		return true;
	case ObjectRef::Kind::Card: {
		const int i = m_stack->cardIndexById(o.layerId);
		if (i < 0) return false;
		const Card &c = m_stack->cards[size_t(i)];
		const std::string named = c.name.empty() ? "card id " + std::to_string(c.id) : "card " + quote(c.name);
		if (name == "name" || name == "abbr name") value = named;
		else if (name == "short name") value = c.name.empty() ? "card id " + std::to_string(c.id) : c.name;
		else if (name == "long name") value = named + " of stack " + quote(fromQString(m_path));
		else if (name == "id") value = std::to_string(c.id);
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
		else if (name == "long name") value = named + " of stack " + quote(fromQString(m_path));
		else if (name == "id") value = std::to_string(bg->id);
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
		const std::string kind = std::string(o.backgroundPart ? "bkgnd " : "card ") + (p->isButton ? "button" : "field");
		const std::string named = p->name.empty() ? kind + " id " + std::to_string(p->id) : kind + " " + quote(p->name);
		auto flag = [&](bool b) { value = b ? "true" : "false"; return true; };
		if (name == "name" || name == "abbr name") value = named;
		else if (name == "short name") value = p->name.empty() ? named : p->name;
		else if (name == "long name") value = named + " of card id " + std::to_string(card().id) + " of stack " + quote(fromQString(m_path));
		else if (name == "id") value = std::to_string(p->id);
		else if (name == "number") {
			int n = 0;
			for (const Part &q : layer->parts) {
				if (q.isButton == p->isButton) n++;
				if (q.id == p->id) break;
			}
			value = std::to_string(n);
		} else if (name == "script") value = p->script;
		else if (name == "visible") return flag(p->visible);
		else if (name == "hilite" || name == "highlight" || name == "hilight" || name == "highlite") return flag(partHilite(card(), *p, o.backgroundPart));
		else if (name == "enabled") return flag(p->enabled);
		else if (name == "autohilite") return flag(p->autoHilite);
		else if (name == "showname") return flag(p->showName);
		else if (name == "locktext") return flag(p->lockText);
		else if (name == "sharedtext") return flag(p->sharedText);
		else if (name == "dontwrap") return flag(p->dontWrap);
		else if (name == "showlines") return flag(p->showLines);
		else if (name == "widemargins") return flag(p->wideMargins);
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
		} else if (name == "rect" || name == "rectangle") value = rectString(p->rect);
		else if (name == "loc" || name == "location") value = std::to_string((p->rect.left + p->rect.right) / 2) + "," + std::to_string((p->rect.top + p->rect.bottom) / 2);
		else if (name == "left") value = std::to_string(p->rect.left);
		else if (name == "top") value = std::to_string(p->rect.top);
		else if (name == "right") value = std::to_string(p->rect.right);
		else if (name == "bottom") value = std::to_string(p->rect.bottom);
		else if (name == "width") value = std::to_string(p->rect.width());
		else if (name == "height") value = std::to_string(p->rect.height());
		else if (name == "text" || name == "contents") value = text(o);
		else return false;
		return true;
	}
	default:
		return false;
	}
}

bool ZacCardWindow::setProperty(const ObjectRef &o, const std::string &rawName, const std::string &value,
		std::string &error) {
	const std::string name = lowerAscii(rawName);
	if (o.kind != ObjectRef::Kind::Button && o.kind != ObjectRef::Kind::Field) {
		error = "ZacCard can't set the " + rawName + " of that object yet.";
		return false;
	}
	Part *p = findPart(o);
	if (!p) {
		error = "No such part.";
		return false;
	}
	bool b = false;
	std::vector<int> n;
	if (name == "visible" || name == "hilite" || name == "highlight" || name == "hilight"
			|| name == "highlite" || name == "enabled" || name == "showname" || name == "autohilite"
			|| name == "locktext" || name == "dontwrap" || name == "showlines") {
		if (!parseBool(value, b)) {
			error = "Expected true or false here.";
			return false;
		}
		if (name == "visible") p->visible = b;
		else if (name == "enabled") p->enabled = b;
		else if (name == "showname") p->showName = b;
		else if (name == "autohilite") p->autoHilite = b;
		else if (name == "locktext") p->lockText = b;
		else if (name == "dontwrap") p->dontWrap = b;
		else if (name == "showlines") p->showLines = b;
		else setPartHilite(card(), *p, o.backgroundPart, b);
	} else if (name == "name") {
		p->name = value;
	} else if (name == "text" || name == "contents") {
		setText(o, value);
	} else if (name == "icon") {
		double v = 0;
		if (!toNumber(value, v)) {
			const Resource *res = m_stack->resources.findNamed(fourCC("ICON"), value);
			if (!res) {
				error = "No such icon.";
				return false;
			}
			v = res->id;
		}
		p->iconId = int(v);
	} else if (name == "textalign") {
		const std::string l = lowerAscii(value);
		p->textAlign = l == "center" ? Align::Center : l == "right" ? Align::Right : Align::Left;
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
	refresh();
	return true;
}

std::string ZacCardWindow::text(const ObjectRef &o) {
	const Part *p = findPart(o);
	if (!p) return {};
	const PartContent *c = partText(*m_stack, card(), *p, o.backgroundPart);
	return c ? c->text : std::string();
}

void ZacCardWindow::setText(const ObjectRef &o, const std::string &t) {
	const Part *p = findPart(o);
	if (!p) return;
	setPartText(*m_stack, card(), *p, o.backgroundPart, t);
	refresh();
}

bool ZacCardWindow::goTo(const ObjectRef &target) {
	if (target.kind == ObjectRef::Kind::Background) {
		/* the first card of that background, after this one */
		const int n = int(m_stack->cards.size());
		for (int k = 1; k <= n; k++) {
			const int i = (m_current + k) % n;
			if (m_stack->cards[size_t(i)].backgroundId == target.layerId) {
				goToCard(i);
				return true;
			}
		}
		return false;
	}
	const int i = m_stack->cardIndexById(target.layerId);
	if (i < 0) return false;
	goToCard(i);
	return true;
}

bool ZacCardWindow::goBack() {
	while (!m_history.empty()) {
		const int id = m_history.back();
		m_history.pop_back();
		const int i = m_stack->cardIndexById(id);
		if (i >= 0 && i != m_current) {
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
	if (!m_engine.messagesLocked()) {
		sendMessage(thisCard(), "closeCard", {}, true);
		sendMessage(thisCard(), "closeBackground", {}, true);
		sendMessage(ObjectRef{ ObjectRef::Kind::Stack }, "closeStack", {}, true);
	}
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

void ZacCardWindow::showInfo(bool background, int partId) {
	const Layer &layer = background ? static_cast<const Layer &>(this->background()) : static_cast<const Layer &>(card());
	const Part *p = layer.part(partId);
	if (!p) return;
	const ObjectRef ref = partRef(*p, background);
	std::string number, nameValue;
	property(ref, "number", number);
	property(ref, "name", nameValue);
	std::vector<std::pair<QString, QString>> rows = {
		{ p->isButton ? "Button Name" : "Field Name", toQString(p->name) },
		{ background ? "Bkgnd part number" : "Card part number", QString::fromStdString(number) },
		{ p->isButton ? "Button ID" : "Field ID", QString::number(p->id) },
		{ "Style", partStyleName(p->style, p->isButton) },
		{ "Rectangle", QString::fromStdString(rectString(p->rect)) },
		{ "Text", QString("%1, %2 pt, %3, %4").arg(
			QString::fromStdString(m_stack->fonts.count(p->fontId) ? m_stack->fonts.at(p->fontId) : std::to_string(p->fontId)),
			QString::number(p->textSize), QString::fromStdString(styleString(p->textStyle)), kAlign[int(p->textAlign)]) },
	};
	if (p->isButton) {
		QString flags;
		if (p->showName) flags += "Show Name  ";
		if (p->autoHilite) flags += "Auto Hilite  ";
		if (!p->enabled) flags += "Disabled  ";
		if (!p->visible) flags += "Hidden  ";
		if (p->family) flags += QString("Family %1").arg(p->family);
		rows.push_back({ "Settings", flags.trimmed() });
		if (p->iconId) {
			const bool found = m_stack->resources.find(fourCC("ICON"), p->iconId);
			rows.push_back({ "Icon", QString::number(p->iconId) + (found ? "" : " (not in this stack's resources)") });
		}
	} else {
		QString flags;
		if (p->lockText) flags += "Lock Text  ";
		if (p->dontWrap) flags += "Don't Wrap  ";
		if (p->autoSelect) flags += "Auto Select  ";
		if (p->multipleLines) flags += "Multiple Lines  ";
		if (p->wideMargins) flags += "Wide Margins  ";
		if (p->fixedLineHeight) flags += "Fixed Line Height  ";
		if (p->showLines) flags += "Show Lines  ";
		if (p->autoTab) flags += "Auto Tab  ";
		if (p->dontSearch) flags += "Don't Search  ";
		if (p->sharedText) flags += "Shared Text  ";
		rows.push_back({ "Settings", flags.trimmed() });
	}
	InfoDialog(this, toQString(nameValue) + " Info", rows, toQString(p->script)).exec();
}

void ZacCardWindow::showCardInfo() {
	const Card &c = card();
	int buttons = 0, fields = 0;
	for (const Part &p : c.parts) (p.isButton ? buttons : fields)++;
	std::vector<std::pair<QString, QString>> rows = {
		{ "Card Name", toQString(c.name) },
		{ "Card number", QString("%1 out of %2").arg(m_current + 1).arg(m_stack->cards.size()) },
		{ "Card ID", QString::number(c.id) },
		{ "Contains", QString("%1 card fields, %2 card buttons").arg(fields).arg(buttons) },
		{ "Settings", QString(c.marked ? "Marked  " : "") + (c.dontSearch ? "Don't Search  " : "")
			+ (c.cantDelete ? "Can't Delete" : "") },
	};
	InfoDialog(this, "Card Info", rows, toQString(c.script)).exec();
}

void ZacCardWindow::showBackgroundInfo() {
	const Background &bg = background();
	int buttons = 0, fields = 0;
	for (const Part &p : bg.parts) (p.isButton ? buttons : fields)++;
	std::string number;
	property(ObjectRef{ ObjectRef::Kind::Background, false, bg.id, 0 }, "number", number);
	std::vector<std::pair<QString, QString>> rows = {
		{ "Background Name", toQString(bg.name) },
		{ "Bkgnd number", QString("%1 out of %2").arg(QString::fromStdString(number)).arg(m_stack->backgrounds.size()) },
		{ "Bkgnd ID", QString::number(bg.id) },
		{ "Shared by", QString("%1 cards").arg(count(ObjectSpec::Type::Card, ObjectSpec::Layer::Background)) },
		{ "Contains", QString("%1 bkgnd fields, %2 bkgnd buttons").arg(fields).arg(buttons) },
	};
	InfoDialog(this, "Background Info", rows, toQString(bg.script)).exec();
}

void ZacCardWindow::showStackInfo() {
	const Stack &s = *m_stack;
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
	const int icons = s.resources.count(fourCC("ICON"));
	std::vector<std::pair<QString, QString>> rows = {
		{ "Stack Name", stackName() },
		{ "Where", QFileInfo(m_path).absolutePath() },
		{ "Format", QString("HyperCard %1 stack (format %2), read from its %3")
			.arg(s.isV2() ? "2.x" : "1.x").arg(s.formatVersion).arg(QString::fromStdString(m_info.container)) },
		{ "Created by", version(s.createdVersion) },
		{ "Last changed by", version(s.modifiedVersion) },
		{ "Stack contains", QString("%1 cards, %2 backgrounds").arg(s.cards.size()).arg(s.backgrounds.size()) },
		{ "Size of stack", QString("%1 K (%2 K free)").arg((s.fileSize + 1023) / 1024).arg((s.freeSize + 1023) / 1024) },
		{ "Card size", QString("%1 × %2").arg(s.width).arg(s.height) },
		{ "Resources", s.resources.all().empty() ? QString("none found")
			: QString("%1 resources, %2 icons (from %3)").arg(s.resources.all().size()).arg(icons)
				.arg(QString::fromStdString(m_info.resourceForkSource)) },
		{ "Protection", protection.isEmpty() ? QString("none") : protection.trimmed() },
		{ "Opened", "Read-only: ZacCard never changes the original stack." },
	};
	QStringList notes;
	for (const std::string &w : s.warnings) notes << QString::fromStdString(w);
	for (const std::string &e : m_renderer.pictureErrors()) notes << QString::fromStdString(e);
	if (!m_renderer.missingIcons().empty()) {
		QStringList ids;
		for (int id : m_renderer.missingIcons()) ids << QString::number(id);
		notes << QString("Icons not in this stack's resources (HyperCard's own icons aren't available): %1")
			.arg(ids.join(", "));
	}
	InfoDialog(this, "Stack Info", rows, toQString(s.script), notes).exec();
}
