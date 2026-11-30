#include "palettes.h"

#include "zaccardwindow.h"

#include <QApplication>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPlainTextEdit>
#include <QPushButton>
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

} // namespace

ToolsPalette *ToolsPalette::instance() {
	static ToolsPalette *palette = new ToolsPalette();
	return palette;
}

ToolsPalette::ToolsPalette() : QWidget(nullptr, Qt::Tool) {
	setWindowTitle("Tools");
	setFixedSize(sizeHint());
}

QSize ToolsPalette::sizeHint() const {
	return QSize(3 * kCellW + 1, 6 * kCellH + 1);
}

void ToolsPalette::paintEvent(QPaintEvent *) {
	QPainter p(this);
	p.fillRect(rect(), Qt::white);
	const Tool tool = ZacCardWindow::tool();
	for (int i = 0; i < 18; i++) {
		const QRect cell((i % 3) * kCellW, (i / 3) * kCellH, kCellW, kCellH);
		p.setPen(Qt::black);
		p.drawRect(cell);
		drawTool(p, i, cell);
		if (i >= 3) {
			/* paint tools: not available yet, and shown that way */
			p.fillRect(cell.adjusted(1, 1, 0, 0), QBrush(Qt::white, Qt::Dense4Pattern));
		} else if (int(tool) == i) {
			p.setCompositionMode(QPainter::RasterOp_SourceXorDestination);
			p.fillRect(cell.adjusted(1, 1, 0, 0), Qt::white);
			p.setCompositionMode(QPainter::CompositionMode_SourceOver);
		}
	}
}

void ToolsPalette::mousePressEvent(QMouseEvent *e) {
	const QPoint pos = e->position().toPoint();
	const int i = (pos.y() / kCellH) * 3 + pos.x() / kCellW;
	if (i < 0 || i >= 3) {
		QApplication::beep();
		return;
	}
	ZacCardWindow::setTool(Tool(i));
	setToolTip(kToolNames[i]);
	update();
}

/* ---- Info dialogs ---- */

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
