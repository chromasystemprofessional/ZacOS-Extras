#include "platinum.h"

#include <QApplication>
#include <QDate>
#include <QFontDatabase>
#include <QIcon>
#include <QLocale>
#include <QPainter>
#include <QPixmap>
#include <QPolygon>
#include <QSet>
#include <QString>
#include <QStyleFactory>

#include <functional>

namespace organizer {
namespace {

const QColor Ink(0, 0, 0);
const QColor Paper(255, 255, 255);
const QColor Beige(216, 208, 184);
const QColor BeigeLight(236, 230, 210);
const QColor Blue(40, 78, 158);
const QColor Teal(24, 116, 104);
const QColor Red(176, 48, 44);
const QColor Green(48, 124, 64);
const QColor Yellow(214, 168, 40);
const QColor Grey(128, 128, 128);

QPixmap canvas(int size)
{
	QPixmap pixmap(size, size);
	pixmap.fill(Qt::transparent);
	return pixmap;
}

void outlineRect(QPainter &painter, const QRect &rect, const QColor &fill)
{
	painter.fillRect(rect, fill);
	painter.setPen(Ink);
	painter.drawRect(rect.adjusted(0, 0, -1, -1));
}

QIcon makeIcon(const std::function<void(QPainter &, int)> &draw, int size = 32)
{
	QIcon icon;
	for (int px : { 32, 16 }) {
		QPixmap pixmap = canvas(px);
		QPainter painter(&pixmap);
		painter.setRenderHint(QPainter::Antialiasing, false);
		if (px != size) {
			painter.scale(px / qreal(size), px / qreal(size));
		}
		draw(painter, size);
		painter.end();
		icon.addPixmap(pixmap);
	}
	return icon;
}

void drawCalendar(QPainter &p, int size)
{
	const int x = size == 32 ? 5 : 4;
	const int y = size == 32 ? 3 : 2;
	const int w = size == 32 ? 22 : 24;
	const int h = size == 32 ? 25 : 27;
	outlineRect(p, QRect(x, y, w, h), Paper);
	p.fillRect(QRect(x + 1, y + 1, w - 2, 5), Red);
	p.fillRect(QRect(x + 1, y + 7, w - 2, 1), Ink);
	for (int row = 0; row < 3; row++) {
		for (int col = 0; col < 4; col++) {
			const int gx = x + 3 + col * 5;
			const int gy = y + 9 + row * 5;
			p.fillRect(QRect(gx, gy, 4, 4), (row + col) % 3 == 0 ? Blue : BeigeLight);
			p.setPen(QColor(160, 160, 160));
			p.drawRect(QRect(gx, gy, 4, 4));
		}
	}
	p.setPen(Ink);
	p.drawLine(x + 2, y - 1, x + 2, y + 2);
	p.drawLine(x + w - 3, y - 1, x + w - 3, y + 2);
}

void drawContacts(QPainter &p, int size)
{
	const int x = size == 32 ? 6 : 5;
	const int y = size == 32 ? 3 : 2;
	const int w = size == 32 ? 20 : 22;
	const int h = size == 32 ? 25 : 27;
	outlineRect(p, QRect(x, y, w, h), BeigeLight);
	p.fillRect(QRect(x + 1, y + 1, w - 2, 5), Teal);
	p.fillRect(QRect(x + 1, y + 6, w - 2, 1), Ink);
	p.setBrush(QColor(232, 212, 176));
	p.setPen(Ink);
	p.drawEllipse(QPoint(x + w / 2, y + 12), 3, 3);
	p.setBrush(QColor(60, 100, 150));
	p.drawEllipse(QPoint(x + w / 2, y + 21), 6, 5);
	p.setBrush(Qt::NoBrush);
	p.fillRect(QRect(x + 3, y + 8, 4, 1), Grey);
	p.fillRect(QRect(x + w - 7, y + 8, 4, 1), Grey);
}

void drawTasks(QPainter &p, int size)
{
	const int x = size == 32 ? 7 : 6;
	const int y = size == 32 ? 3 : 2;
	const int w = size == 32 ? 18 : 20;
	const int h = size == 32 ? 26 : 28;
	outlineRect(p, QRect(x, y, w, h), Paper);
	p.fillRect(QRect(x + 5, y - 2, w - 10, 5), Grey);
	p.setPen(Ink);
	p.drawRect(QRect(x + 5, y - 2, w - 10, 5));
	p.setPen(Green);
	p.drawLine(x + 4, y + 8, x + 6, y + 11);
	p.drawLine(x + 6, y + 11, x + 10, y + 6);
	p.drawLine(x + 4, y + 15, x + 6, y + 18);
	p.drawLine(x + 6, y + 18, x + 10, y + 13);
	p.setPen(Grey);
	p.fillRect(QRect(x + 12, y + 8, w - 14, 1), Grey);
	p.fillRect(QRect(x + 12, y + 15, w - 14, 1), Grey);
	p.fillRect(QRect(x + 4, y + 22, w - 8, 1), Beige);
}

void drawNotes(QPainter &p, int size)
{
	const int x = size == 32 ? 6 : 5;
	const int y = size == 32 ? 3 : 2;
	const int w = size == 32 ? 20 : 22;
	const int h = size == 32 ? 25 : 27;
	outlineRect(p, QRect(x, y, w, h), QColor(246, 238, 190));
	p.fillRect(QRect(x + 1, y + 1, 4, h - 2), QColor(222, 194, 112));
	p.setPen(QColor(186, 72, 60));
	p.drawLine(x + 6, y + 2, x + 6, y + h - 3);
	p.setPen(QColor(96, 96, 96));
	for (int i = 0; i < 4; i++) {
		p.drawLine(x + 8, y + 7 + i * 4, x + w - 4, y + 7 + i * 4);
	}
}

} // namespace

QFont uiFont(int pixelSize, bool bold)
{
	const QStringList familyList = QFontDatabase::families();
	QSet<QString> families;
	for (const QString &family : familyList) {
		families.insert(family);
	}
	QFont font;
	for (const QString &name : { QStringLiteral("ZacOS 9 System"), QStringLiteral("Chicago"),
		     QStringLiteral("Geneva"), QStringLiteral("Helvetica") }) {
		if (families.contains(name)) {
			font = QFont(name);
			break;
		}
	}
	if (font.family().isEmpty()) {
		font = QFont(QStringLiteral("Sans Serif"));
	}
	font.setPixelSize(pixelSize);
	font.setBold(bold);
	font.setStyleStrategy(QFont::NoAntialias);
	return font;
}

void applyZacosLook(QApplication &app)
{
	if (QStyleFactory::keys().contains(QStringLiteral("zacos9"), Qt::CaseInsensitive)) {
		app.setStyle(QStyleFactory::create(QStringLiteral("zacos9")));
	}
	app.setFont(uiFont(12));
}

QIcon applicationIcon()
{
	return makeIcon([](QPainter &p, int) {
		outlineRect(p, QRect(5, 3, 22, 26), Beige);
		p.fillRect(QRect(7, 5, 18, 3), Teal);
		outlineRect(p, QRect(7, 9, 18, 18), Paper);
		p.fillRect(QRect(9, 11, 14, 3), Blue);
		for (int i = 0; i < 3; i++) {
			p.fillRect(QRect(9, 16 + i * 4, 14, 1), QColor(180, 180, 180));
		}
		p.fillRect(QRect(27, 5, 3, 4), Red);
		p.fillRect(QRect(27, 10, 3, 4), Green);
		p.fillRect(QRect(27, 15, 3, 4), Blue);
		p.fillRect(QRect(27, 20, 3, 4), Yellow);
		p.setPen(Ink);
		p.drawRect(QRect(27, 5, 3, 4));
		p.drawRect(QRect(27, 10, 3, 4));
		p.drawRect(QRect(27, 15, 3, 4));
		p.drawRect(QRect(27, 20, 3, 4));
	});
}

QIcon moduleIcon(Module module)
{
	switch (module) {
	case Module::Calendar:
		return makeIcon(drawCalendar);
	case Module::Contacts:
		return makeIcon(drawContacts);
	case Module::Tasks:
		return makeIcon(drawTasks);
	case Module::Notes:
		return makeIcon(drawNotes);
	}
	return QIcon();
}

QIcon arrowIcon(bool left)
{
	return makeIcon([left](QPainter &p, int size) {
		p.setPen(Qt::NoPen);
		p.setBrush(Ink);
		QPolygon triangle;
		if (left) {
			triangle << QPoint(11, 8) << QPoint(4, 15) << QPoint(11, 22);
		} else {
			triangle << QPoint(5, 8) << QPoint(12, 15) << QPoint(5, 22);
		}
		p.drawPolygon(triangle);
		Q_UNUSED(size);
	}, 24);
}

QIcon phoneIcon()
{
	return makeIcon([](QPainter &p, int size) {
		p.setRenderHint(QPainter::Antialiasing, false);
		p.setPen(Ink);
		p.setBrush(Teal);
		p.drawRect(QRect(size == 32 ? 10 : 4, size == 32 ? 4 : 2, 12, 24));
		p.setBrush(Paper);
		p.drawRect(QRect(size == 32 ? 12 : 5, size == 32 ? 7 : 4, 8, 14));
		p.setBrush(Ink);
		p.drawRect(QRect(size == 32 ? 14 : 6, size == 32 ? 23 : 22, 4, 2));
	});
}

QColor eventColor(const QPalette &palette, bool phone, bool google)
{
	if (phone) {
		return Teal;
	}
	if (google) {
		return QColor(107, 79, 181); /* Google events: violet */
	}
	QColor color = palette.color(QPalette::Highlight);
	if (!color.isValid() || color.lightness() > 220) {
		color = Blue;
	}
	return color;
}

QColor eventTextColor(bool phone)
{
	return phone ? QColor(255, 255, 255) : QColor(255, 255, 255);
}

QString longDate(const QDate &date)
{
	return QLocale().toString(date, QStringLiteral("dddd, MMMM d, yyyy"));
}

QString monthTitle(const QDate &date)
{
	return QLocale().toString(date, QStringLiteral("MMMM yyyy"));
}

QString weekTitle(const QDate &date)
{
	const int first = int(QLocale().firstDayOfWeek());
	const int offset = (date.dayOfWeek() - first + 7) % 7;
	const QDate start = date.addDays(-offset);
	const QDate end = start.addDays(6);
	if (start.month() == end.month()) {
		return QStringLiteral("%1 %2–%3, %4").arg(QLocale().monthName(start.month()),
			QString::number(start.day()), QString::number(end.day()),
			QString::number(start.year()));
	}
	if (start.year() == end.year()) {
		return QStringLiteral("%1 %2 – %3 %4, %5")
			.arg(QLocale().monthName(start.month(), QLocale::ShortFormat))
			.arg(start.day())
			.arg(QLocale().monthName(end.month(), QLocale::ShortFormat))
			.arg(end.day())
			.arg(start.year());
	}
	return QStringLiteral("%1 %2, %3 – %4 %5, %6")
		.arg(QLocale().monthName(start.month(), QLocale::ShortFormat))
		.arg(start.day()).arg(start.year())
		.arg(QLocale().monthName(end.month(), QLocale::ShortFormat))
		.arg(end.day()).arg(end.year());
}

QString dayTitle(const QDate &date)
{
	return longDate(date);
}

QString shortDayName(int dayOfWeek)
{
	return QLocale().dayName(dayOfWeek, QLocale::ShortFormat);
}

} // namespace organizer
