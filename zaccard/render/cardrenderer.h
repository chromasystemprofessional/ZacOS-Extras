#pragma once

/*
 * Draws a card the way HyperCard 2.x did on a black-and-white Macintosh:
 * background picture, background parts, card picture, card parts, each
 * part in its QuickDraw style. Pixels are only ever black or white
 * (grays are dither patterns); text is drawn without antialiasing.
 *
 * Fidelity limits: HyperCard's own icons (Home's buttons) lived in the
 * HyperCard application and aren't available, so only icons in the
 * stack's resource fork are drawn; fonts are ZacOS's stand-ins for
 * Chicago, Geneva and the rest (see fontFamily()).
 */

#include "stack.h"

#include <QFont>
#include <QImage>
#include <QRect>
#include <map>
#include <set>

namespace zaccard {

/* HyperCard's tools, in the order the palette draws them. Those beyond
 * the object and drawing tools are shown disabled. */
enum class Tool {
	Browse, Button, Field, Select, Lasso, Pencil, Brush, Eraser, Line, Spray,
	Rectangle, RoundRect, Bucket, Oval, Curve, Text, RegularPolygon, Polygon,
};

struct RenderState {
	Tool tool = Tool::Browse;
	/* Painting and new parts go on the background instead of the card. */
	bool editBackground = false;
	/* AddColor's overlay is on; "AddColor remove" turns it off. */
	bool color = true;
	/* colorCard/colorBackground: whether card-level colors are shown, and
	 * colorCardLayered's part ordering. */
	bool colorCardVisible = true;
	bool colorLayered = false;
	/* Repeated-tick color picture files loaded by the window host. */
	std::map<std::string, QImage> colorPictures;
	/* Temporary overlays from colorButton/colorField/colorRect/colorPict. */
	std::vector<ColorObject> colorCardPreviews;
	std::vector<ColorObject> colorBackgroundPreviews;
	/* A button being clicked (autoHilite): drawn hilited while inside. */
	int pressedPart = 0;
	bool pressedOnBackground = false;
	/* Selected with the Button or Field tool. */
	int selectedPart = 0;
	bool selectedOnBackground = false;
	/* Scroll of scrolling fields, in pixels, by (background part, part ID). */
	std::map<std::pair<bool, int>, int> fieldScroll;
	/* Selected lines from HyperTalk's Select command. */
	int selectedFieldPart = 0;
	bool selectedFieldBackground = false;
	int selectionLineFrom = 0, selectionLineTo = 0;
	/* Color/ink layer produced by a 68k XCMD helper (ColorizeHC and
	 * friends).  White pixels are transparent; card ink stays on top. */
	QImage externalOverlay;
	/* HyperCard painting properties. */
	int pattern = 12;
	int brush = 8;
	int lineSize = 1;
	bool filled = false;
	bool centered = false;
	bool grid = false;
	bool multiple = false;
	int multiSpace = 1;
	int polySides = 4;
	int dragSpeed = 0;
	/* Paint Text properties. */
	std::string textFont = "Geneva";
	int textSize = 12;
	uint8_t textStyle = 0;
	Align textAlign = Align::Left;
	int textHeight = 16;
};

class CardRenderer {
public:
	explicit CardRenderer(const Stack &stack);

	QImage render(int cardIndex, const RenderState &state);
	/* Forget decoded pictures (not needed after text changes). */
	void clearCache();
	/* Forget one picture after its pixels were painted. */
	void invalidatePicture(int bitmapId);

	/* What the scroll bar of a scrolling field covers. */
	static QRect scrollBarRect(const Part &part);
	/* The height of a field's text, and of its visible text area. */
	int fieldTextHeight(const Card &card, const Part &part, bool backgroundPart);
	static QRect fieldTextRect(const Part &part);
	int fieldLineHeight(const Card &card, const Part &part, bool backgroundPart);
	/* The word in a field under a card point, as the Browse tool's
	 * double-click selects it. False when there is no field text there. */
	bool wordAtPoint(const Card &card, const Part &part, bool backgroundPart,
		int x, int y, int scroll, std::string &word, int &lineNumber,
		int &charStart, int &charEnd);

	/* Pictures and icons that couldn't be shown, for Stack Info. */
	const std::set<int> &missingIcons() const { return m_missingIcons; }
	const std::vector<std::string> &pictureErrors() const { return m_pictureErrors; }

	/* A Macintosh font name → the family ZacOS draws it with. */
	static QString fontFamily(const std::string &macName);
	QFont font(int fontId, int size, int styleBits) const;
	QFont fontNamed(const std::string &macName, int size, int styleBits) const;

private:
	struct Layout;
	void drawLayer(QPainter &p, const Card &card, const Layer &layer, bool background,
		const RenderState &state);
	void drawPicture(QPainter &p, int bitmapId);
	void drawButton(QPainter &p, const Card &card, const Part &part, bool background, bool pressed);
	void drawField(QPainter &p, const Card &card, const Part &part, bool background, int scroll,
		int selectionFrom, int selectionTo);
	void drawName(QPainter &p, const Part &part, const QString &name, const QRect &rect, bool center);
	bool icon(int id, QImage &out);
	Layout layout(const Card &card, const Part &part, bool background, int width);

	const Stack &m_stack;
	std::map<int, QImage> m_pictures;
	std::map<int, QImage> m_icons;
	std::set<int> m_missingIcons;
	std::set<int> m_badPictures;
	std::vector<std::string> m_pictureErrors;
};

QString toQString(const std::string &macRoman);
std::string fromQString(const QString &text);

} // namespace zaccard
