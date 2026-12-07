/*
 * The calendar canvas: Claris Organizer's month grid, week grid and day
 * agenda, drawn in Platinum.  The page around it owns the navigation and
 * the day's task list.
 */
#pragma once

#include "model.h"

#include <QDate>
#include <QList>
#include <QScrollBar>
#include <QWidget>

#include <functional>

namespace organizer {

class CalendarView : public QWidget {
public:
	enum class Mode {
		Day,
		Week,
		Month,
	};

	explicit CalendarView(QWidget *parent = nullptr);

	void setEvents(const QList<Event> &events);
	void setDate(const QDate &date);
	QDate date() const { return m_date; }
	void setMode(Mode mode);
	Mode mode() const { return m_mode; }
	void scrollToMorning();

	std::function<void(const QDate &)> dateSelected;
	std::function<void(const Event &)> eventActivated;
	std::function<void(const QDateTime &, bool)> createRequested;

	QSize sizeHint() const override;

protected:
	void paintEvent(QPaintEvent *event) override;
	void mousePressEvent(QMouseEvent *event) override;
	void mouseDoubleClickEvent(QMouseEvent *event) override;
	void mouseMoveEvent(QMouseEvent *event) override;
	void resizeEvent(QResizeEvent *event) override;
	void wheelEvent(QWheelEvent *event) override;

private:
	struct Hit {
		QRect rect;
		int eventIndex = -1;
		bool allDay = false;
	};

	void paintMonth(QPainter &painter);
	void paintTimeView(QPainter &painter, int days);
	void paintAllDayRow(QPainter &painter, const QList<Occurrence> &occurrences,
		const QDate &first, int days, int top, int height);
	void paintEventBlock(QPainter &painter, const Event &event, const QRect &rect,
		const QString &text, bool allDay);
	const Hit *hitAt(const QPoint &pos) const;
	int dateAt(const QPoint &pos, QDate *date) const;
	QDateTime timeAt(const QPoint &pos, int days, const QDate &first) const;
	int firstDayOffset(const QDate &date) const;
	QRect monthCell(int row, int column) const;
	int contentWidth() const;
	void updateScroll(int contentHeight, int pageHeight);

	QList<Event> m_events;
	QDate m_date;
	Mode m_mode = Mode::Month;
	QList<Hit> m_hits;
	QScrollBar *m_scroll = nullptr;
	bool m_scrolledToMorning = false;
};

} // namespace organizer
