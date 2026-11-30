#pragma once

/* The card itself: draws it pixel for pixel and turns clicks into
 * HyperCard's messages (mouseDown, mouseUp) or tool selections. */

#include "cardrenderer.h"

#include <QImage>
#include <QTimer>
#include <QWidget>

class ZacCardWindow;

class CardView : public QWidget {
public:
	explicit CardView(ZacCardWindow *window);
	void refresh();
	QSize sizeHint() const override;
	/* The topmost visible part under p: card parts above background ones. */
	const zaccard::Part *partAt(QPoint p, bool &background) const;

protected:
	void paintEvent(QPaintEvent *) override;
	void mousePressEvent(QMouseEvent *) override;
	void mouseMoveEvent(QMouseEvent *) override;
	void mouseReleaseEvent(QMouseEvent *) override;
	void mouseDoubleClickEvent(QMouseEvent *) override;
	void wheelEvent(QWheelEvent *) override;
	void keyPressEvent(QKeyEvent *) override;

private:
	enum class Track { None, Button, Card, Field, ScrollUp, ScrollDown, PageUp, PageDown };
	void scrollField(bool background, int partId, int delta);
	void scrollStep();
	void popup(const zaccard::Part &part, bool background);

	ZacCardWindow *m_window;
	QImage m_image;
	Track m_track = Track::None;
	bool m_trackBackground = false;
	int m_trackPart = 0;
	int m_trackCard = -1; /* a mouseDown handler may change cards */
	bool m_inside = false;
	QTimer m_repeat;
};
