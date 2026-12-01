#include "palettes.h"

#include "zaccardwindow.h"

#include "stack.h"

#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QGridLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QCursor>
#include <QHideEvent>
#include <QKeyEvent>
#include <QLabel>
#include <QMenu>
#include <QLineEdit>
#include <QListWidget>
#include <QMessageBox>
#include <QMouseEvent>
#include <QPainter>
#include <QToolTip>
#include <QPainterPath>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QSpinBox>
#include <QVBoxLayout>
#include <QWidgetAction>

using namespace zaccard;

/* ---- Message Box ---- */

MessageBox *MessageBox::instance() {
	static MessageBox *box = new MessageBox();
	return box;
}

MessageBox::MessageBox() : QWidget(nullptr, Qt::Tool) {
	setWindowTitle("Message");
	auto *layout = new QVBoxLayout(this);
	layout->setContentsMargins(4, 4, 4, 4);
	m_edit = new QLineEdit(this);
	QFont f("ZacOS 9 Views");
	f.setPixelSize(12);
	f.setStyleStrategy(QFont::NoAntialias);
	m_edit->setFont(f);
	m_edit->setMinimumWidth(480);
	layout->addWidget(m_edit);
	connect(m_edit, &QLineEdit::returnPressed, this, [this] {
		ZacCardWindow *w = ZacCardWindow::active();
		if (!w) {
			QApplication::beep();
			return;
		}
		w->runMessageBox(fromQString(m_edit->text()));
		m_edit->selectAll();
	});
}

QString MessageBox::text() const {
	return m_edit->text();
}

void MessageBox::setText(const QString &text) {
	QString line = text;
	line.replace('\r', ' ');
	m_edit->setText(line);
	m_edit->selectAll();
}

void MessageBox::toggle() {
	setVisible(!isVisible());
	if (isVisible()) {
		raise();
		activateWindow();
		m_edit->setFocus();
	}
}

void MessageBox::keyPressEvent(QKeyEvent *event) {
	if (event->key() == Qt::Key_Escape) {
		hide();
		return;
	}
	QWidget::keyPressEvent(event);
}

/* ---- Tools palette ---- */

