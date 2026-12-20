#include "palettes.h"

#include "zaccardwindow.h"

#include "stack.h"
#include "pictimage.h"

#include <cmath>
#include <QApplication>
#include <QFileDialog>
#include <QFileInfo>
#include <QSaveFile>
#include <QColor>
#include <QColorDialog>
#include <QScrollArea>
#include <QCheckBox>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QGridLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QHideEvent>
#include <QKeyEvent>
#include <QLabel>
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
		const std::function<std::string(const QString &)> &checkScript,
		const std::map<int, std::string> &fonts,
		const std::vector<std::pair<int, std::string>> &icons) {
	using namespace zaccard;
	QDialog dialog(parent);
	dialog.setWindowTitle(title);
	auto *layout = new QVBoxLayout(&dialog);
	layout->addWidget(new QLabel(QString("%1 ID %2").arg(part.isButton ? "Button" : "Field")
		.arg(part.id), &dialog));
	auto *form = new QFormLayout();
	auto *name = new QLineEdit(toQString(part.name), &dialog);
	form->addRow("Name:", name);
	auto *style = new QComboBox(&dialog);
	for (int i = 0; i <= 11; i++) {
		style->addItem(partStyleName(PartStyle(i), part.isButton));
	}
	style->setCurrentIndex(int(part.style));
	form->addRow("Style:", style);
	QComboBox *icon = nullptr;
	QSpinBox *family = nullptr;
	if (part.isButton) {
		icon = new QComboBox(&dialog);
		icon->addItem("None", 0);
		bool current = part.iconId == 0;
		for (const auto &[id, iconName] : icons) {
			icon->addItem(QString("%1 (ID %2)").arg(toQString(iconName)).arg(id), id);
			if (id == part.iconId) current = true;
		}
		if (!current) icon->addItem(QString("ID %1").arg(part.iconId), part.iconId);
		icon->setCurrentIndex(icon->findData(part.iconId));
		form->addRow("Icon:", icon);
		family = new QSpinBox(&dialog);
		family->setRange(0, 32767);
		family->setValue(part.family);
		form->addRow("Family:", family);
	}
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
	auto *font = new QComboBox(&dialog);
	std::map<int, std::string> fontChoices = fonts;
	if (fontChoices.empty()) {
		fontChoices = { { 0, "Chicago" }, { 1, "Geneva" }, { 2, "New York" }, { 3, "Geneva" },
			{ 4, "Monaco" }, { 16, "Palatino" }, { 20, "Times" }, { 21, "Helvetica" },
			{ 22, "Courier" }, { 23, "Symbol" } };
	}
	if (!fontChoices.count(part.fontId)) fontChoices[part.fontId] = "Font " + std::to_string(part.fontId);
	for (const auto &[id, name] : fontChoices) {
		font->addItem(QString("%1 (%2)").arg(toQString(name)).arg(id), id);
	}
	font->setCurrentIndex(font->findData(part.fontId));
	form->addRow("Font:", font);
	auto *textSize = new QSpinBox(&dialog);
	textSize->setRange(4, 127);
	textSize->setValue(part.textSize);
	form->addRow("Text size:", textSize);
	auto *align = new QComboBox(&dialog);
	align->addItems({ "Left", "Center", "Right" });
	align->setCurrentIndex(int(part.textAlign));
	form->addRow("Align:", align);
	layout->addLayout(form);

	auto *textStyle = new QGroupBox("Text style", &dialog);
	auto *textStyleGrid = new QGridLayout(textStyle);
	const char *styleNames[8] = { "Bold", "Italic", "Underline", "Outline", "Shadow",
		"Condense", "Extend", "Group" };
	std::vector<QCheckBox *> styleBoxes;
	for (int i = 0; i < 8; i++) {
		auto *box = new QCheckBox(styleNames[i], textStyle);
		box->setChecked(part.textStyle & (1 << i));
		textStyleGrid->addWidget(box, i / 4, i % 4);
		styleBoxes.push_back(box);
	}
	layout->addWidget(textStyle);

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
	part.fontId = font->currentData().toInt();
	part.textSize = textSize->value();
	part.textAlign = Align(align->currentIndex());
	part.textStyle = 0;
	for (int i = 0; i < 8; i++) {
		if (styleBoxes[size_t(i)]->isChecked()) part.textStyle |= uint8_t(1 << i);
	}
	part.visible = visible->isChecked();
	if (part.isButton) {
		part.iconId = icon->currentData().toInt();
		part.family = family->value();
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

/* ---- Color Paint/PICT editor ---- */

#include <QColor>
#include <QColorDialog>
#include <QHBoxLayout>
#include <QLabel>
#include <QMouseEvent>
#include <QPainter>
#include <QPushButton>
#include <QScrollArea>
#include <QVBoxLayout>
#include <algorithm>
#include <vector>

namespace {

enum class PaintTool { Pencil, Brush, Eraser, Line, Rectangle, Oval, Bucket, Select };

void drawSegment(QImage &image, QPoint from, QPoint to, const QColor &color, int width) {
	QPainter p(&image);
	p.setRenderHint(QPainter::Antialiasing, false);
	p.setPen(QPen(color, width, Qt::SolidLine, Qt::SquareCap));
	p.drawLine(from, to);
}

void drawShape(QImage &image, QPoint from, QPoint to, PaintTool tool, const QColor &color) {
	QPainter p(&image);
	p.setRenderHint(QPainter::Antialiasing, false);
	p.setPen(QPen(color, 1, Qt::SolidLine));
	p.setBrush(Qt::NoBrush);
	const QRect r = QRect(from, to).normalized();
	if (tool == PaintTool::Line) p.drawLine(from, to);
	else if (tool == PaintTool::Rectangle) p.drawRect(r);
	else if (tool == PaintTool::Oval) p.drawEllipse(r);
}

void floodFill(QImage &image, int startX, int startY, QRgb replacement) {
	if (startX < 0 || startY < 0 || startX >= image.width() || startY >= image.height()) return;
	const QRgb target = image.pixel(startX, startY);
	if (target == replacement) return;
	std::vector<QPoint> stack;
	stack.push_back(QPoint(startX, startY));
	while (!stack.empty()) {
		const QPoint at = stack.back();
		stack.pop_back();
		if (at.x() < 0 || at.y() < 0 || at.x() >= image.width() || at.y() >= image.height()) continue;
		QRgb *line = reinterpret_cast<QRgb *>(image.scanLine(at.y()));
		if (line[at.x()] != target) continue;
		line[at.x()] = replacement;
		stack.push_back(QPoint(at.x() + 1, at.y()));
		stack.push_back(QPoint(at.x() - 1, at.y()));
		stack.push_back(QPoint(at.x(), at.y() + 1));
		stack.push_back(QPoint(at.x(), at.y() - 1));
	}
}

}

class PictCanvas : public QWidget {
public:
	explicit PictCanvas(const QImage &image, QWidget *parent) : QWidget(parent) {
		setObjectName("pictEditorCanvas");
		setImage(image);
		setCursor(Qt::CrossCursor);
	}
	QImage image() const { return m_image; }
	void setImage(const QImage &image) {
		m_image = image.convertToFormat(QImage::Format_ARGB32);
		if (m_image.isNull()) {
			m_image = QImage(200, 150, QImage::Format_ARGB32);
			m_image.fill(Qt::white);
		}
		m_undo.clear();
		m_selection = QRect();
		m_selecting = false;
		m_drawing = false;
		setFixedSize(m_image.size());
		updateGeometry();
		update();
	}
	void setTool(PaintTool tool) {
		m_tool = tool;
		setCursor(tool == PaintTool::Select ? Qt::ArrowCursor : Qt::CrossCursor);
	}
	void setColor(const QColor &color) { m_color = color; }
	void undo() {
		if (m_undo.empty()) return;
		m_image = m_undo.back();
		m_undo.pop_back();
		setFixedSize(m_image.size());
		update();
	}
	QColor color() const { return m_color; }
	void setColorFromPicker(const QColor &color) { m_color = color; }
	void resetColor(const QColor &color) { m_color = color; }
	void scaleImage(int width, int height) {
		width = std::clamp(width, 1, 4096);
		height = std::clamp(height, 1, 4096);
		if (width == m_image.width() && height == m_image.height()) return;
		pushUndo();
		m_image = m_image.scaled(width, height, Qt::IgnoreAspectRatio, Qt::FastTransformation);
		m_selection = QRect();
		setFixedSize(m_image.size());
		updateGeometry();
		update();
	}
	bool cropImage(const QRect &rect) {
		const QRect area = rect.normalized().intersected(QRect(QPoint(0, 0), m_image.size()));
		if (area.isEmpty()) return false;
		pushUndo();
		m_image = m_image.copy(area);
		m_selection = QRect();
		setFixedSize(m_image.size());
		updateGeometry();
		update();
		return true;
	}
	bool cropSelection() {
		if (m_selection.isEmpty()) return false;
		return cropImage(m_selection);
	}
	bool clearSelection() {
		if (m_selection.isEmpty()) return false;
		pushUndo();
		QPainter p(&m_image);
		p.fillRect(m_selection.normalized().intersected(QRect(QPoint(0, 0), m_image.size())),
			Qt::white);
		p.end();
		update();
		return true;
	}
	void clearSelectionRect() {
		m_selection = QRect();
		update();
	}
	bool hasSelection() const { return !m_selection.isEmpty(); }

protected:
	void paintEvent(QPaintEvent *) override {
		QPainter p(this);
		p.drawImage(0, 0, m_image);
		if (!m_selection.isEmpty()) {
			p.setBrush(Qt::NoBrush);
			p.setPen(QPen(Qt::white, 1, Qt::DotLine));
			p.drawRect(m_selection.adjusted(-1, -1, 1, 1));
			p.setPen(QPen(Qt::black, 1, Qt::DashLine));
			p.drawRect(m_selection);
		}
	}
	void mousePressEvent(QMouseEvent *event) override {
		if (event->button() != Qt::LeftButton) return;
		const QPoint pos = event->position().toPoint();
		if (!QRect(QPoint(0, 0), m_image.size()).contains(pos)) return;
		if (m_tool == PaintTool::Select) {
			m_start = pos;
			m_selection = QRect(pos, QSize(1, 1));
			m_selecting = true;
			m_drawing = false;
			update();
			return;
		}
		pushUndo();
		m_start = pos;
		m_last = pos;
		m_drawing = true;
		if (m_tool == PaintTool::Bucket) {
			floodFill(m_image, pos.x(), pos.y(), m_color.rgb());
			m_drawing = false;
			update();
			return;
		}
		if (m_tool == PaintTool::Pencil || m_tool == PaintTool::Brush
				|| m_tool == PaintTool::Eraser) {
			const QColor ink = m_tool == PaintTool::Eraser ? QColor(Qt::white) : m_color;
			const int width = m_tool == PaintTool::Brush ? 4 : 1;
			drawSegment(m_image, pos, pos, ink, width);
		}
		update();
	}
	void mouseMoveEvent(QMouseEvent *event) override {
		const QPoint pos = event->position().toPoint();
		if (m_selecting) {
			const QPoint clamped(std::clamp(pos.x(), 0, m_image.width() - 1),
				std::clamp(pos.y(), 0, m_image.height() - 1));
			m_selection = QRect(m_start, clamped).normalized();
			update();
			return;
		}
		if (!m_drawing) return;
		if (m_tool == PaintTool::Pencil || m_tool == PaintTool::Brush
				|| m_tool == PaintTool::Eraser) {
			const QColor ink = m_tool == PaintTool::Eraser ? QColor(Qt::white) : m_color;
			const int width = m_tool == PaintTool::Brush ? 4 : 1;
			drawSegment(m_image, m_last, pos, ink, width);
			m_last = pos;
		} else if (m_tool == PaintTool::Line || m_tool == PaintTool::Rectangle
				|| m_tool == PaintTool::Oval) {
			if (!m_undo.empty()) m_image = m_undo.back();
			drawShape(m_image, m_start, pos, m_tool, m_color);
		}
		update();
	}
	void mouseReleaseEvent(QMouseEvent *event) override {
		if (event->button() != Qt::LeftButton) return;
		const QPoint pos = event->position().toPoint();
		if (m_selecting) {
			const QPoint clamped(std::clamp(pos.x(), 0, m_image.width() - 1),
				std::clamp(pos.y(), 0, m_image.height() - 1));
			m_selection = QRect(m_start, clamped).normalized();
			m_selecting = false;
			update();
			return;
		}
		if (!m_drawing) return;
		if (m_tool == PaintTool::Line || m_tool == PaintTool::Rectangle
				|| m_tool == PaintTool::Oval) {
			if (!m_undo.empty()) m_image = m_undo.back();
			drawShape(m_image, m_start, pos, m_tool, m_color);
		}
		m_drawing = false;
		update();
	}

private:
	void pushUndo() {
		m_undo.push_back(m_image);
		if (m_undo.size() > 20) m_undo.erase(m_undo.begin());
	}
	QImage m_image;
	QPoint m_start, m_last;
	bool m_drawing = false;
	bool m_selecting = false;
	QRect m_selection;
	PaintTool m_tool = PaintTool::Pencil;
	QColor m_color = QColor(Qt::black);
	std::vector<QImage> m_undo;
};

PictEditorWindow::PictEditorWindow(QWidget *parent, const QString &title, const QImage &image)
	: QWidget(parent, Qt::Window) {
	setAttribute(Qt::WA_DeleteOnClose);
	setObjectName("pictEditorWindow");
	setWindowTitle(title);
	auto *layout = new QVBoxLayout(this);
	layout->setContentsMargins(5, 5, 5, 5);
	layout->setSpacing(4);
	auto *tools = new QHBoxLayout;
	const auto addTool = [&](const char *text, const char *name, PaintTool tool) {
		auto *button = new QPushButton(QString::fromLatin1(text), this);
		button->setObjectName(name);
		button->setCheckable(true);
		QObject::connect(button, &QPushButton::clicked, this, [this, button, tool] {
			for (QPushButton *other : findChildren<QPushButton *>()) {
				if (other->objectName().startsWith("pictEditorTool")) other->setChecked(other == button);
			}
			m_canvas->setTool(tool);
			if (tool != PaintTool::Select) m_canvas->clearSelectionRect();
		});
		tools->addWidget(button);
		return button;
	};
	PictCanvas *canvas = new PictCanvas(image, this);
	m_canvas = canvas;
	auto *pencil = addTool("Pencil", "pictEditorToolPencil", PaintTool::Pencil);
	pencil->setChecked(true);
	addTool("Brush", "pictEditorToolBrush", PaintTool::Brush);
	addTool("Eraser", "pictEditorToolEraser", PaintTool::Eraser);
	addTool("Line", "pictEditorToolLine", PaintTool::Line);
	addTool("Rect", "pictEditorToolRect", PaintTool::Rectangle);
	addTool("Oval", "pictEditorToolOval", PaintTool::Oval);
	addTool("Fill", "pictEditorToolFill", PaintTool::Bucket);
	addTool("Select", "pictEditorToolSelect", PaintTool::Select);
	tools->addStretch(1);
	layout->addLayout(tools);

	auto *colors = new QHBoxLayout;
	const std::vector<QColor> palette = {
		QColor(0, 0, 0), QColor(255, 255, 255), QColor(255, 0, 0), QColor(0, 255, 0),
		QColor(0, 0, 255), QColor(255, 255, 0), QColor(0, 255, 255), QColor(255, 0, 255),
		QColor(128, 128, 128), QColor(255, 128, 0), QColor(128, 0, 128), QColor(0, 128, 128),
	};
	for (const QColor &color : palette) {
		auto *swatch = new QPushButton(this);
		swatch->setObjectName(QString("pictEditorColor_%1").arg(color.name().mid(1)));
		swatch->setFixedSize(16, 16);
		swatch->setFlat(true);
		swatch->setStyleSheet(QString("background:%1; border:1px solid #808080;").arg(color.name()));
		QObject::connect(swatch, &QPushButton::clicked, this, [this, color] {
			m_canvas->setColor(color);
		});
		colors->addWidget(swatch);
	}
	auto *custom = new QPushButton("Color…", this);
	custom->setObjectName("pictEditorColorCustom");
	QObject::connect(custom, &QPushButton::clicked, this, [this] {
		const QColor color = QColorDialog::getColor(m_canvas->color(), this, "Color");
		if (color.isValid()) m_canvas->setColor(color);
	});
	colors->addWidget(custom);
	colors->addStretch(1);
	layout->addLayout(colors);

	auto *scroll = new QScrollArea(this);
	scroll->setWidget(canvas);
	scroll->setMinimumSize(std::min(image.width() + 4, 420), std::min(image.height() + 4, 320));
	layout->addWidget(scroll, 1);

	auto *actions = new QHBoxLayout;
	const auto addAction = [&](const char *text, const char *name) {
		auto *button = new QPushButton(QString::fromLatin1(text), this);
		button->setObjectName(name);
		actions->addWidget(button);
		return button;
	};
	auto *importButton = addAction("Import…", "pictEditorImport");
	QObject::connect(importButton, &QPushButton::clicked, this, [this] {
		const QString path = QFileDialog::getOpenFileName(this, "Import Picture",
			QString(), "Pictures (*.pict *.pct *.png *.jpg *.jpeg *.bmp *.gif *.tif *.tiff);;All files (*)");
		if (path.isEmpty()) return;
		QString error;
		if (!importImage(path, &error)) {
			if (m_status) m_status->setText("Couldn't import: " + error);
		}
	});
	auto *exportButton = addAction("Export…", "pictEditorExport");
	QObject::connect(exportButton, &QPushButton::clicked, this, [this] {
		const QString path = QFileDialog::getSaveFileName(this, "Export Picture",
			QString(), "PICT files (*.pict *.pct);;PNG image (*.png);;All files (*)");
		if (path.isEmpty()) return;
		QString error;
		if (!exportImage(path, &error)) {
			if (m_status) m_status->setText("Couldn't export: " + error);
		}
	});
	auto *resizeButton = addAction("Resize…", "pictEditorResize");
	QObject::connect(resizeButton, &QPushButton::clicked, this, [this] {
		const QSize current = m_canvas->image().size();
		QDialog dialog(this);
		dialog.setObjectName("pictResizeDialog");
		dialog.setWindowTitle("Scale Picture");
		auto *form = new QFormLayout(&dialog);
		auto *widthBox = new QSpinBox(&dialog);
		widthBox->setObjectName("pictResizeWidth");
		widthBox->setRange(1, 4096);
		widthBox->setValue(current.width());
		auto *heightBox = new QSpinBox(&dialog);
		heightBox->setObjectName("pictResizeHeight");
		heightBox->setRange(1, 4096);
		heightBox->setValue(current.height());
		auto *aspect = new QCheckBox("Keep proportions", &dialog);
		aspect->setObjectName("pictResizeAspect");
		aspect->setChecked(true);
		QObject::connect(widthBox, &QSpinBox::valueChanged, &dialog, [=](int w) {
			if (!aspect->isChecked() || current.width() <= 0) return;
			QSignalBlocker block(heightBox);
			heightBox->setValue(std::max(1, int(std::lround(double(w) * current.height() / current.width()))));
		});
		QObject::connect(heightBox, &QSpinBox::valueChanged, &dialog, [=](int h) {
			if (!aspect->isChecked() || current.height() <= 0) return;
			QSignalBlocker block(widthBox);
			widthBox->setValue(std::max(1, int(std::lround(double(h) * current.width() / current.height()))));
		});
		form->addRow("Width:", widthBox);
		form->addRow("Height:", heightBox);
		form->addRow(aspect);
		auto *buttons = new QHBoxLayout;
		buttons->addStretch(1);
		auto *cancel = new QPushButton("Cancel", &dialog);
		cancel->setObjectName("pictResizeCancel");
		auto *ok = new QPushButton("OK", &dialog);
		ok->setObjectName("pictResizeOk");
		ok->setDefault(true);
		buttons->addWidget(cancel);
		buttons->addWidget(ok);
		form->addRow(buttons);
		QObject::connect(cancel, &QPushButton::clicked, &dialog, &QDialog::reject);
		QObject::connect(ok, &QPushButton::clicked, &dialog, &QDialog::accept);
		if (dialog.exec() != QDialog::Accepted) return;
		scaleImage(widthBox->value(), heightBox->value());
		updateStatus("Scaled.");
	});
	auto *cropButton = addAction("Crop", "pictEditorCrop");
	QObject::connect(cropButton, &QPushButton::clicked, this, [this] {
		if (cropSelection()) updateStatus("Cropped.");
		else if (m_status) m_status->setText("Select an area first.");
	});
	auto *clearButton = addAction("Clear", "pictEditorClear");
	QObject::connect(clearButton, &QPushButton::clicked, this, [this] {
		if (clearSelection()) updateStatus("Cleared.");
		else if (m_status) m_status->setText("Select an area first.");
	});
	actions->addStretch(1);
	layout->addLayout(actions);

	auto *bottom = new QHBoxLayout;
	auto *undoButton = new QPushButton("Undo", this);
	undoButton->setObjectName("pictEditorUndo");
	QObject::connect(undoButton, &QPushButton::clicked, this, [this] { m_canvas->undo(); });
	bottom->addWidget(undoButton);
	auto *saveButton = new QPushButton("Save", this);
	saveButton->setObjectName("pictEditorSave");
	QObject::connect(saveButton, &QPushButton::clicked, this, [this] { save(); });
	bottom->addWidget(saveButton);
	auto *closeButton = new QPushButton("Close", this);
	closeButton->setObjectName("pictEditorClose");
	QObject::connect(closeButton, &QPushButton::clicked, this, [this] { close(); });
	bottom->addWidget(closeButton);
	m_status = new QLabel(QString("%1 x %2").arg(image.width()).arg(image.height()), this);
	m_status->setObjectName("pictEditorStatus");
	bottom->addWidget(m_status, 1);
	layout->addLayout(bottom);
}

QImage PictEditorWindow::image() const {
	return m_canvas ? m_canvas->image() : QImage();
}

QWidget *PictEditorWindow::canvasWidget() const {
	return m_canvas;
}

void PictEditorWindow::updateStatus(const QString &note) {
	if (!m_status || !m_canvas) return;
	const QSize size = m_canvas->image().size();
	QString text = QString("%1 x %2").arg(size.width()).arg(size.height());
	if (!note.isEmpty()) text += " — " + note;
	m_status->setText(text);
}

bool PictEditorWindow::importImage(const QString &path, QString *error) {
	QString loadError;
	const QImage loaded = loadPictureFile(path, &loadError);
	if (loaded.isNull()) {
		if (error) *error = loadError.isEmpty() ? QString("The picture couldn't be opened.") : loadError;
		return false;
	}
	m_canvas->setImage(loaded);
	updateStatus("Imported.");
	return true;
}

bool PictEditorWindow::exportImage(const QString &path, QString *error) {
	const QImage current = image();
	if (current.isNull()) {
		if (error) *error = "There is no picture to export.";
		return false;
	}
	const QString suffix = QFileInfo(path).suffix().toLower();
	if (suffix.isEmpty() || suffix == "pict" || suffix == "pct") {
		const QByteArray data = encodePict(current, true);
		if (data.isEmpty()) {
			if (error) *error = "The picture is empty or too large.";
			return false;
		}
		QSaveFile file(path);
		if (!file.open(QIODevice::WriteOnly) || file.write(data) != data.size()
				|| !file.commit()) {
			if (error) *error = file.errorString();
			return false;
		}
	} else {
		const QByteArray format = suffix.toUpper().toLatin1();
		if (!current.save(path, format.constData())) {
			if (error) *error = "This image format can't be written.";
			return false;
		}
	}
	updateStatus("Exported.");
	return true;
}

void PictEditorWindow::scaleImage(int width, int height) {
	if (!m_canvas) return;
	m_canvas->scaleImage(width, height);
	updateStatus();
}

bool PictEditorWindow::cropImage(const QRect &rect) {
	if (!m_canvas || !m_canvas->cropImage(rect)) return false;
	updateStatus();
	return true;
}

bool PictEditorWindow::cropSelection() {
	if (!m_canvas || !m_canvas->cropSelection()) return false;
	updateStatus();
	return true;
}

bool PictEditorWindow::clearSelection() {
	if (!m_canvas || !m_canvas->clearSelection()) return false;
	updateStatus();
	return true;
}

void PictEditorWindow::save() {
	if (!saveCallback) {
		if (m_status) m_status->setText("This picture can't be saved.");
		return;
	}
	QString error;
	if (saveCallback(image(), error)) {
		if (m_status) m_status->setText("Saved.");
	} else {
		if (m_status) m_status->setText("Couldn't save: " + error);
	}
}
