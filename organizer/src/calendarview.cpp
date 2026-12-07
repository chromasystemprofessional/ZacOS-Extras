#include "calendarview.h"

#include "ical.h"
#include "platinum.h"

#include <QFontMetrics>
#include <QLocale>
#include <QMouseEvent>
#include <QPainter>
#include <QResizeEvent>
#include <QSignalBlocker>
#include <QTime>
#include <QWheelEvent>

#include <algorithm>

namespace organizer {
namespace {

const int MonthHeader = 22;
const int TimeHeader = 38;
const int Gutter = 46;
const int DayHourHeight = 34;
const int WeekHourHeight = 24;

QString hourLabel(int hour)
{
	const int shown = hour % 12 == 0 ? 12 : hour % 12;
	return QStringLiteral("%1 %2").arg(shown).arg(hour < 12 ? QStringLiteral("AM") : QStringLiteral("PM"));
}

bool overlapsDay(const Occurrence &occurrence, const QDate &date)
{
	const QDateTime start(date, QTime(0, 0));
	const QDateTime end(date.addDays(1), QTime(0, 0));
	return occurrence.start < end && occurrence.end > start;
}

} // namespace

CalendarView::CalendarView(QWidget *parent)
	: QWidget(parent)
	, m_date(QDate::currentDate())
{
	setFocusPolicy(Qt::StrongFocus);
	setMouseTracking(true);
	setAttribute(Qt::WA_OpaquePaintEvent);
	m_scroll = new QScrollBar(Qt::Vertical, this);
	m_scroll->hide();
	QObject::connect(m_scroll, &QScrollBar::valueChanged, this, [this](int) { update(); });
}

void CalendarView::setEvents(const QList<Event> &events)
{
	m_events = events;
	update();
}

void CalendarView::setDate(const QDate &date)
{
	if (date.isValid()) {
		m_date = date;
		update();
	}
}

void CalendarView::setMode(Mode mode)
{
	if (m_mode == mode) {
		return;
	}
	m_mode = mode;
	m_scrolledToMorning = false;
	m_scroll->setVisible(mode != Mode::Month);
	update();
}

void CalendarView::scrollToMorning()
{
	if (m_mode != Mode::Month) {
		m_scrolledToMorning = false;
		update();
	}
}

QSize CalendarView::sizeHint() const
{
	return QSize(760, 480);
}

int CalendarView::firstDayOffset(const QDate &date) const
{
	const int first = int(QLocale().firstDayOfWeek());
	return (date.dayOfWeek() - first + 7) % 7;
}

QRect CalendarView::monthCell(int row, int column) const
{
	const int margin = 4;
	const int width = contentWidth() - margin * 2;
	const int cellWidth = qMax(1, width / 7);
	const int top = MonthHeader;
	const int cellHeight = qMax(1, (height() - top - margin) / 6);
	return QRect(margin + column * cellWidth, top + row * cellHeight, cellWidth, cellHeight);
}

int CalendarView::contentWidth() const
{
	return width() - (m_mode == Mode::Month ? 0 : 16);
}

void CalendarView::paintEvent(QPaintEvent *)
{
	QPainter painter(this);
	painter.setRenderHint(QPainter::Antialiasing, false);
	painter.fillRect(rect(), palette().color(QPalette::Base));
	m_hits.clear();

	if (m_mode == Mode::Month) {
		paintMonth(painter);
	} else {
		paintTimeView(painter, m_mode == Mode::Day ? 1 : 7);
	}
}

void CalendarView::paintMonth(QPainter &painter)
{
	painter.setClipRect(0, 0, contentWidth(), height());
	const QDate monthStart(m_date.year(), m_date.month(), 1);
	const QDate gridStart = monthStart.addDays(-firstDayOffset(monthStart));
	const QList<Occurrence> occurrences = occurrencesInRange(m_events, gridStart,
		gridStart.addDays(41));

	/* Weekday names. */
	painter.fillRect(QRect(0, 0, contentWidth(), MonthHeader), palette().color(QPalette::Window));
	painter.setPen(palette().color(QPalette::Mid));
	painter.drawLine(0, MonthHeader - 1, contentWidth(), MonthHeader - 1);
	painter.setFont(uiFont(10, true));
	for (int column = 0; column < 7; column++) {
		const QRect cell = monthCell(0, column);
		const QDate day = gridStart.addDays(column);
		painter.setPen(day.dayOfWeek() == 7 ? QColor(150, 40, 36)
						   : palette().color(QPalette::WindowText));
		painter.drawText(QRect(cell.x(), 0, cell.width(), MonthHeader - 1),
			Qt::AlignCenter, shortDayName(day.dayOfWeek()));
	}

	const QColor accent = palette().color(QPalette::Highlight);
	const QDate today = QDate::currentDate();
	const QFont dayFont = uiFont(11);
	const QFont boldDayFont = uiFont(11, true);

	for (int row = 0; row < 6; row++) {
		for (int column = 0; column < 7; column++) {
			const QDate date = gridStart.addDays(row * 7 + column);
			const QRect cell = monthCell(row, column);
			const bool otherMonth = date.month() != m_date.month();
			painter.fillRect(cell, otherMonth ? palette().color(QPalette::Window)
							 : palette().color(QPalette::Base));

			painter.setPen(palette().color(QPalette::Mid));
			painter.drawLine(cell.left(), cell.top(), cell.left(), cell.bottom());
			painter.drawLine(cell.left(), cell.top(), cell.right(), cell.top());
			if (row == 5) {
				painter.drawLine(cell.left(), cell.bottom(), cell.right(), cell.bottom());
			}
			if (column == 6) {
				painter.drawLine(cell.right(), cell.top(), cell.right(), cell.bottom());
			}

			const bool isToday = date == today;
			const bool isSelected = date == m_date;
			if (isSelected) {
				painter.setPen(QPen(accent, 2));
				painter.drawRect(cell.adjusted(1, 1, -2, -2));
			} else if (isToday) {
				painter.fillRect(QRect(cell.left() + 1, cell.top() + 1, cell.width() - 2, 2), accent);
			}

			QList<const Occurrence *> dayEvents;
			for (const Occurrence &occurrence : occurrences) {
				if (overlapsDay(occurrence, date)) {
					dayEvents.append(&occurrence);
				}
			}
			std::sort(dayEvents.begin(), dayEvents.end(), [](const Occurrence *a, const Occurrence *b) {
				if (a->allDay != b->allDay) {
					return a->allDay;
				}
				return a->start < b->start;
			});

			const int numberWidth = 22;
			if (isToday) {
				painter.fillRect(QRect(cell.left() + 3, cell.top() + 3, 19, 14), accent);
				painter.setFont(boldDayFont);
				painter.setPen(Qt::white);
			} else {
				painter.setFont(boldDayFont);
				painter.setPen(otherMonth ? palette().color(QPalette::Disabled, QPalette::WindowText)
							  : palette().color(QPalette::WindowText));
			}
			painter.drawText(QRect(cell.left() + 3, cell.top() + 2, numberWidth, 16),
				Qt::AlignLeft | Qt::AlignVCenter, QString::number(date.day()));

			const int available = qMax(0, (cell.height() - 20) / 13);
			const int chips = qMin(available, dayEvents.size());
			const QFont chipFont = uiFont(9);
			for (int i = 0; i < chips; i++) {
				const Occurrence *occurrence = dayEvents.at(i);
				const Event &event = m_events.at(occurrence->eventIndex);
				QRect bar(cell.left() + 2, cell.top() + 18 + i * 13, cell.width() - 4, 11);
				const QColor color = eventColor(palette(), event.phone, event.google);
				painter.fillRect(bar, color);
				painter.setPen(color.darker(150));
				painter.drawRect(bar.adjusted(0, 0, -1, -1));
				painter.setFont(chipFont);
				painter.setPen(eventTextColor(event.phone));
				const QString text = QFontMetrics(chipFont).elidedText(event.summary,
					Qt::ElideRight, bar.width() - 4);
				painter.drawText(bar.adjusted(2, 0, -2, 0), Qt::AlignLeft | Qt::AlignVCenter, text);
				m_hits.append({ bar, occurrence->eventIndex, occurrence->allDay });
			}
			if (dayEvents.size() > chips && available > 0) {
				painter.setFont(uiFont(9));
				painter.setPen(palette().color(QPalette::WindowText));
				painter.drawText(QRect(cell.left() + 3, cell.top() + 18 + chips * 13,
					cell.width() - 6, 11), Qt::AlignLeft | Qt::AlignVCenter,
					QStringLiteral("+%1 more").arg(dayEvents.size() - chips));
			}
		}
	}
}

void CalendarView::paintTimeView(QPainter &painter, int days)
{
	painter.setClipRect(0, 0, contentWidth(), height());
	const int first = int(QLocale().firstDayOfWeek());
	const int offset = (m_date.dayOfWeek() - first + 7) % 7;
	const QDate start = days == 1 ? m_date : m_date.addDays(-offset);
	const QDate end = start.addDays(days - 1);
	const int colWidth = qMax(1, (contentWidth() - Gutter) / days);
	const int hourHeight = days == 1 ? DayHourHeight : WeekHourHeight;
	const QList<Occurrence> occurrences = occurrencesInRange(m_events, start, end);

	/* Day headers. */
	painter.fillRect(QRect(0, 0, contentWidth(), TimeHeader), palette().color(QPalette::Window));
	painter.setPen(palette().color(QPalette::Mid));
	painter.drawLine(0, TimeHeader - 1, contentWidth(), TimeHeader - 1);
	for (int day = 0; day < days; day++) {
		const QDate date = start.addDays(day);
		const int x = Gutter + day * colWidth;
		if (date == QDate::currentDate()) {
			painter.fillRect(QRect(x + 1, 1, colWidth - 2, 2),
				palette().color(QPalette::Highlight));
		}
		painter.setFont(uiFont(10, true));
		painter.setPen(date.dayOfWeek() == 7 ? QColor(150, 40, 36)
						     : palette().color(QPalette::WindowText));
		painter.drawText(QRect(x, 3, colWidth, 15), Qt::AlignCenter,
			shortDayName(date.dayOfWeek()));
		painter.setFont(uiFont(days == 1 ? 12 : 11, date == QDate::currentDate()));
		painter.setPen(palette().color(QPalette::WindowText));
		painter.drawText(QRect(x, 17, colWidth, 17), Qt::AlignCenter,
			QString::number(date.day()));
		if (day > 0) {
			painter.setPen(palette().color(QPalette::Mid));
			painter.drawLine(x, 2, x, TimeHeader - 1);
		}
	}

	const int allDayHeight = 22;
	paintAllDayRow(painter, occurrences, start, days, TimeHeader, allDayHeight);
	const int gridTop = TimeHeader + allDayHeight;
	const int contentHeight = 24 * hourHeight;
	const int gridHeight = qMax(1, height() - gridTop - 1);
	updateScroll(contentHeight, gridHeight);
	if (!m_scrolledToMorning) {
		QSignalBlocker blocker(m_scroll);
		m_scroll->setValue(qMin(8 * hourHeight, m_scroll->maximum()));
		m_scrolledToMorning = true;
	}
	const int scroll = m_scroll->value();

	/* Everything from here down is clipped to the scrolling grid; otherwise an
	 * hour label can land on the all-day row when the view is scrolled. */
	painter.save();
	painter.setClipRect(0, gridTop, contentWidth(), gridHeight);

	/* The time gutter and its lines. */
	painter.fillRect(QRect(0, gridTop, Gutter, gridHeight), palette().color(QPalette::Window));
	painter.setFont(uiFont(9));
	for (int hour = 0; hour < 24; hour++) {
		const int y = gridTop + hour * hourHeight - scroll;
		if (y + hourHeight < gridTop || y > height()) {
			continue;
		}
		painter.setPen(palette().color(QPalette::WindowText));
		painter.drawText(QRect(2, y + 1, Gutter - 5, 12),
			Qt::AlignRight | Qt::AlignTop, hourLabel(hour));
		painter.setPen(palette().color(QPalette::Mid));
		painter.drawLine(Gutter, y, contentWidth(), y);
		painter.setPen(QColor(210, 210, 210));
		const int half = y + hourHeight / 2;
		if (half >= gridTop && half <= height()) {
			painter.drawLine(Gutter, half, contentWidth(), half);
		}
	}
	painter.setPen(palette().color(QPalette::Mid));
	painter.drawLine(Gutter, gridTop, Gutter, height());

	/* Vertical day separators. */
	for (int day = 1; day < days; day++) {
		const int x = Gutter + day * colWidth;
		painter.setPen(palette().color(QPalette::Mid));
		painter.drawLine(x, gridTop, x, height());
	}

	/* Timed appointments, clipped to each day and split into lanes where
	 * they overlap. */
	const QFont blockFont = uiFont(9);
	const QFont boldBlockFont = uiFont(9, true);
	for (int day = 0; day < days; day++) {
		const QDate date = start.addDays(day);
		struct Block {
			const Occurrence *occurrence;
			int startMinute;
			int endMinute;
			int lane = 0;
		};
		QList<Block> blocks;
		for (const Occurrence &occurrence : occurrences) {
			if (occurrence.allDay || !overlapsDay(occurrence, date)) {
				continue;
			}
			const QDateTime dayStart(date, QTime(0, 0));
			const QDateTime dayEnd(date.addDays(1), QTime(0, 0));
			const QDateTime clippedStart = occurrence.start < dayStart ? dayStart : occurrence.start;
			const QDateTime clippedEnd = occurrence.end > dayEnd ? dayEnd : occurrence.end;
			const int startMinute = clippedStart.time().hour() * 60 + clippedStart.time().minute();
			int endMinute = clippedEnd.time().hour() * 60 + clippedEnd.time().minute();
			if (clippedEnd == dayEnd) {
				endMinute = 24 * 60;
			}
			if (endMinute <= startMinute) {
				endMinute = startMinute + 30;
			}
			blocks.append({ &occurrence, startMinute, endMinute, 0 });
		}
		std::sort(blocks.begin(), blocks.end(), [](const Block &a, const Block &b) {
			return a.startMinute < b.startMinute;
		});
		QList<int> laneEnds;
		for (Block &block : blocks) {
			int lane = 0;
			for (; lane < laneEnds.size(); lane++) {
				if (laneEnds.at(lane) <= block.startMinute) {
					break;
				}
			}
			if (lane == laneEnds.size()) {
				laneEnds.append(block.endMinute);
			} else {
				laneEnds[lane] = block.endMinute;
			}
			block.lane = lane;
		}
		const int laneCount = qMax(1, laneEnds.size());
		for (const Block &block : blocks) {
			const Occurrence &occurrence = *block.occurrence;
			const Event &event = m_events.at(occurrence.eventIndex);
			const int x = Gutter + day * colWidth + block.lane * (colWidth / laneCount);
			const int width = qMax(10, colWidth / laneCount - 1);
			const int y = gridTop + block.startMinute * hourHeight / 60 - scroll + 1;
			const int h = qMax(13, (block.endMinute - block.startMinute) * hourHeight / 60 - 2);
			QRect rect(x + 1, y, width - 1, h);
			if (rect.bottom() < gridTop || rect.top() > height()) {
				continue;
			}
			painter.save();
			painter.setClipRect(Gutter, gridTop, contentWidth() - Gutter, gridHeight);
			painter.setFont(boldBlockFont);
			painter.setPen(eventTextColor(event.phone));
			painter.fillRect(rect, eventColor(palette(), event.phone, event.google));
			painter.setPen(eventColor(palette(), event.phone, event.google).darker(150));
			painter.drawRect(rect.adjusted(0, 0, -1, -1));
			const QString time = occurrence.allDay ? QString()
				: QLocale().toString(occurrence.start.time(), QLocale::ShortFormat);
			QString text = event.summary;
			if (h >= 28 && !time.isEmpty()) {
				text += QStringLiteral("\n") + time;
			}
			painter.setFont(blockFont);
			painter.drawText(rect.adjusted(3, 1, -3, -1),
				Qt::AlignLeft | Qt::AlignTop | Qt::TextWordWrap, text);
			painter.restore();
			m_hits.append({ rect, occurrence.eventIndex, false });
		}
	}

	/* Now line. */
	const QDate today = QDate::currentDate();
	if (today >= start && today <= end) {
		const int day = start.daysTo(today);
		const int x = Gutter + day * colWidth;
		const QTime now = QTime::currentTime();
		const int y = gridTop + (now.hour() * 60 + now.minute()) * hourHeight / 60 - scroll;
		if (y >= gridTop && y <= height()) {
			painter.setPen(QPen(QColor(190, 40, 36), 1));
			painter.drawLine(x + 1, y, x + colWidth - 1, y);
		}
	}
	painter.restore();
}

void CalendarView::paintAllDayRow(QPainter &painter, const QList<Occurrence> &occurrences,
	const QDate &first, int days, int top, int height)
{
	const int colWidth = qMax(1, (contentWidth() - Gutter) / days);
	painter.fillRect(QRect(0, top, contentWidth(), height), palette().color(QPalette::Window));
	painter.setPen(palette().color(QPalette::Mid));
	painter.drawLine(0, top + height - 1, contentWidth(), top + height - 1);
	painter.setFont(uiFont(9));
	painter.setPen(palette().color(QPalette::WindowText));
	painter.drawText(QRect(2, top, Gutter - 5, height - 2),
		Qt::AlignRight | Qt::AlignVCenter, QStringLiteral("all-day"));
	for (int day = 0; day < days; day++) {
		const QDate date = first.addDays(day);
		const int x = Gutter + day * colWidth;
		int shown = 0;
		int total = 0;
		for (const Occurrence &occurrence : occurrences) {
			if (occurrence.allDay && overlapsDay(occurrence, date)) {
				total++;
			}
		}
		for (const Occurrence &occurrence : occurrences) {
			if (!occurrence.allDay || !overlapsDay(occurrence, date)) {
				continue;
			}
			if (shown >= 1) {
				break;
			}
			const Event &event = m_events.at(occurrence.eventIndex);
			QRect bar(x + 1, top + 3, colWidth - 2, height - 7);
			painter.fillRect(bar, eventColor(palette(), event.phone, event.google));
			painter.setPen(eventColor(palette(), event.phone, event.google).darker(150));
			painter.drawRect(bar.adjusted(0, 0, -1, -1));
			painter.setFont(uiFont(9, true));
			painter.setPen(eventTextColor(event.phone));
			const QString text = QFontMetrics(uiFont(9, true)).elidedText(event.summary,
				Qt::ElideRight, bar.width() - 4);
			painter.drawText(bar.adjusted(2, 0, -2, 0), Qt::AlignLeft | Qt::AlignVCenter, text);
			m_hits.append({ bar, occurrence.eventIndex, true });
			shown++;
		}
		if (total > shown) {
			painter.setFont(uiFont(8));
			painter.setPen(palette().color(QPalette::WindowText));
			painter.drawText(QRect(x + 2, top + 3, colWidth - 4, height - 7),
				Qt::AlignRight | Qt::AlignVCenter,
				QStringLiteral("+%1").arg(total - shown));
		}
		if (day > 0) {
			painter.setPen(palette().color(QPalette::Mid));
			painter.drawLine(x, top, x, top + height - 1);
		}
	}
}

void CalendarView::updateScroll(int contentHeight, int pageHeight)
{
	if (m_mode == Mode::Month) {
		m_scroll->hide();
		return;
	}
	m_scroll->show();
	QSignalBlocker blocker(m_scroll);
	const int maximum = qMax(0, contentHeight - pageHeight);
	m_scroll->setRange(0, maximum);
	m_scroll->setPageStep(pageHeight);
	m_scroll->setSingleStep(pageHeight / 12);
	if (m_scroll->value() > maximum) {
		m_scroll->setValue(maximum);
	}
}

const CalendarView::Hit *CalendarView::hitAt(const QPoint &pos) const
{
	for (const Hit &hit : m_hits) {
		if (hit.rect.contains(pos)) {
			return &hit;
		}
	}
	return nullptr;
}

int CalendarView::dateAt(const QPoint &pos, QDate *date) const
{
	if (m_mode == Mode::Month) {
		if (pos.y() < MonthHeader) {
			return 0;
		}
		const QDate monthStart(m_date.year(), m_date.month(), 1);
		const QDate gridStart = monthStart.addDays(-firstDayOffset(monthStart));
		for (int row = 0; row < 6; row++) {
			for (int column = 0; column < 7; column++) {
				if (monthCell(row, column).contains(pos)) {
					*date = gridStart.addDays(row * 7 + column);
					return 1;
				}
			}
		}
		return 0;
	}
	if (pos.x() < Gutter || pos.y() < TimeHeader) {
		return 0;
	}
	const int days = m_mode == Mode::Day ? 1 : 7;
	const int first = int(QLocale().firstDayOfWeek());
	const int offset = (m_date.dayOfWeek() - first + 7) % 7;
	const QDate start = days == 1 ? m_date : m_date.addDays(-offset);
	const int colWidth = qMax(1, (contentWidth() - Gutter) / days);
	const int day = qBound(0, (pos.x() - Gutter) / colWidth, days - 1);
	*date = start.addDays(day);
	return 1;
}

QDateTime CalendarView::timeAt(const QPoint &pos, int days, const QDate &first) const
{
	if (m_mode == Mode::Month) {
		QDate date;
		if (dateAt(pos, &date)) {
			return QDateTime(date, QTime(9, 0));
		}
		return QDateTime();
	}
	const int colWidth = qMax(1, (contentWidth() - Gutter) / days);
	const int day = qBound(0, (pos.x() - Gutter) / colWidth, days - 1);
	const QDate date = first.addDays(day);
	const int gridTop = TimeHeader + 22;
	if (pos.y() < gridTop) {
		return QDateTime(date, QTime(0, 0));
	}
	const int hourHeight = days == 1 ? DayHourHeight : WeekHourHeight;
	const int minute = qBound(0, ((pos.y() - gridTop + m_scroll->value()) * 60) / hourHeight, 1439);
	const int rounded = (minute / 30) * 30;
	return QDateTime(date, QTime(rounded / 60, rounded % 60));
}

void CalendarView::mousePressEvent(QMouseEvent *event)
{
	QDate date;
	if (dateAt(event->pos(), &date)) {
		if (m_mode == Mode::Month) {
			m_date = date;
			update();
		}
		if (dateSelected) {
			dateSelected(date);
		}
	}
	QWidget::mousePressEvent(event);
}

void CalendarView::mouseDoubleClickEvent(QMouseEvent *event)
{
	if (const Hit *hit = hitAt(event->pos())) {
		if (hit->eventIndex >= 0 && hit->eventIndex < m_events.size() && eventActivated) {
			eventActivated(m_events.at(hit->eventIndex));
		}
		return;
	}
	if (m_mode == Mode::Month) {
		QDate date;
		if (dateAt(event->pos(), &date) && createRequested) {
			createRequested(QDateTime(date, QTime(9, 0)), false);
		}
		return;
	}
	const int days = m_mode == Mode::Day ? 1 : 7;
	const int first = int(QLocale().firstDayOfWeek());
	const int offset = (m_date.dayOfWeek() - first + 7) % 7;
	const QDate start = days == 1 ? m_date : m_date.addDays(-offset);
	const QDateTime when = timeAt(event->pos(), days, start);
	if (when.isValid() && createRequested) {
		createRequested(when, when.time() == QTime(0, 0));
	}
}

void CalendarView::mouseMoveEvent(QMouseEvent *event)
{
	setCursor(hitAt(event->pos()) ? Qt::PointingHandCursor : Qt::ArrowCursor);
	QWidget::mouseMoveEvent(event);
}

void CalendarView::resizeEvent(QResizeEvent *event)
{
	m_scroll->setGeometry(QRect(width() - 16, 0, 16, height()));
	QWidget::resizeEvent(event);
}

void CalendarView::wheelEvent(QWheelEvent *event)
{
	if (m_mode != Mode::Month && m_scroll->maximum() > 0) {
		const int steps = event->angleDelta().y() / 120;
		m_scroll->setValue(m_scroll->value() - steps * m_scroll->singleStep());
		event->accept();
		return;
	}
	QWidget::wheelEvent(event);
}

} // namespace organizer