namespace {

constexpr int kCellW = 30, kCellH = 24;

/* HyperCard's palette: three object tools, then fifteen paint tools. */
const char *const kToolNames[18] = {
	"Browse", "Button", "Field", "Select", "Lasso", "Pencil", "Brush", "Eraser", "Line",
	"Spray", "Rectangle", "Round Rectangle", "Bucket", "Oval", "Curve", "Text",
	"Regular Polygon", "Polygon",
};

/* Original line drawings of each tool, in a 30 x 24 cell. */
void drawTool(QPainter &p, int index, const QRect &c) {
	const int x = c.left(), y = c.top();
	p.setPen(Qt::black);
	p.setBrush(Qt::NoBrush);
	switch (index) {
	case 0: { /* browse: a pointing hand */
		QPainterPath hand;
		hand.moveTo(x + 13, y + 4);
		hand.lineTo(x + 15, y + 4);
		hand.lineTo(x + 15, y + 11);
		hand.lineTo(x + 21, y + 11);
		hand.lineTo(x + 21, y + 19);
		hand.lineTo(x + 13, y + 19);
		hand.lineTo(x + 9, y + 14);
		hand.lineTo(x + 10, y + 13);
		hand.lineTo(x + 13, y + 15);
		hand.closeSubpath();
		p.fillPath(hand, Qt::white);
		p.drawPath(hand);
		p.drawLine(x + 17, y + 11, x + 17, y + 13);
		p.drawLine(x + 19, y + 11, x + 19, y + 13);
		break;
	}
	case 1: /* button: a rounded rectangle */
		p.drawRoundedRect(QRect(x + 6, y + 7, 18, 10), 4, 4);
		break;
	case 2: /* field: a box of text lines */
		p.drawRect(QRect(x + 6, y + 5, 18, 14));
		p.drawLine(x + 9, y + 9, x + 21, y + 9);
		p.drawLine(x + 9, y + 12, x + 21, y + 12);
		p.drawLine(x + 9, y + 15, x + 17, y + 15);
		break;
	case 3: { /* select: a dotted rectangle */
		QPen dotted(Qt::black, 1, Qt::DotLine);
		p.setPen(dotted);
		p.drawRect(QRect(x + 7, y + 6, 16, 12));
		break;
	}
	case 4: /* lasso */
		p.drawEllipse(QRect(x + 7, y + 5, 16, 9));
		p.drawLine(x + 11, y + 13, x + 10, y + 19);
		break;
	case 5: /* pencil */
		p.drawLine(x + 9, y + 18, x + 20, y + 7);
		p.drawLine(x + 11, y + 19, x + 22, y + 8);
		p.drawLine(x + 9, y + 18, x + 11, y + 19);
		break;
	case 6: /* brush */
		p.drawLine(x + 15, y + 5, x + 15, y + 13);
		p.drawRect(QRect(x + 12, y + 13, 6, 6));
		break;
	case 7: /* eraser */
		p.drawRect(QRect(x + 9, y + 8, 12, 9));
		break;
	case 8: /* line */
		p.drawLine(x + 8, y + 18, x + 22, y + 6);
		break;
	case 9: /* spray */
		for (int i = 0; i < 12; i++) p.drawPoint(x + 9 + (i * 7) % 13, y + 6 + (i * 5) % 12);
		break;
	case 10: p.drawRect(QRect(x + 7, y + 6, 16, 12)); break;
	case 11: p.drawRoundedRect(QRect(x + 7, y + 6, 16, 12), 4, 4); break;
	case 12: /* bucket */
		p.drawRect(QRect(x + 10, y + 9, 10, 9));
		p.drawArc(QRect(x + 10, y + 4, 10, 10), 0, 180 * 16);
		break;
	case 13: p.drawEllipse(QRect(x + 7, y + 6, 16, 12)); break;
	case 14: /* curve */
		p.drawArc(QRect(x + 6, y + 6, 18, 18), 30 * 16, 120 * 16);
		break;
	case 15: { /* text */
		QFont f("ZacOS 9 System");
		f.setPixelSize(12);
		f.setStyleStrategy(QFont::NoAntialias);
		p.setFont(f);
		p.drawText(c, Qt::AlignCenter, "A");
		break;
	}
	case 16: { /* regular polygon */
		QPolygon hex;
		for (int i = 0; i < 6; i++) {
			static const int px[6] = { 11, 19, 23, 19, 11, 7 }, py[6] = { 5, 5, 12, 19, 19, 12 };
			hex << QPoint(x + px[i], y + py[i]);
		}
		p.drawPolygon(hex);
		break;
	}
	case 17: { /* polygon */
		QPolygon poly;
		poly << QPoint(x + 8, y + 18) << QPoint(x + 10, y + 6) << QPoint(x + 17, y + 11)
			<< QPoint(x + 22, y + 5) << QPoint(x + 21, y + 18);
		p.drawPolygon(poly);
		break;
	}
	}
}

bool toolAvailable(int index) {
	switch (index) {
	case 0: case 1: case 2: /* Browse, Button, Field */
	case 3: case 4: /* Select, Lasso */
	case 5: case 6: case 7: case 8: /* Pencil, Brush, Eraser, Line */
	case 9: /* Spray */
	case 10: case 11: /* Rectangle, Round Rectangle */
	case 12: case 13: /* Bucket, Oval */
	case 14: case 15: /* Curve, Text */
	case 16: case 17: /* Regular Polygon, Polygon */
		return true;
	default:
		return false;
	}
}

} // namespace

ToolGrid::ToolGrid(bool detachable, QWidget *parent)
	: QWidget(parent), m_detachable(detachable) {
	setObjectName("toolGrid");
	setMouseTracking(true);
	setFixedSize(sizeHint());
}

