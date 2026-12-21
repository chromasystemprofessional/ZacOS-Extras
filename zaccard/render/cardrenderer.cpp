#include "cardrenderer.h"

#include <QByteArray>
#include <cstdlib>

/* render/ is also linked on its own by the renderer test; the full program
 * links pictimage.cpp.  Keep the PICT decoder reference optional there. */
QImage decodePict(const QByteArray &data, QString *error) __attribute__((weak));

#include "hypercardicons.h"

#include <QFontDatabase>
#include <QFontMetrics>
#include <QPainter>
#include <QPainterPath>
#include <QPolygon>
#include <algorithm>

namespace zaccard {

namespace {

constexpr int kButtonMargin = 9;      /* name inset for left/right aligned buttons */
constexpr int kButtonShadowShift = 2; /* HyperCard's shadow button: 1 px, 2 px down */
constexpr int kFieldShadowShift = 3;  /* shadow field: 2 px, 3 px down */
constexpr int kFieldShadow = 2;
constexpr int kScrollWidth = 17;
constexpr int kScrollArrow = 16;
constexpr int kIconNameSize = 9;      /* icon button names: Geneva 9 */

const QColor kBlack(0, 0, 0);
const QColor kWhite(255, 255, 255);

/* A 50% gray, aligned to the card like QuickDraw's gray pattern. */
QBrush gray(const QColor &c) {
	QBrush b(c, Qt::Dense4Pattern);
	return b;
}

QRect toQRect(const Rect &r) {
	return QRect(r.left, r.top, std::max(r.width(), 0), std::max(r.height(), 0));
}

/* QuickDraw frames sit inside the rectangle: a 1-pixel pen at (l, t) to (r-1, b-1). */
void frameRect(QPainter &p, const QRect &r) {
	if (r.width() <= 0 || r.height() <= 0) return;
	p.fillRect(QRect(r.left(), r.top(), r.width(), 1), kBlack);
	p.fillRect(QRect(r.left(), r.bottom(), r.width(), 1), kBlack);
	p.fillRect(QRect(r.left(), r.top(), 1, r.height()), kBlack);
	p.fillRect(QRect(r.right(), r.top(), 1, r.height()), kBlack);
}

void invertRect(QPainter &p, const QRect &r) {
	p.save();
	p.setCompositionMode(QPainter::RasterOp_SourceXorDestination);
	p.fillRect(r, kWhite);
	p.restore();
}

void invertPath(QPainter &p, const QPainterPath &path) {
	p.save();
	p.setCompositionMode(QPainter::RasterOp_SourceXorDestination);
	p.fillPath(path, kWhite);
	p.restore();
}

/* A QuickDraw round rectangle with an oval corner of the given diameter. */
QPainterPath roundRect(const QRect &r, int diameter) {
	QPainterPath path;
	const int d = std::min({ diameter, r.width(), r.height() });
	path.addRoundedRect(QRectF(r.left(), r.top(), r.width(), r.height()), d / 2.0, d / 2.0);
	return path;
}

void fillRoundFrame(QPainter &p, const QRect &r, int diameter, int thickness, const QColor &inside) {
	p.fillPath(roundRect(r, diameter), kBlack);
	const QRect in = r.adjusted(thickness, thickness, -thickness, -thickness);
	if (in.width() > 0 && in.height() > 0) {
		p.fillPath(roundRect(in, std::max(diameter - 2 * thickness, 0)), inside);
	}
}

/* Gray out what was drawn in r: every other black pixel turns white. */
void grayOut(QPainter &p, const QRect &r) {
	p.fillRect(r, gray(kWhite));
}

QRgb colorFrom(const ColorRGB &rgb) {
	return qRgb(int((uint32_t(rgb.red) * 255 + 32767) / 65535),
		int((uint32_t(rgb.green) * 255 + 32767) / 65535),
		int((uint32_t(rgb.blue) * 255 + 32767) / 65535));
}

void drawBevel(QPainter &p, const QRect &r, const QColor &color, int bevel, bool inward) {
	if (bevel <= 0 || r.width() < 2 || r.height() < 2) return;
	const int n = std::min({ bevel, r.width() / 2, r.height() / 2, 6 });
	const QColor light = inward ? color.darker(155) : color.lighter(145);
	const QColor dark = inward ? color.lighter(145) : color.darker(155);
	for (int i = 0; i < n; i++) {
		p.fillRect(QRect(r.left() + i, r.top() + i, r.width() - 2 * i, 1), light);
		p.fillRect(QRect(r.left() + i, r.top() + i, 1, r.height() - 2 * i), light);
		p.fillRect(QRect(r.left() + i, r.bottom() - i, r.width() - 2 * i, 1), dark);
		p.fillRect(QRect(r.right() - i, r.top() + i, 1, r.height() - 2 * i), dark);
	}
}

/* AddColor drew background colors, then card colors, into a separate buffer;
 * the black-and-white card was ORed over it, so white becomes color and black
 * stays black. */
QImage colorPictureImage(const Stack &stack, const ColorObject &object,
		const RenderState &state, bool *isResource = nullptr) {
	const auto resourceImage = [&]() -> QImage {
		const Resource *res = nullptr;
		if (!object.picture.empty()) {
			res = stack.resources.findNamed(fourCC("PICT"), object.picture);
			if (!res) {
				char *end = nullptr;
				const long id = std::strtol(object.picture.c_str(), &end, 10);
				if (end && *end == 0 && end != object.picture.c_str()) {
					res = stack.resources.find(fourCC("PICT"), int(id));
				}
			}
		}
		if (!res) return {};
		using DecodeFn = QImage (*)(const QByteArray &, QString *);
		const DecodeFn decode = &decodePict;
		if (!decode) return {};
		return decode(QByteArray(reinterpret_cast<const char *>(res->data.data()),
			qsizetype(res->data.size())), nullptr);
	};
	const auto fileImage = [&]() -> QImage {
		auto it = state.colorPictures.find(object.picture);
		if (it != state.colorPictures.end()) return it->second;
		return {};
	};
	if (object.pictureFile) {
		QImage file = fileImage();
		if (!file.isNull()) {
			if (isResource) *isResource = false;
			return file;
		}
	}
	QImage resource = resourceImage();
	if (!resource.isNull()) {
		if (isResource) *isResource = true;
		return resource;
	}
	if (isResource) *isResource = false;
	return fileImage();
}

void drawColorObject(QPainter &p, const Stack &stack, const Layer &layer, bool background,
		const RenderState &state, const ColorObject &object) {
	if (object.hidden) return;
	QRect rect;
	bool field = false;
	if (object.type == ColorObject::Type::Button || object.type == ColorObject::Type::Field) {
		const Part *part = nullptr;
		for (const Part &candidate : layer.parts) {
			if (candidate.id == object.id) { part = &candidate; break; }
		}
		if (!part) return;
		rect = toQRect(part->rect);
		field = object.type == ColorObject::Type::Field;
	} else if (object.type == ColorObject::Type::Rectangle) {
		rect = toQRect(object.rect);
	} else if (object.type == ColorObject::Type::Picture) {
		QImage image = colorPictureImage(stack, object, state);
		if (image.isNull()) return;
		rect = toQRect(object.rect);
		if (rect.isEmpty()) {
			rect = QRect(object.rect.left, object.rect.top, image.width(), image.height());
		}
		if (rect.isEmpty()) return;
		if (object.transparent) {
			QImage masked = image.convertToFormat(QImage::Format_ARGB32);
			for (int y = 0; y < masked.height(); y++) {
				QRgb *line = reinterpret_cast<QRgb *>(masked.scanLine(y));
				for (int x = 0; x < masked.width(); x++) {
					if ((line[x] & 0xFFFFFF) == 0xFFFFFF) line[x] &= 0x00FFFFFF;
				}
			}
			p.drawImage(rect, masked);
		} else {
			p.drawImage(rect, image);
		}
		return;
	} else {
		return;
	}
	if (rect.isEmpty()) return;
	const QColor color = QColor::fromRgb(colorFrom(object.color));
	p.fillRect(rect, color);
	drawBevel(p, rect, color, object.bevel, field);
	(void)background;
}

bool isPartColorObject(const ColorObject &object) {
	return object.type == ColorObject::Type::Button || object.type == ColorObject::Type::Field;
}

QImage colorOverlay(const Stack &stack, const Card &card, const Background *bg,
		const RenderState &state) {
	QImage color(stack.width, stack.height, QImage::Format_RGB32);
	color.fill(kWhite);
	QPainter p(&color);
	std::vector<ColorObject> bgObjects;
	std::vector<ColorObject> cardObjects;
	if (bg) {
		auto it = stack.colorBackgrounds.find(bg->id);
		if (it != stack.colorBackgrounds.end()) bgObjects = it->second;
	}
	bgObjects.insert(bgObjects.end(), state.colorBackgroundPreviews.begin(),
		state.colorBackgroundPreviews.end());
	auto it = stack.colorCards.find(card.id);
	if (it != stack.colorCards.end()) cardObjects = it->second;
	cardObjects.insert(cardObjects.end(), state.colorCardPreviews.begin(),
		state.colorCardPreviews.end());
	const auto drawObjects = [&](const std::vector<ColorObject> &objects, const Layer &layer,
			bool background, int pass) {
		for (const ColorObject &object : objects) {
			const bool part = isPartColorObject(object);
			if (pass == 0 && part) continue;
			if (pass == 1 && !part) continue;
			drawColorObject(p, stack, layer, background, state, object);
		}
	};
	if (state.colorLayered) {
		if (bg) drawObjects(bgObjects, *bg, true, 0);
		if (state.colorCardVisible) drawObjects(cardObjects, card, false, 0);
		if (bg) drawObjects(bgObjects, *bg, true, 1);
		if (state.colorCardVisible) drawObjects(cardObjects, card, false, 1);
	} else {
		if (bg) drawObjects(bgObjects, *bg, true, -1);
		if (state.colorCardVisible) drawObjects(cardObjects, card, false, -1);
	}
	p.end();
	return color;
}

QImage mergeColor(const QImage &bw, const QImage &color) {
	QImage out = color;
	for (int y = 0; y < out.height(); y++) {
		const QRgb *line = reinterpret_cast<const QRgb *>(bw.constScanLine(y));
		QRgb *target = reinterpret_cast<QRgb *>(out.scanLine(y));
		for (int x = 0; x < out.width(); x++) {
			if ((line[x] & 0xFFFFFF) == 0) target[x] = 0;
		}
	}
	return out;
}

} // namespace

QString toQString(const std::string &macRoman) {
	QString s;
	s.reserve(int(macRoman.size()));
	for (char c : macRoman) {
		s += QChar(macRomanToUnicode(uint8_t(c)));
	}
	return s;
}

std::string fromQString(const QString &text) {
	std::string s;
	s.reserve(size_t(text.size()));
	for (QChar c : text) {
		s += char(unicodeToMacRoman(c.unicode()));
	}
	return s;
}

CardRenderer::CardRenderer(const Stack &stack) : m_stack(stack) {}

void CardRenderer::clearCache() {
	m_pictures.clear();
	m_icons.clear();
}

void CardRenderer::invalidatePicture(int bitmapId) {
	m_pictures.erase(bitmapId);
}

QString CardRenderer::fontFamily(const std::string &macName) {
	static const std::map<std::string, QString> families = {
		{ "chicago", "ZacOS 9 System" }, { "charcoal", "ZacOS 9 System" },
		{ "geneva", "ZacOS 9 Views" }, { "new york", "Nimbus Roman" }, { "times", "Nimbus Roman" },
		{ "times new roman", "Nimbus Roman" }, { "monaco", "Nimbus Mono PS" },
		{ "courier", "Nimbus Mono PS" }, { "courier new", "Nimbus Mono PS" },
		{ "helvetica", "Nimbus Sans" }, { "arial", "Nimbus Sans" }, { "palatino", "P052" },
		{ "korinna", "P052" }, { "b korinna bold", "P052" }, { "i korinna kursivregular", "P052" },
		{ "new century schlbk", "C059" }, { "bookman", "URW Bookman" },
		{ "avant garde", "URW Gothic" }, { "zapf chancery", "Z003" },
		{ "symbol", "Standard Symbols PS" },
	};
	std::string key;
	for (char c : macName) {
		key += char(std::tolower(uint8_t(c)));
	}
	auto it = families.find(key);
	if (it != families.end()) {
		return it->second;
	}
	const QString name = toQString(macName);
	if (!name.isEmpty() && QFontDatabase::hasFamily(name)) {
		return name;
	}
	return "ZacOS 9 Views";
}

QFont CardRenderer::font(int fontId, int size, int style) const {
	/* The Macintosh's standard font numbers, for stacks without a font table. */
	static const std::map<int, std::string> standard = {
		{ 0, "Chicago" }, { 1, "Geneva" }, { 2, "New York" }, { 3, "Geneva" }, { 4, "Monaco" },
		{ 16, "Palatino" }, { 20, "Times" }, { 21, "Helvetica" }, { 22, "Courier" }, { 23, "Symbol" },
	};
	std::string name;
	auto it = m_stack.fonts.find(fontId);
	if (it != m_stack.fonts.end()) {
		name = it->second;
	} else if (auto s = standard.find(fontId); s != standard.end()) {
		name = s->second;
	}
	return fontNamed(name, size, style);
}

QFont CardRenderer::fontNamed(const std::string &name, int size, int style) const {
	QString family = fontFamily(name);
	std::string lowerName = name;
	for (char &c : lowerName) c = char(std::tolower(uint8_t(c)));
	bool bold = (style & StyleBold) || lowerName.find("bold") != std::string::npos;
	/* ZacOS's Platinum faces are pixel fonts: crisp at their own sizes and
	 * broken at others, where an outline sans stands in. */
	if (family == "ZacOS 9 Views" && size != 9 && size != 10 && size != 18) {
		family = "Nimbus Sans";
	} else if (family == "ZacOS 9 System" && size > 12 && size != 24) {
		family = "Nimbus Sans";
		bold = true;
	}
	QFont f(family);
	f.setPixelSize(std::clamp(size, 4, 127));
	f.setStyleStrategy(QFont::StyleStrategy(QFont::NoAntialias | QFont::PreferBitmap));
	f.setHintingPreference(QFont::PreferFullHinting);
	f.setKerning(false);
	f.setBold(bold);
	f.setItalic(style & StyleItalic);
	f.setUnderline(style & StyleUnderline);
	if (style & StyleCondense) f.setLetterSpacing(QFont::AbsoluteSpacing, -1);
	if (style & StyleExtend) f.setLetterSpacing(QFont::AbsoluteSpacing, 1);
	return f;
}

QImage CardRenderer::render(int cardIndex, const RenderState &state) {
	QImage image(m_stack.width, m_stack.height, QImage::Format_RGB32);
	image.fill(kWhite);
	if (cardIndex < 0 || cardIndex >= int(m_stack.cards.size())) {
		return image;
	}
	const Card &card = m_stack.cards[size_t(cardIndex)];
	const Background *bg = m_stack.background(card.backgroundId);
	QPainter p(&image);
	p.setRenderHint(QPainter::Antialiasing, false);
	p.setRenderHint(QPainter::TextAntialiasing, false);
	if (bg) {
		if (bg->showPict && bg->bitmapId) {
			drawPicture(p, bg->bitmapId);
		}
		drawLayer(p, card, *bg, true, state);
	}
	if (card.showPict && card.bitmapId) {
		drawPicture(p, card.bitmapId);
	}
	drawLayer(p, card, card, false, state);

	const bool hasBgColors = (bg && m_stack.colorBackgrounds.count(bg->id)
			&& !m_stack.colorBackgrounds.at(bg->id).empty())
		|| !state.colorBackgroundPreviews.empty();
	const bool hasCardColors = (state.colorCardVisible
			&& ((m_stack.colorCards.count(card.id) && !m_stack.colorCards.at(card.id).empty())
				|| !state.colorCardPreviews.empty()));
	const bool hasColors = hasBgColors || hasCardColors;
	if (hasColors && state.color) {
		p.end();
		image = mergeColor(image, colorOverlay(m_stack, card, bg, state));
		p.begin(&image);
	}
	if (!state.externalOverlay.isNull()) {
		p.end();
		const QImage bwMask = image;
		/* Redo the card's black ink over the external layer: ColorizeHC's
		 * CopyBits patch used OR mode so black stayed black and white let
		 * the colour image through. */
		const QImage overlay = state.externalOverlay.format() == QImage::Format_RGB32
			? state.externalOverlay
			: state.externalOverlay.convertToFormat(QImage::Format_RGB32);
		const int w = std::min(image.width(), overlay.width());
		const int h = std::min(image.height(), overlay.height());
		for (int y = 0; y < h; y++) {
			const QRgb *bwLine = reinterpret_cast<const QRgb *>(bwMask.constScanLine(y));
			const QRgb *ovLine = reinterpret_cast<const QRgb *>(overlay.constScanLine(y));
			QRgb *dst = reinterpret_cast<QRgb *>(image.scanLine(y));
			for (int x = 0; x < w; x++) {
				if ((bwLine[x] & 0xFFFFFF) == 0) {
					dst[x] = qRgb(0, 0, 0);
					continue;
				}
				const QRgb ov = ovLine[x] & 0xFFFFFF;
				if (ov != 0xFFFFFF) dst[x] = 0xFF000000u | ov;
			}
		}
		p.begin(&image);
	}

	/* The Button and Field tools outline what they can select. */
	if (state.tool == Tool::Button || state.tool == Tool::Field) {
		const bool buttons = state.tool == Tool::Button;
		for (const Part &part : card.parts) {
			if (part.isButton != buttons || !part.visible) continue;
			const QRect r = toQRect(part.rect);
			frameRect(p, r);
			if (!state.selectedOnBackground && state.selectedPart == part.id) {
				/* the selection: a dotted marquee just outside */
				QPen pen(kBlack, 1, Qt::DotLine);
				p.setPen(pen);
				p.setBrush(Qt::NoBrush);
				p.drawRect(r.adjusted(-2, -2, 1, 1));
			}
		}
	}
	return image;
}

void CardRenderer::drawPicture(QPainter &p, int bitmapId) {
	auto it = m_pictures.find(bitmapId);
	if (it == m_pictures.end()) {
		MaskedBitmap bitmap;
		std::string error;
		const bool ok = m_stack.bitmap(bitmapId, bitmap, error);
		if (!ok && m_badPictures.insert(bitmapId).second) {
			m_pictureErrors.push_back(error);
		}
		QImage pict(std::max(bitmap.width, 1), std::max(bitmap.height, 1), QImage::Format_ARGB32);
		pict.fill(Qt::transparent);
		for (int y = 0; y < bitmap.height; y++) {
			QRgb *row = reinterpret_cast<QRgb *>(pict.scanLine(y));
			for (int x = 0; x < bitmap.width; x++) {
				const size_t i = size_t(y) * size_t(bitmap.width) + size_t(x);
				if (bitmap.image[i]) row[x] = qRgb(0, 0, 0);
				else if (bitmap.mask[i]) row[x] = qRgb(255, 255, 255);
			}
		}
		it = m_pictures.emplace(bitmapId, pict).first;
	}
	p.drawImage(0, 0, it->second);
}

void CardRenderer::drawLayer(QPainter &p, const Card &card, const Layer &layer, bool background,
		const RenderState &state) {
	for (const Part &part : layer.parts) {
		if (!part.visible) continue;
		if (part.isButton) {
			const bool pressed = state.pressedPart == part.id && state.pressedOnBackground == background;
			drawButton(p, card, part, background, pressed);
		} else {
			auto it = state.fieldScroll.find({ background, part.id });
			const bool selected = state.selectedFieldPart == part.id
				&& state.selectedFieldBackground == background;
			drawField(p, card, part, background, it == state.fieldScroll.end() ? 0 : it->second,
				selected ? state.selectionLineFrom : 0, selected ? state.selectionLineTo : 0);
		}
	}
}

bool CardRenderer::icon(int id, QImage &out) {
	auto it = m_icons.find(id);
	if (it != m_icons.end()) {
		out = it->second;
		return !out.isNull();
	}
	QImage img;
	const Resource *res = m_stack.resources.find(fourCC("ICON"), id);
	Bitmap image, mask;
	if (res && decodeIcon(res->data, image, mask)) {
		img = QImage(32, 32, QImage::Format_ARGB32);
		img.fill(Qt::transparent);
		for (int y = 0; y < 32; y++) {
			for (int x = 0; x < 32; x++) {
				if (image.at(x, y)) img.setPixel(x, y, qRgb(0, 0, 0));
				else if (mask.at(x, y)) img.setPixel(x, y, qRgb(255, 255, 255));
			}
		}
	} else if (const BuiltinIcon *builtin = builtinIcon(id)) {
		/* HyperCard's standard icons lived in the application, not the
		 * stack: Home's buttons use them. */
		img = QImage(32, 32, QImage::Format_ARGB32);
		img.fill(Qt::transparent);
		for (int y = 0; y < 32; y++) {
			for (int x = 0; x < 32; x++) {
				const uint8_t bit = uint8_t(0x80u >> (x & 7));
				const int at = y * 4 + x / 8;
				if (builtin->image[at] & bit) img.setPixel(x, y, qRgb(0, 0, 0));
				else if (builtin->mask[at] & bit) img.setPixel(x, y, qRgb(255, 255, 255));
			}
		}
	} else {
		m_missingIcons.insert(id);
	}
	m_icons[id] = img;
	out = img;
	return !img.isNull();
}

void CardRenderer::drawName(QPainter &p, const Part &part, const QString &name, const QRect &rect, bool center) {
	const QFont f = font(part.fontId, part.textSize, part.textStyle);
	const QFontMetrics fm(f);
	const int width = fm.horizontalAdvance(name);
	int x;
	if (center || part.textAlign == Align::Center) {
		x = rect.left() + rect.width() / 2 - width / 2;
	} else if (part.textAlign == Align::Right) {
		x = rect.right() + 1 - kButtonMargin - width;
	} else {
		x = rect.left() + kButtonMargin;
	}
	const int baseline = rect.top() + rect.height() / 2 + fm.ascent() / 2 - 1;
	p.save();
	p.setClipRect(rect);
	p.setFont(f);
	if (part.textStyle & (StyleOutline | StyleShadow)) {
		/* QuickDraw outline: the glyphs drawn around, hollowed out */
		p.setPen(kBlack);
		const int shadow = (part.textStyle & StyleShadow) ? 1 : 0;
		for (int dx = -1; dx <= 1 + shadow; dx++) {
			for (int dy = -1; dy <= 1 + shadow; dy++) {
				p.drawText(x + dx, baseline + dy, name);
			}
		}
		p.setPen(kWhite);
		p.drawText(x, baseline, name);
	} else {
		p.setPen(kBlack);
		p.drawText(x, baseline, name);
	}
	if (!part.enabled) {
		grayOut(p, QRect(x - 2, baseline - fm.ascent(), width + 4, fm.ascent() + fm.descent()));
	}
	p.restore();
}

void CardRenderer::drawButton(QPainter &p, const Card &card, const Part &part, bool background, bool pressed) {
	const QRect r = toQRect(part.rect);
	if (r.isEmpty()) return;
	const bool hilite = pressed != partHilite(card, part, background);
	const QString name = toQString(part.name);

	switch (part.style) {
	case PartStyle::CheckBox:
	case PartStyle::Radio: {
		const int box = 12;
		const QRect b(r.left() + 3, r.top() + (r.height() - box) / 2, box, box);
		if (part.style == PartStyle::CheckBox) {
			p.fillRect(b, kWhite);
			frameRect(p, b);
			if (hilite) {
				p.setPen(kBlack);
				p.drawLine(b.left(), b.top(), b.right(), b.bottom());
				p.drawLine(b.left(), b.bottom(), b.right(), b.top());
			}
			if (pressed) frameRect(p, b.adjusted(1, 1, -1, -1));
		} else {
			QPainterPath circle;
			circle.addEllipse(QRectF(b));
			p.fillPath(circle, kBlack);
			QPainterPath inner;
			inner.addEllipse(QRectF(b.adjusted(1, 1, -1, -1)));
			p.fillPath(inner, kWhite);
			if (hilite) {
				QPainterPath dot;
				dot.addEllipse(QRectF(b.adjusted(3, 3, -3, -3)));
				p.fillPath(dot, kBlack);
			}
		}
		if (part.showName) {
			const QFont f = font(part.fontId, part.textSize, part.textStyle);
			const QFontMetrics fm(f);
			p.save();
			p.setClipRect(r);
			p.setFont(f);
			p.setPen(kBlack);
			const int baseline = r.top() + r.height() / 2 + fm.ascent() / 2 - 1;
			p.drawText(r.left() + 19, baseline, name);
			if (!part.enabled) {
				grayOut(p, QRect(r.left() + 17, baseline - fm.ascent(),
					fm.horizontalAdvance(name) + 4, fm.ascent() + fm.descent()));
			}
			p.restore();
		}
		return;
	}
	case PartStyle::Popup: {
		const QFont f = font(part.fontId, part.textSize, part.textStyle);
		const QFontMetrics fm(f);
		const int baseline = r.top() + r.height() / 2 + fm.ascent() / 2 - 2;
		p.save();
		p.setFont(f);
		p.setPen(kBlack);
		if (part.showName && part.titleWidth > 0) {
			p.setClipRect(QRect(r.left(), r.top(), part.titleWidth, r.height()));
			p.drawText(r.left() + 4, baseline, name);
		}
		const QRect box(r.left() + part.titleWidth, r.top(), r.width() - part.titleWidth, r.height());
		p.setClipping(false);
		if (box.width() > 4) {
			const QRect frame = box.adjusted(0, 0, -1, -1);
			p.fillRect(frame, kWhite);
			frameRect(p, frame);
			p.fillRect(QRect(frame.left() + kButtonShadowShift, frame.bottom() + 1, frame.width() - 1, 1), kBlack);
			p.fillRect(QRect(frame.right() + 1, frame.top() + kButtonShadowShift, 1, frame.height() - 1), kBlack);
			/* the menu item showing: line `selectedLine` of the contents */
			const PartContent *content = partText(m_stack, card, part, background);
			if (content && part.selectedLine > 0) {
				const QString item = toQString(content->text).split('\r').value(part.selectedLine - 1);
				p.setClipRect(frame.adjusted(1, 1, -20, -1));
				p.drawText(frame.left() + 18, baseline, item);
				p.setClipping(false);
			}
			/* the down-pointing triangle, 11 px wide, 6 px tall */
			const int ax = frame.right() - 18, ay = frame.top() + frame.height() / 2 - 3;
			for (int i = 0; i < 6; i++) {
				p.fillRect(QRect(ax + i, ay + i, 11 - 2 * i, 1), kBlack);
			}
			if (hilite) invertRect(p, frame.adjusted(1, 1, 0, 0));
			if (!part.enabled) grayOut(p, frame.adjusted(1, 1, -1, -1));
		}
		p.restore();
		return;
	}
	default:
		break;
	}

	/* The frame */
	QPainterPath shape;
	shape.addRect(QRectF(r));
	switch (part.style) {
	case PartStyle::Opaque:
		p.fillRect(r, kWhite);
		break;
	case PartStyle::Rectangle:
		p.fillRect(r, kWhite);
		frameRect(p, r);
		break;
	case PartStyle::Shadow: {
		const QRect frame = r.adjusted(0, 0, -1, -1);
		p.fillRect(frame, kWhite);
		frameRect(p, frame);
		p.fillRect(QRect(frame.left() + kButtonShadowShift, frame.bottom() + 1, frame.width() - 1, 1), kBlack);
		p.fillRect(QRect(frame.right() + 1, frame.top() + kButtonShadowShift, 1, frame.height() - 1), kBlack);
		shape = QPainterPath();
		shape.addRect(QRectF(frame.adjusted(1, 1, -1, -1)));
		break;
	}
	case PartStyle::RoundRect: {
		/* a 16-pixel corner, with a 1-pixel drop shadow */
		const QRect frame = r.adjusted(0, 0, -1, -1);
		p.fillPath(roundRect(frame.translated(1, 1), 16), kBlack);
		fillRoundFrame(p, frame, 16, 1, kWhite);
		shape = roundRect(frame.adjusted(1, 1, -1, -1), 14);
		break;
	}
	case PartStyle::Standard:
		fillRoundFrame(p, r, 10, 1, kWhite);
		shape = roundRect(r.adjusted(1, 1, -1, -1), 8);
		break;
	case PartStyle::Default: {
		/* a standard button inside a 3-pixel rounded border, 4 pixels out */
		p.fillPath(roundRect(r, 16), kBlack);
		p.fillPath(roundRect(r.adjusted(3, 3, -3, -3), 10), kWhite);
		const QRect inner = r.adjusted(4, 4, -4, -4);
		fillRoundFrame(p, inner, 10, 1, kWhite);
		shape = roundRect(inner.adjusted(1, 1, -1, -1), 8);
		if (!part.enabled) {
			grayOut(p, r);
		}
		break;
	}
	case PartStyle::Oval:
		shape = QPainterPath();
		shape.addEllipse(QRectF(r));
		break;
	default:
		break;
	}

	/* The icon and name stay inside the frame */
	QRect inner = r;
	switch (part.style) {
	case PartStyle::Rectangle:
	case PartStyle::Standard: inner = r.adjusted(1, 1, -1, -1); break;
	case PartStyle::Shadow:
	case PartStyle::RoundRect: inner = r.adjusted(1, 1, -2, -2); break;
	case PartStyle::Default: inner = r.adjusted(5, 5, -5, -5); break;
	default: break;
	}
	QImage iconImage;
	const bool hasIcon = part.iconId != 0;
	if (hasIcon) {
		const bool found = icon(part.iconId, iconImage);
		QFont f = font(1, kIconNameSize, part.textStyle);
		const QFontMetrics fm(f);
		const int total = part.showName ? 32 + 1 + fm.ascent() + fm.descent() + 1 : 34;
		const int top = r.top() + (r.height() - total) / 2;
		const int iconX = r.left() + r.width() / 2 - 16;
		if (found) {
			p.save();
			p.setClipRect(inner);
			p.drawImage(iconX, top + 1, iconImage);
			if (hilite) {
				/* only the icon's own pixels invert */
				QPainterPath iconShape;
				for (int y = 0; y < 32; y++) {
					for (int x = 0; x < 32; x++) {
						if (qAlpha(iconImage.pixel(x, y))) {
							iconShape.addRect(iconX + x, top + 1 + y, 1, 1);
						}
					}
				}
				invertPath(p, iconShape);
			}
			if (!part.enabled) grayOut(p, QRect(iconX, top + 1, 32, 32));
			p.restore();
		}
		if (part.showName) {
			const int width = fm.horizontalAdvance(name);
			const int nx = r.left() + r.width() / 2 - width / 2;
			const int baseline = top + 32 + 1 + fm.ascent();
			p.save();
			p.setClipRect(inner);
			const QRect nameBox(nx - 2, baseline - fm.ascent(), width + 4, fm.ascent() + fm.descent());
			p.fillRect(nameBox, kWhite);
			p.setFont(f);
			p.setPen(kBlack);
			p.drawText(nx, baseline, name);
			if (hilite) invertRect(p, nameBox);
			if (!part.enabled) grayOut(p, nameBox);
			p.restore();
		}
		return;
	}
	if (part.showName) {
		drawName(p, part, name, r, part.style == PartStyle::Standard || part.style == PartStyle::Default);
	}
	if (hilite) {
		invertPath(p, shape);
	}
}

/* ---- fields ---- */

struct CardRenderer::Layout {
	QString text;
	std::vector<QFont> fonts;
	std::vector<int> fontOf; /* per character */
	struct Line {
		int start = 0, end = 0;
		int top = 0, baseline = 0, height = 0, width = 0;
	};
	std::vector<Line> lines;
	int height = 0;
};

QRect CardRenderer::scrollBarRect(const Part &part) {
	const QRect r = toQRect(part.rect);
	return QRect(r.right() + 1 - kScrollWidth, r.top(), kScrollWidth, r.height());
}

static QRect fieldContentRect(const Part &part) {
	QRect r = toQRect(part.rect).adjusted(1, 1, -1, -1);
	if (part.style == PartStyle::Shadow) {
		r.adjust(0, 0, -kFieldShadow, -kFieldShadow);
	} else if (part.style == PartStyle::Scrolling) {
		r.setRight(r.right() - kScrollWidth + 1);
	}
	return r;
}

QRect CardRenderer::fieldTextRect(const Part &part) {
	const QRect c = fieldContentRect(part);
	return QRect(QPoint(c.left() + 3 + (part.wideMargins ? 5 : 0), c.top() + (part.wideMargins ? 4 : 0)),
		QPoint(c.right() - 3 - (part.wideMargins ? 3 : 0), c.bottom()));
}

CardRenderer::Layout CardRenderer::layout(const Card &card, const Part &part, bool background, int width) {
	Layout l;
	const PartContent *content = partText(m_stack, card, part, background);
	if (content) {
		l.text = toQString(content->text);
	}
	std::map<std::tuple<int, int, int>, int> fontIndex;
	auto fontFor = [&](int id, int size, int style) {
		auto key = std::make_tuple(id, size, style);
		auto it = fontIndex.find(key);
		if (it != fontIndex.end()) return it->second;
		l.fonts.push_back(font(id, size, style));
		return fontIndex[key] = int(l.fonts.size()) - 1;
	};
	const int base = fontFor(part.fontId, part.textSize, part.textStyle);
	l.fontOf.assign(size_t(l.text.size()), base);
	if (content) {
		for (size_t i = 0; i < content->runs.size(); i++) {
			const StyleRun &run = content->runs[i];
			const int end = i + 1 < content->runs.size() ? content->runs[i + 1].offset : int(l.text.size());
			int index = base;
			auto s = m_stack.styles.find(run.styleId);
			if (s != m_stack.styles.end()) {
				const TextStyle &ts = s->second;
				index = fontFor(ts.fontId >= 0 ? ts.fontId : part.fontId, ts.size > 0 ? ts.size : part.textSize,
					ts.style >= 0 ? ts.style : part.textStyle);
			}
			for (int c = std::max(run.offset, 0); c < std::min(end, int(l.text.size())); c++) {
				l.fontOf[size_t(c)] = index;
			}
		}
	}
	std::vector<QFontMetrics> metrics;
	for (const QFont &f : l.fonts) metrics.emplace_back(f);
	auto advance = [&](int i) {
		return metrics[size_t(l.fontOf[size_t(i)])].horizontalAdvance(l.text[i]);
	};
	const bool fixed = part.fixedLineHeight && part.lineHeight > 0;
	int y = 0;
	auto addLine = [&](int start, int end) {
		Layout::Line line;
		line.start = start;
		line.end = end;
		int ascent = metrics[size_t(base)].ascent(), descent = metrics[size_t(base)].descent();
		int leading = metrics[size_t(base)].leading();
		if (start < end) {
			ascent = descent = 0;
			for (int i = start; i < end; i++) {
				const QFontMetrics &m = metrics[size_t(l.fontOf[size_t(i)])];
				ascent = std::max(ascent, m.ascent());
				descent = std::max(descent, m.descent());
				leading = std::max(leading, m.leading());
			}
		}
		for (int i = start; i < end; i++) line.width += advance(i);
		line.top = y;
		if (fixed) {
			line.height = part.lineHeight;
			line.baseline = y + part.lineHeight - part.lineHeight / 4;
		} else {
			line.height = ascent + descent + std::max(leading, 0);
			line.baseline = y + ascent;
		}
		y += line.height;
		l.lines.push_back(line);
	};
	const int n = int(l.text.size());
	int i = 0;
	while (l.lines.size() < 100000) {
		int pe = int(l.text.indexOf(QChar('\r'), i));
		if (pe < 0) pe = n;
		if (i == pe) {
			addLine(i, pe);
		}
		int ls = i;
		while (ls < pe) {
			int x = 0, j = ls, lastBreak = -1;
			while (j < pe) {
				const int w = advance(j);
				if (!part.dontWrap && x + w > width && j > ls && l.text[j] != ' ') break;
				x += w;
				if (l.text[j] == ' ') lastBreak = j + 1;
				j++;
			}
			int le = j < pe ? (lastBreak > ls ? lastBreak : j) : pe;
			addLine(ls, le);
			ls = le;
		}
		if (pe >= n) break;
		i = pe + 1;
		if (i == n) {
			addLine(n, n); /* text ending in a return has an empty last line */
			break;
		}
	}
	l.height = y;
	return l;
}

int CardRenderer::fieldTextHeight(const Card &card, const Part &part, bool background) {
	const QRect t = fieldTextRect(part);
	return layout(card, part, background, t.width()).height;
}

int CardRenderer::fieldLineHeight(const Card &card, const Part &part, bool background) {
	if (part.fixedLineHeight && part.lineHeight > 0) return part.lineHeight;
	const Layout l = layout(card, part, background, fieldTextRect(part).width());
	return l.lines.empty() ? 16 : std::max(l.lines[0].height, 1);
}

bool CardRenderer::wordAtPoint(const Card &card, const Part &part, bool background,
		int x, int y, int scroll, std::string &word, int &lineNumber,
		int &charStart, int &charEnd) {
	word.clear();
	lineNumber = 0;
	charStart = charEnd = 0;
	const QRect textRect = fieldTextRect(part);
	const Layout l = layout(card, part, background, textRect.width());
	if (l.lines.empty() || l.text.isEmpty()) return false;
	std::vector<QFontMetrics> metrics;
	metrics.reserve(l.fonts.size());
	for (const QFont &f : l.fonts) metrics.emplace_back(f);
	const int relY = y + scroll - textRect.top();
	int lineIndex = -1;
	for (size_t i = 0; i < l.lines.size(); i++) {
		const Layout::Line &line = l.lines[i];
		if (relY >= line.top && relY < line.top + std::max(line.height, 1)) {
			lineIndex = int(i);
			break;
		}
	}
	if (lineIndex < 0) return false;
	const Layout::Line &line = l.lines[size_t(lineIndex)];
	if (line.start >= line.end) return false;
	int x0 = textRect.left();
	if (part.textAlign == Align::Center) x0 += (textRect.width() - line.width) / 2;
	else if (part.textAlign == Align::Right) x0 += textRect.width() - line.width;
	const int relX = x - x0;
	int pos = line.end - 1;
	int pen = 0;
	for (int i = line.start; i < line.end; i++) {
		const int fi = l.fontOf[size_t(i)];
		const int adv = metrics[size_t(fi)].horizontalAdvance(l.text[i]);
		if (relX < pen + adv || i + 1 == line.end) {
			pos = i;
			break;
		}
		pen += adv;
	}
	auto isWord = [](QChar c) {
		return c.isLetterOrNumber() || c == '\'' || c == '_';
	};
	if (!isWord(l.text[pos])) return false;
	int a = pos, b = pos + 1;
	while (a > line.start && isWord(l.text[a - 1])) a--;
	while (b < line.end && isWord(l.text[b])) b++;
	const QString selected = l.text.mid(a, b - a);
	if (selected.isEmpty()) return false;
	word = fromQString(selected);
	lineNumber = lineIndex + 1;
	charStart = a + 1;
	charEnd = b;
	return true;
}

void CardRenderer::drawField(QPainter &p, const Card &card, const Part &part, bool background,
		int scroll, int selectionFrom, int selectionTo) {
	const QRect r = toQRect(part.rect);
	if (r.isEmpty()) return;
	switch (part.style) {
	case PartStyle::Opaque:
		p.fillRect(r, kWhite);
		break;
	case PartStyle::Rectangle:
	case PartStyle::Scrolling:
		p.fillRect(r, kWhite);
		frameRect(p, r);
		break;
	case PartStyle::Shadow: {
		const QRect frame = r.adjusted(0, 0, -kFieldShadow, -kFieldShadow);
		p.fillRect(frame, kWhite);
		frameRect(p, frame);
		p.fillRect(QRect(frame.left() + kFieldShadowShift, frame.bottom() + 1, frame.width() - kFieldShadowShift + kFieldShadow, kFieldShadow), kBlack);
		p.fillRect(QRect(frame.right() + 1, frame.top() + kFieldShadowShift, kFieldShadow, frame.height() - kFieldShadowShift + kFieldShadow), kBlack);
		break;
	}
	default:
		break;
	}
	const QRect content = fieldContentRect(part);
	const QRect textRect = fieldTextRect(part);
	const Layout l = layout(card, part, background, textRect.width());
	p.save();
	p.setClipRect(content);
	if (part.showLines && part.style != PartStyle::Scrolling) {
		const int lineHeight = part.lineHeight > 0 ? part.lineHeight : 16;
		int baseline = textRect.top() - scroll - lineHeight / 4;
		for (size_t i = 0; baseline + 2 <= content.bottom() + 1 && i < 10000; i++) {
			baseline = i < l.lines.size() ? textRect.top() + l.lines[i].baseline - scroll : baseline + lineHeight;
			if (baseline + 1 < content.top()) continue;
			if (baseline + 2 > content.bottom() + 1) break;
			/* a dotted line: every other pixel */
			for (int x = content.left(); x <= content.right(); x++) {
				if (((x + baseline + 1) & 1) == 0) p.fillRect(QRect(x, baseline + 1, 1, 1), kBlack);
			}
		}
	}
	for (size_t li = 0; li < l.lines.size(); li++) {
		const Layout::Line &line = l.lines[li];
		const int top = textRect.top() + line.top - scroll;
		if (top > content.bottom()) break;
		if (top + line.height < content.top()) continue;
		int x = textRect.left();
		if (part.textAlign == Align::Center) x += (textRect.width() - line.width) / 2;
		else if (part.textAlign == Align::Right) x += textRect.width() - line.width;
		const int baseline = textRect.top() + line.baseline - scroll;
		int i = line.start;
		while (i < line.end) {
			const int fi = l.fontOf[size_t(i)];
			int j = i;
			while (j < line.end && l.fontOf[size_t(j)] == fi) j++;
			QString segment = l.text.mid(i, j - i);
			const QFont &f = l.fonts[size_t(fi)];
			p.setFont(f);
			p.setPen(kBlack);
			p.drawText(x, baseline, segment);
			x += QFontMetrics(f).horizontalAdvance(segment);
			i = j;
		}
		/* autoSelect lists and HyperTalk's Select show their selected lines inverted */
		const bool autoSelected = part.autoSelect && part.selectedLine > 0
			&& int(li) + 1 >= part.selectedLine
			&& int(li) + 1 <= std::max<int>(part.titleWidth, part.selectedLine);
		const bool textSelected = selectionFrom > 0 && int(li) + 1 >= selectionFrom
			&& int(li) + 1 <= selectionTo;
		if (autoSelected || textSelected) {
			invertRect(p, QRect(content.left(), top, content.width(), line.height));
		}
	}
	p.restore();

	if (part.style == PartStyle::Scrolling) {
		const QRect bar = scrollBarRect(part);
		frameRect(p, bar);
		const QRect up(bar.left(), bar.top(), bar.width(), kScrollArrow + 1);
		const QRect down(bar.left(), bar.bottom() - kScrollArrow, bar.width(), kScrollArrow + 1);
		frameRect(p, up);
		frameRect(p, down);
		const QRect track(bar.left() + 1, up.bottom() + 1, bar.width() - 2, down.top() - up.bottom() - 1);
		const int visible = content.height();
		const bool scrollable = l.height > visible - (part.wideMargins ? 4 : 0);
		if (track.height() > 0) {
			p.fillRect(track, kWhite);
			if (scrollable) {
				p.fillRect(track, gray(kBlack));
				const int range = std::max(l.height - visible, 1);
				const int knobTravel = std::max(track.height() - kScrollArrow, 0);
				const int ky = track.top() + int(double(std::clamp(scroll, 0, range)) / range * knobTravel);
				const QRect knob(bar.left(), ky - 1, bar.width(), kScrollArrow + 1);
				p.fillRect(knob.adjusted(1, 1, -1, -1), kWhite);
				frameRect(p, knob.intersected(QRect(bar.left(), up.bottom(), bar.width(), down.top() - up.bottom() + 1)));
			}
		}
		/* outlined arrows, as System 7 drew them */
		auto arrow = [&](const QRect &box, bool pointsUp) {
			const int cx = box.left() + box.width() / 2, h = 10;
			const int top = box.top() + (box.height() - h) / 2;
			QPolygon poly;
			if (pointsUp) {
				poly << QPoint(cx, top) << QPoint(cx + 5, top + 5) << QPoint(cx + 2, top + 5)
					<< QPoint(cx + 2, top + 9) << QPoint(cx - 2, top + 9) << QPoint(cx - 2, top + 5)
					<< QPoint(cx - 5, top + 5);
			} else {
				poly << QPoint(cx, top + 9) << QPoint(cx + 5, top + 4) << QPoint(cx + 2, top + 4)
					<< QPoint(cx + 2, top) << QPoint(cx - 2, top) << QPoint(cx - 2, top + 4)
					<< QPoint(cx - 5, top + 4);
			}
			p.setPen(scrollable ? kBlack : kBlack);
			p.setBrush(Qt::NoBrush);
			p.drawPolygon(poly);
		};
		arrow(up, true);
		arrow(down, false);
		if (!scrollable) {
			grayOut(p, up.adjusted(1, 1, -1, -1));
			grayOut(p, down.adjusted(1, 1, -1, -1));
		}
	}
}

} // namespace zaccard
