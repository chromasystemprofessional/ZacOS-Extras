#pragma once

/* The card itself: draws it pixel for pixel and turns clicks into
 * HyperCard's messages (mouseDown, mouseUp) or tool selections. */

#include "cardrenderer.h"

#include <QByteArray>
#include <QElapsedTimer>
#include <QImage>
#include <QTimer>
#include <QWidget>
#include <vector>

class ZacCardWindow;
class QTextEdit;

namespace zaccard::hypertalk {
struct VisualEffect;
}

class CardView : public QWidget {
public:
	explicit CardView(ZacCardWindow *window);
	void refresh();
	QSize sizeHint() const override;
	/* The topmost visible part under p: card parts above background ones. */
	const zaccard::Part *partAt(QPoint p, bool &background) const;
	/* Apply a font/size/style to the field editor's selection, if one is
	 * open and has a selection. False means apply to the whole part. */
	bool applyTextStyle(const zaccard::Part &style);
	bool editingField() const { return m_editor != nullptr; }
	void commitFieldEdit() { finishFieldEdit(true); }
	bool beginFieldEditAt(QPoint pos);
	void typeIntoEditor(const std::string &text);
	/* Paint Text tool: click sets the insertion point, type adds text. */
	bool paintTextActive() const { return m_paintTextActive; }
	void typePaintText(const std::string &text);
	void commitPaintText();
	void selectFieldRange(bool background, int partId, int start, int end);
	void tabFieldEdit();
	void flash(int times);
	bool importMacPaint(const QByteArray &data, QString &error);
	void playVisualEffects(const std::vector<zaccard::hypertalk::VisualEffect> &effects,
		const QImage &from, const QImage &to);
	void closeFieldEditor(bool background, int partId);
	bool hasPixelSelection() const { return m_hasSelection; }
	/* The pixel clipboard is shared by every stack window. */
	static bool hasPixelClipboard();
	/* A copied part replaces the pixel clipboard as the current paste. */
	static void forgetPixelClipboard();
	bool copySelection(bool cut);
	void pasteSelection();
	void clearPixelSelection() { clearSelectedPixels(); }

protected:
	void paintEvent(QPaintEvent *) override;
	void mousePressEvent(QMouseEvent *) override;
	void mouseMoveEvent(QMouseEvent *) override;
	void enterEvent(QEnterEvent *) override;
	void mouseReleaseEvent(QMouseEvent *) override;
	void mouseDoubleClickEvent(QMouseEvent *) override;
	void wheelEvent(QWheelEvent *) override;
	void keyPressEvent(QKeyEvent *) override;
	void keyReleaseEvent(QKeyEvent *) override;
	void leaveEvent(QEvent *) override;
	bool eventFilter(QObject *, QEvent *) override;

private:
	enum class Track { None, Button, Card, Field, ScrollUp, ScrollDown, PageUp, PageDown };
	void scrollField(bool background, int partId, int delta);
	void scrollStep();
	void popup(const zaccard::Part &part, bool background);

	/* Authoring, while a Button or Field tool is chosen. */
	bool partPress(QPoint pos, zaccard::Tool tool);
	void partMove(QPoint pos);
	void partRelease(QPoint pos);
	void deleteSelectedPart();
	/* Authoring, while a paint tool is chosen. */
	bool paintPress(QPoint pos, zaccard::Tool tool);
	void paintMove(QPoint pos);
	void paintRelease(QPoint pos = QPoint(-1, -1));
	zaccard::Layer &editLayer();
	zaccard::MaskedBitmap *paintBitmap();
	void plot(int x, int y, bool erase);
	void stampPixel(zaccard::MaskedBitmap *bitmap, int x, int y, bool erase);
	bool patternBit(int x, int y) const;
	void fillPolygonPattern(const std::vector<QPoint> &points, bool erase);
	void line(int x0, int y0, int x1, int y1, bool erase);
	void shape(int x0, int y0, int x1, int y1, zaccard::Tool tool, bool erase);
	void bucket(int x, int y, bool erase);
	void spray(int x, int y, bool erase);
	void redrawPaintText();
	void cancelPaintText();
	void polygonPress(QPoint pos);
	void finishPolygon();
	void regularPolygon(QPoint pos);
	void selectionPress(QPoint pos, zaccard::Tool tool);
	void selectionMove(QPoint pos);
	void selectionRelease(QPoint pos);
	void clearSelection();
	void clearSelectedPixels();
	bool selectionContains(QPoint pos) const;
	void updateHover(QPoint pos);
	void updateCursor(QPoint pos);

	/* Field text, edited in place while the Browse tool is chosen. */
	void beginFieldEdit(const zaccard::Part &part, bool background, bool selectAll = true);
	void finishFieldEdit(bool commit);
	std::vector<zaccard::StyleRun> editorRuns() const;
	QTextEdit *m_editor = nullptr;
	bool m_editBackground = false;
	bool m_editMultiple = false;
	int m_editPart = 0;

	ZacCardWindow *m_window;
	QImage m_image;
	QImage m_transitionImage;
	bool m_transitionActive = false;
	bool m_flashInverted = false;
	bool m_xcmdClick = false;
	std::string m_xcmdWindow;
	std::string m_xcmdFocusWindow;
	Track m_track = Track::None;
	bool m_trackBackground = false;
	int m_trackPart = 0;
	int m_trackCard = -1; /* a mouseDown handler may change cards */
	bool m_inside = false;
	QTimer m_repeat;

	bool m_painting = false;
	bool m_paintBackground = false;
	bool m_paintErase = false;
	zaccard::MaskedBitmap m_snapshot;
	QPoint m_paintStart, m_paintLast;
	QPoint m_multiLast, m_shapeLast;
	bool m_shapeMoved = false;
	bool m_paintTextActive = false;
	std::string m_paintText;
	zaccard::Tool m_paintTool = zaccard::Tool::Pencil;

	bool m_creatingPart = false;
	bool m_movingPart = false;
	QPoint m_partStart;
	QPoint m_moveOffset;
	int m_movePart = 0;
	QRect m_preview; /* a new part's outline, before it exists */
	bool m_showPreview = false;
	std::vector<QPoint> m_polygon;
	bool m_polygonActive = false;
	bool m_polygonBackground = false;

	bool m_hasSelection = false;
	bool m_selecting = false;
	bool m_movingSelection = false;
	bool m_selBackground = false;
	int m_selectionCard = -1;
	zaccard::Tool m_selectionTool = zaccard::Tool::Select;
	QPoint m_selStart, m_selCurrent, m_moveOrigin;
	QRect m_selectionRect;
	std::vector<QPoint> m_selectionOutline, m_lassoPoints;
	std::vector<uint8_t> m_selectionMask;
	zaccard::MaskedBitmap m_moveBase, m_moveFloat;

	static zaccard::MaskedBitmap s_pixelClipboard;
	static std::vector<uint8_t> s_pixelSelected;
	static QPoint s_pixelClipboardOrigin;
	static bool s_hasPixelClipboard;
	static bool s_pixelClipboardCurrent;

	/* mouseEnter/mouseWithin and idle messages. */
	QTimer m_hover, m_idleTimer;
	QElapsedTimer m_activity;
	int m_hoverPart = 0;
	bool m_hoverBackground = false;
};