QSize ToolGrid::sizeHint() const {
	return QSize(3 * kCellW + 1, handleHeight() + 6 * kCellH + 1);
}

int ToolGrid::cellAt(QPoint pos) const {
	const int top = handleHeight();
	if (pos.y() < top || pos.y() >= top + 6 * kCellH || pos.x() < 0 || pos.x() >= 3 * kCellW) {
		return -1;
	}
	return ((pos.y() - top) / kCellH) * 3 + pos.x() / kCellW;
}

void ToolGrid::paintEvent(QPaintEvent *) {
	QPainter p(this);
	p.fillRect(rect(), Qt::white);
	const int top = handleHeight();
	if (m_detachable) {
		p.fillRect(QRect(0, 0, width(), top), QColor(0xE8, 0xE8, 0xE8));
		p.setPen(Qt::black);
		p.drawLine(0, top - 1, width(), top - 1);
		QPen grip(Qt::black, 1, Qt::DotLine);
		p.setPen(grip);
		p.drawLine(width() / 2 - 10, 2, width() / 2 + 10, 2);
		p.drawLine(width() / 2 - 10, 4, width() / 2 + 10, 4);
		p.drawLine(width() / 2 - 10, 6, width() / 2 + 10, 6);
	}
	const Tool tool = ZacCardWindow::tool();
	for (int i = 0; i < 18; i++) {
		const QRect cell((i % 3) * kCellW, top + (i / 3) * kCellH, kCellW, kCellH);
		if (i == m_hover) {
			p.fillRect(cell.adjusted(1, 1, -1, -1), QColor(0xF2, 0xF2, 0xF2));
		}
		p.setPen(Qt::black);
		p.drawRect(cell);
		drawTool(p, i, cell);
		if (!toolAvailable(i)) {
			p.fillRect(cell.adjusted(1, 1, 0, 0), QBrush(Qt::white, Qt::Dense4Pattern));
		} else if (int(tool) == i) {
			p.setCompositionMode(QPainter::RasterOp_SourceXorDestination);
			p.fillRect(cell.adjusted(1, 1, 0, 0), Qt::white);
			p.setCompositionMode(QPainter::CompositionMode_SourceOver);
		}
	}
}

void ToolGrid::mousePressEvent(QMouseEvent *e) {
	const QPoint pos = e->position().toPoint();
	if (m_detachable && pos.y() < handleHeight()) {
		if (detachRequested) {
			detachRequested(mapToGlobal(QPoint(0, 0)));
		}
		return;
	}
	const int i = cellAt(pos);
	if (i < 0 || i >= 18 || !toolAvailable(i)) {
		QApplication::beep();
		return;
	}
	m_pressed = i;
	m_armed = true;
	m_hover = i;
	update();
}

void ToolGrid::mouseReleaseEvent(QMouseEvent *e) {
	if (!m_armed) {
		return;
	}
	const int pressed = m_pressed;
	m_pressed = -1;
	m_armed = false;
	const int i = cellAt(e->position().toPoint());
	if (i >= 0 && (pressed < 0 || i == pressed) && toolAvailable(i)) {
		ZacCardWindow::setTool(Tool(i));
		setToolTip(kToolNames[i]);
		if (picked) {
			picked();
		}
		if (!isWindow()) {
			if (QWidget *popup = QApplication::activePopupWidget()) {
				popup->close();
			}
		}
	}
	update();
}

void ToolGrid::hideEvent(QHideEvent *) {
	m_pressed = -1;
	m_armed = false;
	m_hover = -1;
}

void ToolGrid::mouseMoveEvent(QMouseEvent *e) {
	const QPoint pos = e->position().toPoint();
	if (m_detachable && pos.y() < handleHeight()) {
		QToolTip::showText(mapToGlobal(pos + QPoint(12, 12)),
			"Click to detach the Tools palette", this);
		return;
	}
	const int i = cellAt(pos);
	if (i != m_hover) {
		m_hover = i;
		update();
	}
	if (i >= 0 && i < 18) {
		QToolTip::showText(mapToGlobal(pos + QPoint(12, 12)), kToolNames[i], this);
	} else {
		QToolTip::hideText();
	}
}

void ToolGrid::leaveEvent(QEvent *) {
	m_hover = -1;
	QToolTip::hideText();
	update();
}

ToolsPalette *ToolsPalette::instance() {
	static ToolsPalette *palette = new ToolsPalette();
	return palette;
}

ToolsPalette::ToolsPalette() : ToolGrid(false) {
	setWindowFlags(Qt::Tool);
	setWindowTitle("Tools");
	setFixedSize(sizeHint());
}

/* ---- the in-window Tools title ------------------------------------------- */

ToolsBar::ToolsBar(QWidget *parent) : QWidget(parent) {
	setObjectName("toolsBar");
	setFixedHeight(18);
	setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
	m_menu = new QMenu(this);
	m_menu->setObjectName("toolsPanel");
	m_menu->setWindowFlags(m_menu->windowFlags() | Qt::FramelessWindowHint);
	m_menu->setStyleSheet("QMenu { background: white; border: 1px solid black; padding: 0px; }"
		"QMenu::item { padding: 0px; }");
	m_grid = new ToolGrid(false, m_menu);
	m_grid->picked = [this] {
		m_picked = true;
		m_menu->hide();
	};
	auto *action = new QWidgetAction(m_menu);
	action->setDefaultWidget(m_grid);
	m_menu->addAction(action);
	connect(m_menu, &QMenu::aboutToShow, this, [this] { update(); });
	connect(m_menu, &QMenu::aboutToHide, this, [this] {
		const QPoint cursor = QCursor::pos();
		if (!m_picked && cursor.y() > m_menu->geometry().bottom() + 2) {
			/* Dragged below the panel: leave it floating under the pointer. */
			ToolsPalette *palette = ToolsPalette::instance();
			palette->move(cursor - QPoint(palette->width() / 2, 4));
			palette->show();
			palette->raise();
			palette->activateWindow();
		}
		m_picked = false;
		update();
	});
}

QRect ToolsBar::titleRect() const {
	QFont font("ZacOS 9 System");
	font.setPixelSize(12);
	font.setStyleStrategy(QFont::NoAntialias);
	const int width = QFontMetrics(font).horizontalAdvance("Tools") + 18;
	return QRect(0, 0, width, height());
}

void ToolsBar::paintEvent(QPaintEvent *) {
	QPainter p(this);
	p.fillRect(rect(), QColor(0xDD, 0xDD, 0xDD));
	p.setPen(QColor(0x80, 0x80, 0x80));
	p.drawLine(0, height() - 1, width(), height() - 1);
	const bool open = m_menu && m_menu->isVisible();
	const QRect title = titleRect();
	if (open) {
		p.fillRect(title, Qt::black);
	}
	QFont font("ZacOS 9 System");
	font.setPixelSize(12);
	font.setStyleStrategy(QFont::NoAntialias);
	p.setFont(font);
	p.setPen(open ? Qt::white : Qt::black);
	p.drawText(title.adjusted(8, 0, 0, 0), Qt::AlignVCenter | Qt::AlignLeft, "Tools");
}

void ToolsBar::mousePressEvent(QMouseEvent *e) {
	if (e->button() != Qt::LeftButton || !titleRect().contains(e->position().toPoint())) {
		return;
	}
	if (m_menu->isVisible()) {
		m_menu->hide();
		return;
	}
	if (ToolsPalette::instance()->isVisible()) {
		ToolsPalette::instance()->hide();
	}
	m_picked = false;
	m_menu->popup(mapToGlobal(QPoint(0, height())));
	m_grid->arm();
	update();
}

/* ---- Info dialogs ---- */

static void addScriptCheck(QDialogButtonBox *buttons, QDialog *dialog, QPlainTextEdit *script,
		const std::function<std::string(const QString &)> &check) {
	if (!check) return;
	QPushButton *button = buttons->addButton("Check Script", QDialogButtonBox::ActionRole);
	QObject::connect(button, &QPushButton::clicked, dialog, [dialog, script, check] {
		const std::string error = check(script->toPlainText());
		if (error.empty()) {
			QMessageBox::information(dialog, "Script", "No errors.");
		} else {
			QMessageBox::warning(dialog, "Script", QString::fromStdString(error));
		}
	});
}

bool editPartDialog(QWidget *parent, const QString &title, zaccard::Part &part, QString &text,
		const std::function<std::string(const QString &)> &checkScript) {
	using namespace zaccard;
	QDialog dialog(parent);
	dialog.setWindowTitle(title);
	auto *layout = new QVBoxLayout(&dialog);
	auto *form = new QFormLayout();
	auto *name = new QLineEdit(toQString(part.name), &dialog);
	form->addRow("Name:", name);
	auto *style = new QComboBox(&dialog);
	for (int i = 0; i <= 11; i++) {
		style->addItem(partStyleName(PartStyle(i), part.isButton));
	}
	style->setCurrentIndex(int(part.style));
	form->addRow("Style:", style);
	auto *rectRow = new QWidget(&dialog);
	auto *rectLayout = new QHBoxLayout(rectRow);
	rectLayout->setContentsMargins(0, 0, 0, 0);
	auto spin = [&](const char *label, int value) {
		auto *box = new QSpinBox(rectRow);
		box->setRange(0, 8192);
		box->setValue(value);
		rectLayout->addWidget(new QLabel(label, rectRow));
		rectLayout->addWidget(box);
		return box;
	};
	QSpinBox *top = spin("Top", part.rect.top);
	QSpinBox *left = spin("Left", part.rect.left);
	QSpinBox *bottom = spin("Bottom", part.rect.bottom);
	QSpinBox *right = spin("Right", part.rect.right);
	form->addRow("Rectangle:", rectRow);
	auto *textSize = new QSpinBox(&dialog);
	textSize->setRange(4, 127);
	textSize->setValue(part.textSize);
	form->addRow("Text size:", textSize);
	auto *align = new QComboBox(&dialog);
	align->addItems({ "Left", "Center", "Right" });
	align->setCurrentIndex(int(part.textAlign));
	form->addRow("Align:", align);

	auto *settings = new QGroupBox("Settings", &dialog);
	auto *grid = new QGridLayout(settings);
	int cell = 0;
	auto check = [&](const QString &label, bool on) {
		auto *box = new QCheckBox(label, settings);
		box->setChecked(on);
		grid->addWidget(box, cell / 2, cell % 2);
		cell++;
		return box;
	};
	QCheckBox *visible = check("Visible", part.visible);
	QCheckBox *enabled = nullptr, *showName = nullptr, *autoHilite = nullptr, *sharedHilite = nullptr;
	QCheckBox *lockText = nullptr, *multipleLines = nullptr, *dontWrap = nullptr;
	QCheckBox *showLines = nullptr, *sharedText = nullptr, *fixedLineHeight = nullptr;
	QCheckBox *autoSelect = nullptr, *wideMargins = nullptr;
	if (part.isButton) {
		enabled = check("Enabled", part.enabled);
		showName = check("Show name", part.showName);
		autoHilite = check("Auto hilite", part.autoHilite);
		sharedHilite = check("Shared hilite", part.sharedHilite);
	} else {
		lockText = check("Lock text", part.lockText);
		multipleLines = check("Multiple lines", part.multipleLines);
		dontWrap = check("Don't wrap", part.dontWrap);
		showLines = check("Show lines", part.showLines);
		sharedText = check("Shared text", part.sharedText);
		fixedLineHeight = check("Fixed line height", part.fixedLineHeight);
		autoSelect = check("Auto select", part.autoSelect);
		wideMargins = check("Wide margins", part.wideMargins);
	}
	layout->addWidget(settings);

	layout->addWidget(new QLabel("Script:", &dialog));
	auto *script = new QPlainTextEdit(&dialog);
	QString scriptText = toQString(part.script);
	scriptText.replace('\r', '\n');
	script->setPlainText(scriptText);
	QFont mono("Nimbus Mono PS");
	mono.setPixelSize(11);
	script->setFont(mono);
	script->setMinimumHeight(130);
	layout->addWidget(script);

	QPlainTextEdit *contents = nullptr;
	if (!part.isButton) {
		layout->addWidget(new QLabel("Text:", &dialog));
		contents = new QPlainTextEdit(&dialog);
		QString fieldText = text;
		fieldText.replace('\r', '\n');
		contents->setPlainText(fieldText);
		contents->setMinimumHeight(90);
		layout->addWidget(contents);
	}

	auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dialog);
	QObject::connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
	QObject::connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
	addScriptCheck(buttons, &dialog, script, checkScript);
	layout->addWidget(buttons);
	if (dialog.exec() != QDialog::Accepted) {
		return false;
	}
	part.name = fromQString(name->text());
	part.style = PartStyle(style->currentIndex());
	part.rect = Rect{ top->value(), left->value(), bottom->value(), right->value() };
	part.textSize = textSize->value();
	part.textAlign = Align(align->currentIndex());
	part.visible = visible->isChecked();
	if (part.isButton) {
		part.enabled = enabled->isChecked();
		part.showName = showName->isChecked();
		part.autoHilite = autoHilite->isChecked();
		part.sharedHilite = sharedHilite->isChecked();
	} else {
		part.lockText = lockText->isChecked();
		part.multipleLines = multipleLines->isChecked();
		part.dontWrap = dontWrap->isChecked();
		part.showLines = showLines->isChecked();
		part.sharedText = sharedText->isChecked();
		part.fixedLineHeight = fixedLineHeight->isChecked();
		part.autoSelect = autoSelect->isChecked();
		part.wideMargins = wideMargins->isChecked();
	}
	QString editedScript = script->toPlainText();
	editedScript.replace('\n', '\r');
	part.script = fromQString(editedScript);
	if (contents) {
		QString fieldText = contents->toPlainText();
		fieldText.replace('\n', '\r');
		text = fieldText;
	}
	return true;
}

bool editTextStyleDialog(QWidget *parent, const QString &title, zaccard::Part &part,
		const std::map<int, std::string> &fonts) {
	using namespace zaccard;
	QDialog dialog(parent);
	dialog.setWindowTitle(title);
	auto *layout = new QVBoxLayout(&dialog);
	auto *form = new QFormLayout();
	auto *font = new QComboBox(&dialog);
	std::map<int, std::string> choices = {
		{ 0, "Chicago" }, { 1, "Geneva" }, { 2, "New York" }, { 3, "Geneva" },
		{ 4, "Monaco" }, { 16, "Palatino" }, { 20, "Times" }, { 21, "Helvetica" },
		{ 22, "Courier" }, { 23, "Symbol" },
	};
	for (const auto &[id, name] : fonts) {
		choices[id] = name;
	}
	int selected = 0;
	for (const auto &[id, name] : choices) {
		font->addItem(QString("%1 (%2)").arg(QString::fromStdString(name)).arg(id), id);
		if (id == part.fontId) {
			selected = font->count() - 1;
		}
	}
	font->setCurrentIndex(selected);
	form->addRow("Font:", font);
	auto *size = new QSpinBox(&dialog);
	size->setRange(4, 127);
	size->setValue(part.textSize);
	form->addRow("Size:", size);
	auto *align = new QComboBox(&dialog);
	align->addItems({ "Left", "Center", "Right" });
	align->setCurrentIndex(int(part.textAlign));
	form->addRow("Align:", align);
	layout->addLayout(form);
	auto *styles = new QGroupBox("Style", &dialog);
	auto *grid = new QGridLayout(styles);
	const char *names[8] = { "Bold", "Italic", "Underline", "Outline", "Shadow",
		"Condense", "Extend", "Group" };
	std::vector<QCheckBox *> boxes;
	for (int i = 0; i < 8; i++) {
		auto *box = new QCheckBox(names[i], styles);
		box->setChecked(part.textStyle & (1 << i));
		grid->addWidget(box, i / 4, i % 4);
		boxes.push_back(box);
	}
	layout->addWidget(styles);
	auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dialog);
	QObject::connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
	QObject::connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
	layout->addWidget(buttons);
	if (dialog.exec() != QDialog::Accepted) {
		return false;
	}
	part.fontId = font->currentData().toInt();
	part.textSize = size->value();
	part.textAlign = Align(align->currentIndex());
	part.textStyle = 0;
	for (int i = 0; i < 8; i++) {
		if (boxes[size_t(i)]->isChecked()) {
			part.textStyle |= uint8_t(1 << i);
		}
	}
	return true;
}

bool editInfoDialog(QWidget *parent, const QString &title, const QString &facts,
		QString &name, QString &script, bool showName,
		const std::function<std::string(const QString &)> &checkScript) {
	QDialog dialog(parent);
	dialog.setWindowTitle(title);
	auto *layout = new QVBoxLayout(&dialog);
	if (!facts.isEmpty()) {
		auto *summary = new QLabel(facts, &dialog);
		summary->setWordWrap(true);
		summary->setTextInteractionFlags(Qt::TextSelectableByMouse);
		layout->addWidget(summary);
	}
	auto *form = new QFormLayout();
	QLineEdit *nameEdit = nullptr;
	if (showName) {
		nameEdit = new QLineEdit(name, &dialog);
		form->addRow("Name:", nameEdit);
	}
	layout->addLayout(form);
	layout->addWidget(new QLabel("Script:", &dialog));
	auto *scriptEdit = new QPlainTextEdit(&dialog);
	QString text = script;
	text.replace('\r', '\n');
	scriptEdit->setPlainText(text);
	QFont mono("Nimbus Mono PS");
	mono.setPixelSize(11);
	scriptEdit->setFont(mono);
	scriptEdit->setMinimumSize(460, 260);
	layout->addWidget(scriptEdit);
	auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dialog);
	QObject::connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
	QObject::connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
	addScriptCheck(buttons, &dialog, scriptEdit, checkScript);
	layout->addWidget(buttons);
	if (dialog.exec() != QDialog::Accepted) {
		return false;
	}
	if (nameEdit) {
		name = nameEdit->text();
	}
	QString editedScript = scriptEdit->toPlainText();
	editedScript.replace('\n', '\r');
	script = editedScript;
	return true;
}

InfoDialog::InfoDialog(QWidget *parent, const QString &title,
		const std::vector<std::pair<QString, QString>> &rows, const QString &script,
		const QStringList &notes)
	: QDialog(parent) {
	setWindowTitle(title);
	auto *layout = new QVBoxLayout(this);
	auto *form = new QFormLayout();
	for (const auto &[label, value] : rows) {
		auto *v = new QLabel(value, this);
		v->setTextInteractionFlags(Qt::TextSelectableByMouse);
		v->setWordWrap(true);
		form->addRow(label + ":", v);
	}
	layout->addLayout(form);
	if (!notes.isEmpty()) {
		layout->addWidget(new QLabel("Notes:", this));
		auto *list = new QListWidget(this);
		list->addItems(notes);
		list->setMaximumHeight(110);
		layout->addWidget(list);
	}
	layout->addWidget(new QLabel(script.isEmpty() ? "Script: (none)" : "Script (read-only):", this));
	if (!script.isEmpty()) {
		auto *edit = new QPlainTextEdit(this);
		QString text = script;
		text.replace('\r', '\n');
		edit->setPlainText(text);
		edit->setReadOnly(true);
		QFont mono("Nimbus Mono PS");
		mono.setPixelSize(11);
		edit->setFont(mono);
		edit->setMinimumSize(420, 220);
		layout->addWidget(edit);
	}
	auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok, this);
	connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
	layout->addWidget(buttons);
}
