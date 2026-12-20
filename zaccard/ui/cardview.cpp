#include "cardview.h"

#include "zaccardwindow.h"

#include <QApplication>
#include <QCursor>
#include <QInputDialog>
#include <QKeyEvent>
#include <QMenu>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPixmap>
#include <QRandomGenerator>
#include <QTextBlock>
#include <QTextCharFormat>
#include <QTextCursor>
#include <QTextDocument>
#include <QTextEdit>
#include <QWheelEvent>
#include <algorithm>
#include <cmath>
#include <vector>

using namespace zaccard;

MaskedBitmap CardView::s_pixelClipboard;
std::vector<uint8_t> CardView::s_pixelSelected;
QPoint CardView::s_pixelClipboardOrigin;
bool CardView::s_hasPixelClipboard = false;
bool CardView::s_pixelClipboardCurrent = false;

namespace {

/* Window-event type ZacCard sends to a captured XCMD window while the mouse
 * moves with the button held (see Windows TrackControl thumb dragging). */
constexpr int16_t kXcmdDragMoveEvent = 1002;
constexpr int16_t kXcmdWheelEvent = 1003;

uint16_t macEventModifiers(Qt::KeyboardModifiers modifiers) {
	uint16_t out = 0;
	if (modifiers & Qt::ShiftModifier) out |= 0x0200;   // shiftKey
	if (modifiers & (Qt::ControlModifier | Qt::MetaModifier)) out |= 0x0100; // cmdKey
	if (modifiers & Qt::AltModifier) out |= 0x0800;      // optionKey
	return out;
}

int16_t macVirtualKey(int key) {
	switch (key) {
	case Qt::Key_A: return 0x00; case Qt::Key_S: return 0x01;
	case Qt::Key_D: return 0x02; case Qt::Key_F: return 0x03;
	case Qt::Key_H: return 0x04; case Qt::Key_G: return 0x05;
	case Qt::Key_Z: return 0x06; case Qt::Key_X: return 0x07;
	case Qt::Key_C: return 0x08; case Qt::Key_V: return 0x09;
	case Qt::Key_B: return 0x0B; case Qt::Key_Q: return 0x0C;
	case Qt::Key_W: return 0x0D; case Qt::Key_E: return 0x0E;
	case Qt::Key_R: return 0x0F; case Qt::Key_Y: return 0x10;
	case Qt::Key_T: return 0x11; case Qt::Key_1: return 0x12;
	case Qt::Key_2: return 0x13; case Qt::Key_3: return 0x14;
	case Qt::Key_4: return 0x15; case Qt::Key_6: return 0x16;
	case Qt::Key_5: return 0x17; case Qt::Key_Equal: return 0x18;
	case Qt::Key_9: return 0x19; case Qt::Key_7: return 0x1A;
	case Qt::Key_Minus: return 0x1B; case Qt::Key_8: return 0x1C;
	case Qt::Key_0: return 0x1D; case Qt::Key_BracketRight: return 0x1E;
	case Qt::Key_O: return 0x1F; case Qt::Key_U: return 0x20;
	case Qt::Key_BracketLeft: return 0x21; case Qt::Key_I: return 0x22;
	case Qt::Key_P: return 0x23; case Qt::Key_Return: return 0x24;
	case Qt::Key_Enter: return 0x4C; case Qt::Key_L: return 0x25;
	case Qt::Key_J: return 0x26; case Qt::Key_Apostrophe: return 0x27;
	case Qt::Key_K: return 0x28; case Qt::Key_Semicolon: return 0x29;
	case Qt::Key_Backslash: return 0x2A; case Qt::Key_Comma: return 0x2B;
	case Qt::Key_Slash: return 0x2C; case Qt::Key_N: return 0x2D;
	case Qt::Key_M: return 0x2E; case Qt::Key_Period: return 0x2F;
	case Qt::Key_Tab: return 0x30; case Qt::Key_Space: return 0x31;
	case Qt::Key_Backspace: return 0x33; case Qt::Key_Escape: return 0x35;
	case Qt::Key_Left: return 0x7B; case Qt::Key_Right: return 0x7C;
	case Qt::Key_Down: return 0x7D; case Qt::Key_Up: return 0x7E;
	case Qt::Key_Delete: return 0x75;
	case Qt::Key_Home: return 0x73; case Qt::Key_End: return 0x77;
	case Qt::Key_PageUp: return 0x74; case Qt::Key_PageDown: return 0x79;
	default: return -1;
	}
}

uint32_t macKeyMessage(QKeyEvent *event, bool down) {
	const int16_t code = macVirtualKey(event->key());
	if (code < 0) return 0;
	uint32_t character = 0;
	switch (event->key()) {
	case Qt::Key_Return: case Qt::Key_Enter: character = 13; break;
	case Qt::Key_Tab: character = 9; break;
	case Qt::Key_Backspace: character = 8; break;
	case Qt::Key_Escape: character = 27; break;
	case Qt::Key_Delete: character = 127; break;
	case Qt::Key_Left: character = 0x1C; break;
	case Qt::Key_Right: character = 0x1D; break;
	case Qt::Key_Up: character = 0x1E; break;
	case Qt::Key_Down: character = 0x1F; break;
	default: {
		const QByteArray text = event->text().toLatin1();
		if (!text.isEmpty()) character = static_cast<uint8_t>(text.at(0));
		break;
	}
	}
	const uint32_t message = (uint32_t(uint8_t(code)) << 8) | character;
	return down ? message : (uint32_t(uint8_t(code)) << 8);
}

bool paintTool(Tool tool) {
	switch (tool) {
	case Tool::Pencil: case Tool::Brush: case Tool::Eraser: case Tool::Line:
	case Tool::Rectangle: case Tool::Bucket: case Tool::Oval: case Tool::Spray:
	case Tool::RoundRect: case Tool::Text: case Tool::Curve:
	case Tool::RegularPolygon: case Tool::Polygon:
		return true;
	default:
		return false;
	}
}

/* HyperCard's browse cursor: the classic Macintosh 16x16 "Finger" cursor,
 * a white hand with the index finger pointing.  HyperCard's Browse tool
 * icon uses the same hand. */
QCursor handCursor() {
	static const QCursor cursor = [] {
		static const unsigned char kImage[32] = {
			0x03, 0x00, 0x04, 0x80, 0x04, 0x80, 0x04, 0x80,
			0x04, 0xe0, 0x04, 0xb8, 0x64, 0xae, 0x94, 0xaa,
			0x8c, 0x0a, 0x44, 0x02, 0x24, 0x02, 0x20, 0x02,
			0x10, 0x04, 0x08, 0x04, 0x04, 0x08, 0x04, 0x08
		};
		static const unsigned char kMask[32] = {
			0x03, 0x00, 0x07, 0x80, 0x07, 0x80, 0x07, 0x80,
			0x07, 0xe0, 0x07, 0xf8, 0x67, 0xfe, 0xf7, 0xfe,
			0xff, 0xfe, 0x7f, 0xfe, 0x3f, 0xfe, 0x3f, 0xfe,
			0x1f, 0xfc, 0x0f, 0xfc, 0x07, 0xf8, 0x07, 0xf8
		};
		QImage image(16, 16, QImage::Format_ARGB32);
		image.fill(Qt::transparent);
		for (int y = 0; y < 16; ++y) {
			for (int x = 0; x < 16; ++x) {
				const int byte = y * 2 + x / 8;
				const int bit = 7 - (x % 8);
				if ((kMask[byte] >> bit) & 1) {
					image.setPixelColor(x, y,
						((kImage[byte] >> bit) & 1) ? Qt::black : Qt::white);
				}
			}
		}
		return QCursor(QPixmap::fromImage(image), 7, 0);
	}();
	return cursor;
}

int partNextId(const Layer &layer) {
	int id = std::max(layer.nextPartId, 1);
	for (const Part &part : layer.parts) {
		id = std::max(id, part.id + 1);
	}
	return id;
}

/* Fallback 8x8 patterns when a synthetic/minimal stack has no pattern
 * table. Real HyperCard stacks bring their own 40 patterns; these are
 * original approximations of the standard palette categories. */
uint8_t fallbackPatternRow(int pattern, int row) {
	static const uint8_t base[8][8] = {
		{ 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00 }, /* white */
		{ 0x80, 0x00, 0x08, 0x00, 0x80, 0x00, 0x08, 0x00 }, /* sparse dots */
		{ 0xAA, 0x55, 0xAA, 0x55, 0xAA, 0x55, 0xAA, 0x55 }, /* 50% checker */
		{ 0x88, 0x22, 0x88, 0x22, 0x88, 0x22, 0x88, 0x22 }, /* 25% gray */
		{ 0xDD, 0x77, 0xDD, 0x77, 0xDD, 0x77, 0xDD, 0x77 }, /* 75% gray */
		{ 0x88, 0x88, 0x88, 0x88, 0x88, 0x88, 0x88, 0x88 }, /* vertical lines */
		{ 0xFF, 0x00, 0x00, 0x00, 0xFF, 0x00, 0x00, 0x00 }, /* horizontal lines */
		{ 0xCC, 0xCC, 0x33, 0x33, 0xCC, 0xCC, 0x33, 0x33 }, /* small checks */
	};
	if (pattern == 1) return 0x00;
	if (pattern == 12) return 0xFF;
	if (pattern == 22) return (row & 1) ? 0xAA : 0x55;
	const int p = ((pattern - 1) % 40 + 40) % 40;
	int idx = p % 8;
	int group = p / 8;
	uint8_t v = base[idx][(row + group * (idx == 5 || idx == 6 ? 0 : 2)) % 8];
	if (group == 1) v = uint8_t((v >> 1) | (v << 7));
	else if (group == 2) v = uint8_t(~v);
	else if (group == 3) v = uint8_t((v >> 4) | (v << 4));
	else if (group == 4) v = uint8_t(v ^ ((row & 1) ? 0xFF : 0x00));
	if (v == 0x00 && pattern != 1) v = uint8_t(0x80 >> (row % 8));
	return v;
}

/* 32 original brush stamps for `the brush` (1..32). */
const std::vector<QPoint> &brushOffsets(int brush) {
	static const std::array<std::vector<QPoint>, 32> shapes = [] {
		std::array<std::vector<QPoint>, 32> out;
		auto square = [](std::vector<QPoint> &v, int w, int h) {
			const int ox = (w - 1) / 2, oy = (h - 1) / 2;
			for (int y = 0; y < h; y++) for (int x = 0; x < w; x++) v.push_back({ x - ox, y - oy });
		};
		auto round = [](std::vector<QPoint> &v, double d) {
			const double r = std::max(0.5, d / 2.0);
			const int ri = int(std::ceil(r));
			for (int y = -ri; y <= ri; y++) for (int x = -ri; x <= ri; x++) {
				if (double(x * x + y * y) <= r * r) v.push_back({ x, y });
			}
		};
		auto stroke = [](std::vector<QPoint> &v, int x0, int y0, int x1, int y1, int thick = 1) {
			const int dx = std::abs(x1 - x0), sx = x0 < x1 ? 1 : -1;
			const int dy = -std::abs(y1 - y0), sy = y0 < y1 ? 1 : -1;
			int x = x0, y = y0, err = dx + dy;
			for (;;) {
				const int r = thick / 2;
				for (int oy = -r; oy <= r; oy++) for (int ox = -r; ox <= r; ox++) {
					v.push_back({ x + ox, y + oy });
				}
				if (x == x1 && y == y1) break;
				const int e2 = 2 * err;
				if (e2 >= dy) { err += dy; x += sx; }
				if (e2 <= dx) { err += dx; y += sy; }
			}
		};
		square(out[0], 1, 1);
		square(out[1], 2, 2);
		square(out[2], 3, 3);
		square(out[3], 4, 4);
		round(out[4], 2.0);
		round(out[5], 3.0);
		round(out[6], 4.0);
		round(out[7], 5.0);
		square(out[8], 5, 1);
		square(out[9], 7, 1);
		square(out[10], 9, 1);
		square(out[11], 11, 1);
		square(out[12], 1, 5);
		square(out[13], 1, 7);
		square(out[14], 1, 9);
		square(out[15], 1, 11);
		stroke(out[16], -2, 2, 2, -2, 1);
		stroke(out[17], -3, 3, 3, -3, 1);
		stroke(out[18], -4, 4, 4, -4, 1);
		stroke(out[19], -4, 4, 4, -4, 2);
		stroke(out[20], -2, -2, 2, 2, 1);
		stroke(out[21], -3, -3, 3, 3, 1);
		stroke(out[22], -4, -4, 4, 4, 1);
		stroke(out[23], -4, -4, 4, 4, 2);
		square(out[24], 5, 5);
		square(out[25], 7, 7);
		stroke(out[26], -4, 0, 4, 0, 1);
		stroke(out[27], 0, -4, 0, 4, 1);
		stroke(out[28], -4, 0, 4, 0, 3);
		stroke(out[29], 0, -4, 0, 4, 3);
		out[30] = { { -3, -2 }, { 2, -2 }, { -3, 2 }, { 2, 2 }, { 0, 0 } };
		out[31] = { { -4, -3 }, { -1, -4 }, { 2, -2 }, { 4, 1 }, { 1, 4 }, { -2, 2 }, { 0, 0 }, { -3, 3 } };
		return out;
	}();
	return shapes[size_t(std::clamp(brush, 1, 32) - 1)];
}

} // namespace

CardView::CardView(ZacCardWindow *window) : QWidget(window), m_window(window) {
	setFixedSize(window->stack().width, window->stack().height);
	setFocusPolicy(Qt::StrongFocus);
	setMouseTracking(true);
	m_repeat.setInterval(80);
	m_repeat.callOnTimeout(this, [this] { scrollStep(); });
	m_activity.start();
	m_hover.setInterval(150);
	m_hover.callOnTimeout(this, [this] {
		if (!m_hoverPart || m_editor || m_painting) return;
		const Layer &layer = m_hoverBackground
			? static_cast<const Layer &>(m_window->background())
			: static_cast<const Layer &>(m_window->card());
		const Part *part = layer.part(m_hoverPart);
		if (!part) {
			m_hoverPart = 0;
			return;
		}
		m_window->sendMessage(m_window->partRef(*part, m_hoverBackground), "mouseWithin");
	});
	m_hover.start();
	m_idleTimer.setInterval(1000);
	m_idleTimer.callOnTimeout(this, [this] {
		if (m_activity.elapsed() > 2000 && !m_editor && !m_painting && isActiveWindow()) {
			m_window->sendMessage(m_window->thisCard(), "idle");
		}
	});
	m_idleTimer.start();
	refresh();
}

QSize CardView::sizeHint() const {
	return QSize(m_window->stack().width, m_window->stack().height);
}

void CardView::refresh() {
	/* A selection belongs to one card and one layer.  Keep the pixel
	 * clipboard, but don't draw the marquee on the next card. */
	if (m_hasSelection && (m_selectionCard != m_window->card().id ||
			m_selBackground != m_window->renderState().editBackground)) {
		m_hasSelection = false;
		m_selecting = false;
		m_movingSelection = false;
		m_selectionCard = -1;
		m_selectionMask.clear();
		m_selectionOutline.clear();
		m_lassoPoints.clear();
	}
	m_image = m_window->renderer().render(m_window->currentCard(), m_window->renderState());
	update();
	if (underMouse()) updateCursor(mapFromGlobal(QCursor::pos()));
}

void CardView::playVisualEffects(
		const std::vector<zaccard::hypertalk::VisualEffect> &effects,
		const QImage &from, const QImage &to) {
	if (effects.empty() || from.isNull() || to.isNull() || !isVisible()) return;
	const auto solid = [](const QSize &size, const QColor &color) {
		QImage image(size, QImage::Format_RGB32);
		image.fill(color);
		return image;
	};
	const auto targetFor = [&](const std::string &image) {
		if (image == "black") return solid(to.size(), Qt::black);
		if (image == "white") return solid(to.size(), Qt::white);
		if (image == "gray") return solid(to.size(), QColor(128, 128, 128));
		if (image == "inverse") {
			QImage inverted = to;
			inverted.invertPixels();
			return inverted;
		}
		return to;
	};
	QImage current = from;
	for (const auto &effect : effects) {
		QImage target = targetFor(effect.image);
		if (target.size() != current.size()) target = target.scaled(current.size());
		int duration = effect.durationMs > 0 ? effect.durationMs : 150;
		if (effect.durationMs <= 0) {
			if (effect.speed == "very fast") duration = 45;
			else if (effect.speed == "fast") duration = 90;
			else if (effect.speed == "slow") duration = 220;
			else if (effect.speed == "very slow") duration = 330;
		}
		if (effect.effect == "plain") {
			current = target;
			continue;
		}
		const int frames = std::clamp(duration / 16, 3, 24);
		const int frameMs = std::max(1, duration / frames);
		for (int frameIndex = 1; frameIndex <= frames; frameIndex++) {
			const double t = double(frameIndex) / double(frames);
			const int w = current.width(), h = current.height();
			const std::string &name = effect.effect;
			QImage frame;
			if (name == "checkerboard") {
				frame = current.copy();
				const int cell = 16;
				const int cols = (w + cell - 1) / cell, rows = (h + cell - 1) / cell;
				const int total = std::max(1, cols * rows);
				QRegion region;
				for (int cy = 0; cy < rows; cy++) {
					for (int cx = 0; cx < cols; cx++) {
						const double order = double((cx * 7 + cy * 13) % total + 1) / double(total);
						if (order <= t) region += QRect(cx * cell, cy * cell, cell, cell);
					}
				}
				QPainter p(&frame);
				p.setClipRegion(region);
				p.drawImage(0, 0, target);
			} else if (name == "venetian blinds") {
				frame = current.copy();
				const int stripe = 24;
				QRegion region;
				for (int y = 0; y < h; y += stripe) {
					region += QRect(0, y, w, int(stripe * t));
				}
				QPainter p(&frame);
				p.setClipRegion(region);
				p.drawImage(0, 0, target);
			} else if (name == "iris open" || name == "iris close") {
				frame = name == "iris open" ? current.copy() : target.copy();
				const double maxR = std::hypot(w / 2.0, h / 2.0);
				const double radius = maxR * (name == "iris open" ? t : 1.0 - t);
				QPainterPath path;
				path.addEllipse(QPointF(w / 2.0, h / 2.0), radius, radius);
				QPainter p(&frame);
				p.setClipPath(path);
				p.drawImage(0, 0, name == "iris open" ? target : current);
			} else if (name == "barn door open" || name == "barn door close") {
				frame = name == "barn door open" ? current.copy() : target.copy();
				const double portion = name == "barn door open" ? t : 1.0 - t;
				const int width = int(w * portion);
				QPainter p(&frame);
				p.setClipRect(QRect((w - width) / 2, 0, width, h));
				p.drawImage(0, 0, name == "barn door open" ? target : current);
			} else if (name.rfind("wipe", 0) == 0) {
				frame = current.copy();
				QRect clip;
				if (name.find("left") != std::string::npos) clip = QRect(0, 0, int(w * t), h);
				else if (name.find("right") != std::string::npos) clip = QRect(w - int(w * t), 0, int(w * t), h);
				else if (name.find("up") != std::string::npos) clip = QRect(0, h - int(h * t), w, int(h * t));
				else clip = QRect(0, 0, w, int(h * t));
				QPainter p(&frame);
				p.setClipRect(clip);
				p.drawImage(0, 0, target);
			} else if (name.rfind("push", 0) == 0 || name.rfind("scroll", 0) == 0) {
				frame = current.copy();
				QPainter p(&frame);
				p.fillRect(frame.rect(), Qt::white);
				if (name.find("left") != std::string::npos) {
					p.drawImage(int(-w * t), 0, current);
					p.drawImage(int(w * (1 - t)), 0, target);
				} else if (name.find("right") != std::string::npos) {
					p.drawImage(int(w * t), 0, current);
					p.drawImage(int(-w * (1 - t)), 0, target);
				} else if (name.find("up") != std::string::npos) {
					p.drawImage(0, int(-h * t), current);
					p.drawImage(0, int(h * (1 - t)), target);
				} else {
					p.drawImage(0, int(h * t), current);
					p.drawImage(0, int(-h * (1 - t)), target);
				}
			} else if (name == "zoom in" || name == "zoom open") {
				frame = current.copy();
				QPainter p(&frame);
				const double scale = 0.2 + 0.8 * t;
				p.translate(w / 2.0, h / 2.0);
				p.scale(scale, scale);
				p.translate(-w / 2.0, -h / 2.0);
				p.drawImage(0, 0, target);
			} else if (name == "zoom out" || name == "zoom close") {
				frame = target.copy();
				QPainter p(&frame);
				const double scale = 1.0 - 0.8 * t;
				p.translate(w / 2.0, h / 2.0);
				p.scale(scale, scale);
				p.translate(-w / 2.0, -h / 2.0);
				p.drawImage(0, 0, current);
			} else if (name.rfind("shrink to", 0) == 0 || name.rfind("stretch from", 0) == 0) {
				const bool shrink = name.rfind("shrink", 0) == 0;
				frame = shrink ? target.copy() : current.copy();
				const double scale = shrink ? 1.0 - t : t;
				const int sw = std::max(1, int(w * scale)), sh = std::max(1, int(h * scale));
				int x = (w - sw) / 2, y = (h - sh) / 2;
				if (name.find("top") != std::string::npos) y = 0;
				else if (name.find("bottom") != std::string::npos) y = h - sh;
				QPainter p(&frame);
				p.drawImage(QRect(x, y, sw, sh), shrink ? current : target);
			} else {
				frame = current.copy();
				QPainter p(&frame);
				p.setOpacity(t);
				p.drawImage(0, 0, target);
			}
			m_transitionImage = frame;
			m_transitionActive = true;
			update();
			QElapsedTimer timer;
			timer.start();
			while (timer.elapsed() < frameMs) {
				QApplication::processEvents(QEventLoop::AllEvents, 5);
			}
		}
		current = target;
	}
	m_transitionActive = false;
	m_transitionImage = QImage();
	update();
}

bool CardView::importMacPaint(const QByteArray &data, QString &error) {
	constexpr int kHeader = 512, kWidth = 576, kHeight = 720, kRowBytes = 72;
	constexpr int kImageBytes = kHeight * kRowBytes;
	if (data.size() < kHeader + kImageBytes) {
		error = "Bad data in MacPaint file.";
		return false;
	}
	const auto *bytes = reinterpret_cast<const uint8_t *>(data.constData());
	const uint32_t version = (uint32_t(bytes[0]) << 24) | (uint32_t(bytes[1]) << 16)
		| (uint32_t(bytes[2]) << 8) | uint32_t(bytes[3]);
	if (version > 2) {
		error = "Bad data in MacPaint file.";
		return false;
	}
	Stack &stack = m_window->stack();
	const int w = stack.width, h = stack.height;
	if (w <= 0 || h <= 0) {
		error = "Can't import paint into an empty card.";
		return false;
	}
	const int cw = std::min(w, kWidth), ch = std::min(h, kHeight);
	m_window->beginUndo("Import Paint");
	MaskedBitmap *bitmap = paintBitmap();
	if (!bitmap) {
		error = "Not enough memory to import paint.";
		return false;
	}
	for (int y = 0; y < ch; y++) {
		for (int x = 0; x < cw; x++) {
			const size_t to = size_t(y) * size_t(w) + size_t(x);
			const uint8_t byte = bytes[kHeader + y * kRowBytes + x / 8];
			const bool black = (byte & (0x80 >> (x & 7))) != 0;
			bitmap->image[to] = black ? 1 : 0;
			bitmap->mask[to] = 1;
		}
	}
	m_selectionMask.assign(size_t(w) * size_t(h), 0);
	for (int y = 0; y < ch; y++) {
		for (int x = 0; x < cw; x++) m_selectionMask[size_t(y) * size_t(w) + size_t(x)] = 1;
	}
	m_selectionOutline = { QPoint(0, 0), QPoint(cw - 1, 0), QPoint(cw - 1, ch - 1),
		QPoint(0, ch - 1) };
	m_selectionRect = QRect(0, 0, cw, ch);
	m_hasSelection = true;
	m_selecting = false;
	m_movingSelection = false;
	m_selectionTool = Tool::Select;
	m_selectionCard = m_window->card().id;
	m_selBackground = m_window->renderState().editBackground;
	m_selStart = QPoint(0, 0);
	m_selCurrent = QPoint(cw - 1, ch - 1);
	m_window->renderer().invalidatePicture(editLayer().bitmapId);
	m_window->touch();
	refresh();
	error.clear();
	return true;
}

void CardView::flash(int times) {
	for (int i = 0; i < std::clamp(times, 1, 20); i++) {
		for (int phase = 0; phase < 2; phase++) {
			m_flashInverted = phase == 0;
			update();
			QApplication::processEvents(QEventLoop::AllEvents, 5);
			QElapsedTimer timer;
			timer.start();
			while (timer.elapsed() < 35) {
				QApplication::processEvents(QEventLoop::AllEvents, 5);
			}
		}
	}
	m_flashInverted = false;
	update();
}

void CardView::paintEvent(QPaintEvent *) {
	QPainter p(this);
	if (m_transitionActive) {
		p.drawImage(0, 0, m_transitionImage);
		return;
	}
	p.drawImage(0, 0, m_image);
	/* `picture ...,rect` windows are borderless rectangles drawn in card
	 * window coordinates, above the card they belong to. */
	for (const std::unique_ptr<ZacPictureWindow> &pw : m_window->pictureWindows()) {
		if (!pw || !pw->visible || pw->style != "rect" || pw->image.isNull()) continue;
		std::vector<int> values;
		size_t start = 0;
		bool parsed = !pw->rect.empty();
		for (size_t i = 0; i <= pw->rect.size() && parsed; i++) {
			if (i == pw->rect.size() || pw->rect[i] == ',') {
				double n = 0;
				if (!zaccard::hypertalk::toNumber(pw->rect.substr(start, i - start), n)) parsed = false;
				else values.push_back(int(n));
				start = i + 1;
			}
		}
		if (!parsed || values.size() < 4) continue;
		const QRect windowRect(values[0], values[1], values[2] - values[0], values[3] - values[1]);
		const QRect target = windowRect.normalized().intersected(rect());
		if (target.isEmpty()) continue;
		p.save();
		p.setClipRect(target);
		p.fillRect(target, Qt::white);
		const double factor = std::pow(2.0, pw->scale);
		const int drawX = int(std::lround(windowRect.left() - pw->scrollX * factor));
		const int drawY = int(std::lround(windowRect.top() - pw->scrollY * factor));
		if (pw->scale != 0) {
			const int w = int(std::lround(pw->image.width() * factor));
			const int h = int(std::lround(pw->image.height() * factor));
			p.drawImage(QRect(drawX, drawY, w, h), pw->image);
		} else {
			p.drawImage(drawX, drawY, pw->image);
		}
		p.restore();
		if (windowRect.width() > 0 && windowRect.height() > 0) {
			p.fillRect(QRect(windowRect.left(), windowRect.top(), windowRect.width(), 1), Qt::black);
			p.fillRect(QRect(windowRect.left(), windowRect.bottom() - 1, windowRect.width(), 1), Qt::black);
			p.fillRect(QRect(windowRect.left(), windowRect.top(), 1, windowRect.height()), Qt::black);
			p.fillRect(QRect(windowRect.right() - 1, windowRect.top(), 1, windowRect.height()), Qt::black);
		}
	}
	if (m_showPreview) {
		p.setBrush(Qt::NoBrush);
		p.setPen(QPen(Qt::white, 1, Qt::DotLine));
		p.drawRect(m_preview.adjusted(-1, -1, 1, 1));
		p.setPen(QPen(Qt::black, 1, Qt::DotLine));
		p.drawRect(m_preview);
	}
	if (m_polygonActive && !m_polygon.empty()) {
		p.setBrush(Qt::NoBrush);
		p.setPen(QPen(Qt::white, 1, Qt::DotLine));
		for (size_t i = 1; i < m_polygon.size(); i++) p.drawLine(m_polygon[i - 1], m_polygon[i]);
		p.setPen(QPen(Qt::black, 1, Qt::DotLine));
		for (size_t i = 1; i < m_polygon.size(); i++) p.drawLine(m_polygon[i - 1], m_polygon[i]);
	}
	for (const QRect &r : m_window->groupOutlines()) {
		p.setBrush(Qt::NoBrush);
		p.setPen(QPen(Qt::white, 1, Qt::DotLine));
		p.drawRect(r.adjusted(-1, -1, 1, 1));
		p.setPen(QPen(Qt::black, 1, Qt::DashLine));
		p.drawRect(r);
	}
	if (const QRect selected = m_window->addColorSelectionRect(); !selected.isEmpty()) {
		p.setBrush(Qt::NoBrush);
		p.setPen(QPen(Qt::white, 1, Qt::DotLine));
		p.drawRect(selected.adjusted(-1, -1, 1, 1));
		p.setPen(QPen(Qt::black, 1, Qt::DashLine));
		p.drawRect(selected);
	}
	if (m_hasSelection || m_selecting) {
		p.setBrush(Qt::NoBrush);
		const auto outline = [&] {
			std::vector<QPoint> points;
			if (m_selecting && m_selectionTool == Tool::Select) {
				const QRect r = QRect(m_selStart, m_selCurrent).normalized();
				points = { r.topLeft(), r.topRight(), r.bottomRight(), r.bottomLeft() };
			} else if (m_selecting) {
				points = m_lassoPoints;
			} else {
				points = m_selectionOutline;
			}
			return points;
		}();
		if (outline.size() >= 2) {
			p.setPen(QPen(Qt::white, 1, Qt::DotLine));
			for (size_t i = 1; i < outline.size(); i++) p.drawLine(outline[i - 1], outline[i]);
			p.setPen(QPen(Qt::black, 1, Qt::DashLine));
			for (size_t i = 1; i < outline.size(); i++) p.drawLine(outline[i - 1], outline[i]);
		}
	}
	if (m_flashInverted) {
		p.setCompositionMode(QPainter::CompositionMode_Difference);
		p.fillRect(rect(), Qt::white);
		p.setCompositionMode(QPainter::CompositionMode_SourceOver);
	}
}

const Part *CardView::partAt(QPoint p, bool &background) const {
	const Card &card = m_window->card();
	for (auto it = card.parts.rbegin(); it != card.parts.rend(); ++it) {
		if (it->visible && it->rect.contains(p.x(), p.y())) {
			background = false;
			return &*it;
		}
	}
	const Background &bg = m_window->background();
	for (auto it = bg.parts.rbegin(); it != bg.parts.rend(); ++it) {
		if (it->visible && it->rect.contains(p.x(), p.y())) {
			background = true;
			return &*it;
		}
	}
	return nullptr;
}

void CardView::scrollField(bool background, int partId, int delta) {
	const Layer &layer = background ? static_cast<const Layer &>(m_window->background())
		: static_cast<const Layer &>(m_window->card());
	const Part *part = layer.part(partId);
	if (!part) return;
	CardRenderer &r = m_window->renderer();
	const int height = r.fieldTextHeight(m_window->card(), *part, background);
	const int visible = CardRenderer::fieldTextRect(*part).height();
	int &scroll = m_window->renderState().fieldScroll[{ background, partId }];
	scroll = std::clamp(scroll + delta, 0, std::max(height - visible, 0));
	refresh();
}

void CardView::scrollStep() {
	if (!m_inside) return;
	const Layer &layer = m_trackBackground ? static_cast<const Layer &>(m_window->background())
		: static_cast<const Layer &>(m_window->card());
	const Part *part = layer.part(m_trackPart);
	if (!part) return;
	const int line = m_window->renderer().fieldLineHeight(m_window->card(), *part, m_trackBackground);
	const int page = std::max(CardRenderer::fieldTextRect(*part).height() - line, line);
	switch (m_track) {
	case Track::ScrollUp: scrollField(m_trackBackground, m_trackPart, -line); break;
	case Track::ScrollDown: scrollField(m_trackBackground, m_trackPart, line); break;
	case Track::PageUp: scrollField(m_trackBackground, m_trackPart, -page); break;
	case Track::PageDown: scrollField(m_trackBackground, m_trackPart, page); break;
	default: break;
	}
}

void CardView::popup(const Part &part, bool background) {
	const PartContent *content = partText(m_window->stack(), m_window->card(), part, background);
	const QStringList items = content ? toQString(content->text).split('\r') : QStringList();
	QMenu menu(this);
	for (int i = 0; i < items.size(); i++) {
		QAction *a = menu.addAction(items[i]);
		a->setCheckable(true);
		a->setChecked(i + 1 == part.selectedLine);
		a->setData(i + 1);
	}
	const QPoint at = mapToGlobal(QPoint(part.rect.left + part.titleWidth, part.rect.top));
	if (QAction *chosen = menu.exec(at)) {
		const_cast<Part &>(part).selectedLine = chosen->data().toInt();
	}
}

Layer &CardView::editLayer() {
	if (m_window->renderState().editBackground) {
		return *m_window->stack().background(m_window->card().backgroundId);
	}
	return m_window->card();
}

MaskedBitmap *CardView::paintBitmap() {
	Stack &stack = m_window->stack();
	Layer &layer = editLayer();
	if (layer.bitmapId == 0) {
		layer.bitmapId = stack.nextBitmapId();
		MaskedBitmap white;
		white.width = stack.width;
		white.height = stack.height;
		white.image.assign(size_t(stack.width) * size_t(stack.height), 0);
		white.mask.assign(white.image.size(), 1);
		stack.bitmaps[layer.bitmapId] = std::move(white);
	}
	std::string error;
	MaskedBitmap *bitmap = stack.editableBitmap(layer.bitmapId, error);
	if (!bitmap) {
		qWarning().noquote() << "The picture couldn't be painted:" << toQString(error);
	}
	return bitmap;
}

void CardView::stampPixel(MaskedBitmap *bitmap, int x, int y, bool erase) {
	if (!bitmap || x < 0 || y < 0 || x >= bitmap->width || y >= bitmap->height) return;
	const size_t at = size_t(y) * size_t(bitmap->width) + size_t(x);
	if (erase) {
		bitmap->image[at] = 0;
		/* A card picture is transparent where erased, so the
		 * background shows through; a background picture goes white. */
		bitmap->mask[at] = m_paintBackground ? 1 : 0;
	} else {
		bitmap->image[at] = 1;
		bitmap->mask[at] = 1;
	}
}

bool CardView::patternBit(int x, int y) const {
	const int pattern = std::clamp(m_window->renderState().pattern, 1, 40);
	const auto &rows = m_window->stack().patterns[size_t(pattern - 1)];
	bool any = false;
	for (int row = 0; row < 8; row++) {
		if (rows[size_t(row)] != 0) { any = true; break; }
	}
	const int py = ((y % 8) + 8) % 8;
	const uint8_t byte = any ? rows[size_t(py)] : fallbackPatternRow(pattern, py);
	const int px = ((x % 8) + 8) % 8;
	return (byte & (0x80 >> px)) != 0;
}

void CardView::fillPolygonPattern(const std::vector<QPoint> &points, bool erase) {
	if (points.size() < 3) return;
	MaskedBitmap *bitmap = paintBitmap();
	if (!bitmap) return;
	int minY = bitmap->height - 1, maxY = 0;
	for (const QPoint &point : points) {
		minY = std::min(minY, point.y());
		maxY = std::max(maxY, point.y());
	}
	minY = std::max(0, minY);
	maxY = std::min(bitmap->height - 1, maxY);
	std::vector<double> crossings;
	for (int y = minY; y <= maxY; y++) {
		crossings.clear();
		for (size_t i = 0; i < points.size(); i++) {
			const QPoint &a = points[i], &b = points[(i + 1) % points.size()];
			if ((a.y() <= y && b.y() > y) || (b.y() <= y && a.y() > y)) {
				const double t = double(y - a.y()) / double(b.y() - a.y());
				crossings.push_back(a.x() + t * (b.x() - a.x()));
			}
		}
		std::sort(crossings.begin(), crossings.end());
		for (size_t i = 0; i + 1 < crossings.size(); i += 2) {
			const int x0 = std::max(0, int(std::ceil(crossings[i])));
			const int x1 = std::min(bitmap->width - 1, int(std::floor(crossings[i + 1])));
			for (int x = x0; x <= x1; x++) {
				if (!erase && !patternBit(x, y)) continue;
				stampPixel(bitmap, x, y, erase);
			}
		}
	}
	m_window->renderer().invalidatePicture(editLayer().bitmapId);
}

void CardView::plot(int x, int y, bool erase) {
	Layer &layer = editLayer();
	MaskedBitmap *bitmap = paintBitmap();
	if (!bitmap) return;
	const RenderState &state = m_window->renderState();
	if (m_paintTool == Tool::Brush || m_paintTool == Tool::Eraser) {
		for (const QPoint &offset : brushOffsets(state.brush)) {
			const int px = x + offset.x(), py = y + offset.y();
			if (m_paintTool == Tool::Brush && !erase && !patternBit(px, py)) continue;
			stampPixel(bitmap, px, py, erase);
		}
	} else {
		const int radius = (m_paintTool == Tool::Pencil || m_paintTool == Tool::Spray)
			? 0 : state.lineSize / 2;
		for (int dy = -radius; dy <= radius; dy++) {
			for (int dx = -radius; dx <= radius; dx++) {
				stampPixel(bitmap, x + dx, y + dy, erase);
			}
		}
	}
	m_window->renderer().invalidatePicture(layer.bitmapId);
}

void CardView::line(int x0, int y0, int x1, int y1, bool erase) {
	int dx = std::abs(x1 - x0), sx = x0 < x1 ? 1 : -1;
	int dy = -std::abs(y1 - y0), sy = y0 < y1 ? 1 : -1;
	int err = dx + dy;
	for (;;) {
		plot(x0, y0, erase);
		if (x0 == x1 && y0 == y1) break;
		const int e2 = 2 * err;
		if (e2 >= dy) { err += dy; x0 += sx; }
		if (e2 <= dx) { err += dx; y0 += sy; }
	}
}

void CardView::shape(int x0, int y0, int x1, int y1, Tool tool, bool erase) {
	const RenderState &state = m_window->renderState();
	if (state.centered && (tool == Tool::Rectangle || tool == Tool::RoundRect
			|| tool == Tool::Oval)) {
		x0 = 2 * x0 - x1;
		y0 = 2 * y0 - y1;
	}
	if (tool == Tool::Line) {
		line(x0, y0, x1, y1, erase);
		return;
	}
	if (tool == Tool::RegularPolygon) {
		const int sides = std::max(3, state.polySides == 0 ? 64 : state.polySides);
		double cx = x0, cy = y0, radius = std::hypot(double(x1 - x0), double(y1 - y0));
		if (!state.centered) {
			cx = (x0 + x1) / 2.0;
			cy = (y0 + y1) / 2.0;
			radius = std::max(1.0, std::hypot(double(x1 - x0), double(y1 - y0)) / 2.0);
		}
		std::vector<QPoint> points;
		for (int i = 0; i < sides; i++) {
			const double angle = -3.141592653589793 / 2.0
				+ 2.0 * 3.141592653589793 * i / sides;
			points.push_back(QPoint(int(std::lround(cx + radius * std::cos(angle))),
				int(std::lround(cy + radius * std::sin(angle)))));
		}
		if (state.filled) fillPolygonPattern(points, erase);
		for (int i = 0; i < sides; i++) {
			const QPoint &a = points[size_t(i)], &b = points[size_t((i + 1) % sides)];
			line(a.x(), a.y(), b.x(), b.y(), erase);
		}
		return;
	}
	if (tool == Tool::Rectangle) {
		if (state.filled) {
			MaskedBitmap *bitmap = paintBitmap();
			if (bitmap) {
				const int left = std::min(x0, x1), right = std::max(x0, x1);
				const int top = std::min(y0, y1), bottom = std::max(y0, y1);
				for (int y = std::max(0, top); y <= std::min(bitmap->height - 1, bottom); y++) {
					for (int x = std::max(0, left); x <= std::min(bitmap->width - 1, right); x++) {
						if (!erase && !patternBit(x, y)) continue;
						stampPixel(bitmap, x, y, erase);
					}
				}
				m_window->renderer().invalidatePicture(editLayer().bitmapId);
			}
		}
		line(x0, y0, x1, y0, erase);
		line(x1, y0, x1, y1, erase);
		line(x1, y1, x0, y1, erase);
		line(x0, y1, x0, y0, erase);
		return;
	}
	if (tool == Tool::RoundRect) {
		const int left = std::min(x0, x1), right = std::max(x0, x1);
		const int top = std::min(y0, y1), bottom = std::max(y0, y1);
		const int radius = std::max(1, std::min({ 10, (right - left) / 2, (bottom - top) / 2 }));
		if (state.filled) {
			MaskedBitmap *bitmap = paintBitmap();
			if (bitmap) {
				for (int y = std::max(0, top); y <= std::min(bitmap->height - 1, bottom); y++) {
					for (int x = std::max(0, left); x <= std::min(bitmap->width - 1, right); x++) {
						bool inside = true;
						const int cx = x < left + radius ? left + radius
							: x > right - radius ? right - radius : x;
						const int cy = y < top + radius ? top + radius
							: y > bottom - radius ? bottom - radius : y;
						if (cx != x || cy != y) {
							inside = (x - cx) * (x - cx) + (y - cy) * (y - cy) <= radius * radius;
						}
						if (!inside || (!erase && !patternBit(x, y))) continue;
						stampPixel(bitmap, x, y, erase);
					}
				}
				m_window->renderer().invalidatePicture(editLayer().bitmapId);
			}
		}
		line(left + radius, top, right - radius, top, erase);
		line(left + radius, bottom, right - radius, bottom, erase);
		line(left, top + radius, left, bottom - radius, erase);
		line(right, top + radius, right, bottom - radius, erase);
		const int corners[4][2] = { { left + radius, top + radius }, { right - radius, top + radius },
			{ right - radius, bottom - radius }, { left + radius, bottom - radius } };
		for (int c = 0; c < 4; c++) {
			for (int a = 0; a <= 90; a += 3) {
				const double rad = a * 3.141592653589793 / 180.0;
				const int x = corners[c][0] + int(std::lround((c % 2 ? 1 : -1) * radius * std::cos(rad)));
				const int y = corners[c][1] + int(std::lround((c / 2 ? 1 : -1) * radius * std::sin(rad)));
				plot(x, y, erase);
			}
		}
		return;
	}
	if (tool == Tool::Curve) {
		const double cx = (x0 + x1) / 2.0 + (y1 - y0) / 4.0;
		const double cy = (y0 + y1) / 2.0 - (x1 - x0) / 4.0;
		for (int i = 0; i <= 100; i++) {
			const double t = i / 100.0;
			const double u = 1.0 - t;
			const int x = int(std::lround(u * u * x0 + 2 * u * t * cx + t * t * x1));
			const int y = int(std::lround(u * u * y0 + 2 * u * t * cy + t * t * y1));
			plot(x, y, erase);
		}
		return;
	}
	if (tool == Tool::Oval) {
		const int left = std::min(x0, x1), right = std::max(x0, x1);
		const int top = std::min(y0, y1), bottom = std::max(y0, y1);
		const double cx = (left + right) / 2.0, cy = (top + bottom) / 2.0;
		const double rx = std::max((right - left) / 2.0, 0.5);
		const double ry = std::max((bottom - top) / 2.0, 0.5);
		if (state.filled) {
			MaskedBitmap *bitmap = paintBitmap();
			if (bitmap) {
				for (int y = std::max(0, top); y <= std::min(bitmap->height - 1, bottom); y++) {
					for (int x = std::max(0, left); x <= std::min(bitmap->width - 1, right); x++) {
						const double dx = (x - cx) / rx, dy = (y - cy) / ry;
						if (dx * dx + dy * dy > 1.0) continue;
						if (!erase && !patternBit(x, y)) continue;
						stampPixel(bitmap, x, y, erase);
					}
				}
				m_window->renderer().invalidatePicture(editLayer().bitmapId);
			}
		}
		for (int x = left; x <= right; x++) {
			const double t = (x - cx) / rx;
			const int y = int(std::lround(cy + ry * std::sqrt(std::max(0.0, 1.0 - t * t))));
			plot(x, y, erase);
			plot(x, int(std::lround(2 * cy - y)), erase);
		}
		for (int y = top; y <= bottom; y++) {
			const double t = (y - cy) / ry;
			const int x = int(std::lround(cx + rx * std::sqrt(std::max(0.0, 1.0 - t * t))));
			plot(x, y, erase);
			plot(int(std::lround(2 * cx - x)), y, erase);
		}
	}
}

void CardView::spray(int x, int y, bool erase) {
	for (int i = 0; i < 18; i++) {
		const int dx = QRandomGenerator::global()->bounded(-6, 7);
		const int dy = QRandomGenerator::global()->bounded(-6, 7);
		plot(x + dx, y + dy, erase);
	}
}

void CardView::redrawPaintText() {
	MaskedBitmap *bitmap = paintBitmap();
	if (!bitmap) return;
	*bitmap = m_snapshot;
	if (!m_paintText.empty()) {
		const RenderState &state = m_window->renderState();
		QImage image(bitmap->width, bitmap->height, QImage::Format_ARGB32);
		image.fill(Qt::transparent);
		QPainter painter(&image);
		const QFont font = m_window->renderer().fontNamed(state.textFont, state.textSize, state.textStyle);
		painter.setFont(font);
		painter.setPen(Qt::black);
		const QFontMetrics metrics(font);
		const QString normalized = toQString(m_paintText).replace('\r', '\n');
		const QStringList lines = normalized.split('\n');
		int baseline = m_paintStart.y() + metrics.ascent();
		for (const QString &line : lines) {
			const int advance = metrics.horizontalAdvance(line);
			int drawX = m_paintStart.x();
			if (state.textAlign == Align::Center) drawX = m_paintStart.x() - advance / 2;
			else if (state.textAlign == Align::Right) drawX = m_paintStart.x() - advance;
			painter.drawText(drawX, baseline, line);
			baseline += std::max(1, state.textHeight);
		}
		for (int py = 0; py < bitmap->height; py++) {
			for (int px = 0; px < bitmap->width; px++) {
				const QRgb pixel = image.pixel(px, py);
				if (qAlpha(pixel) < 64 || qGray(pixel) > 127) continue;
				const size_t at = size_t(py) * size_t(bitmap->width) + size_t(px);
				bitmap->image[at] = 1;
				bitmap->mask[at] = 1;
			}
		}
	}
	m_window->renderer().invalidatePicture(editLayer().bitmapId);
}

void CardView::typePaintText(const std::string &text) {
	if (!m_paintTextActive) return;
	m_paintText += text;
	redrawPaintText();
	m_window->touch();
	refresh();
}

void CardView::commitPaintText() {
	if (!m_paintTextActive) return;
	redrawPaintText();
	m_paintTextActive = false;
	m_paintText.clear();
	m_window->renderer().invalidatePicture(editLayer().bitmapId);
	m_window->touch();
	refresh();
}

void CardView::cancelPaintText() {
	if (!m_paintTextActive) return;
	MaskedBitmap *bitmap = paintBitmap();
	if (bitmap) *bitmap = m_snapshot;
	m_paintTextActive = false;
	m_paintText.clear();
	m_window->renderer().invalidatePicture(editLayer().bitmapId);
	refresh();
}

void CardView::polygonPress(QPoint pos) {
	if (!m_polygonActive) {
		m_window->beginUndo("Polygon");
		m_polygonActive = true;
		m_polygonBackground = m_window->renderState().editBackground;
		m_polygon.clear();
	}
	if (m_polygon.empty() || m_polygon.back() != pos) {
		m_polygon.push_back(pos);
	}
	refresh();
}

void CardView::finishPolygon() {
	if (!m_polygonActive) return;
	m_polygonActive = false;
	if (m_polygon.size() >= 2) {
		m_paintBackground = m_polygonBackground;
		m_paintTool = Tool::Line;
		m_paintErase = false;
		if (m_window->renderState().filled && m_polygon.size() > 2) {
			fillPolygonPattern(m_polygon, false);
		}
		for (size_t i = 1; i < m_polygon.size(); i++) {
			line(m_polygon[i - 1].x(), m_polygon[i - 1].y(), m_polygon[i].x(), m_polygon[i].y(), false);
		}
		if (m_polygon.size() > 2) {
			line(m_polygon.back().x(), m_polygon.back().y(), m_polygon.front().x(),
				m_polygon.front().y(), false);
		}
		m_window->renderer().invalidatePicture(editLayer().bitmapId);
		m_window->touch();
	}
	m_polygon.clear();
	refresh();
}

void CardView::regularPolygon(QPoint pos) {
	bool ok = false;
	const int sides = QInputDialog::getInt(this, "Regular Polygon", "Sides:", 6, 3, 20, 1, &ok);
	if (!ok) return;
	m_window->beginUndo("Regular Polygon");
	m_paintBackground = m_window->renderState().editBackground;
	m_paintTool = Tool::Line;
	m_paintErase = false;
	if (!paintBitmap()) return;
	int px = pos.x() + 40, py = pos.y();
	for (int i = 1; i <= sides; i++) {
		const double angle = 2.0 * 3.141592653589793 * i / sides;
		const int nx = pos.x() + int(std::lround(40 * std::cos(angle)));
		const int ny = pos.y() + int(std::lround(40 * std::sin(angle)));
		line(px, py, nx, ny, false);
		px = nx;
		py = ny;
	}
	m_window->renderer().invalidatePicture(editLayer().bitmapId);
	m_window->touch();
	refresh();
}

void CardView::bucket(int x, int y, bool erase) {
	Layer &layer = editLayer();
	MaskedBitmap *bitmap = paintBitmap();
	if (!bitmap || bitmap->width <= 0 || bitmap->height <= 0 ||
			x < 0 || y < 0 || x >= bitmap->width || y >= bitmap->height) {
		return;
	}
	const int width = bitmap->width, height = bitmap->height;
	const size_t start = size_t(y) * size_t(width) + size_t(x);
	const uint8_t target = bitmap->image[start];
	/* Find the whole region before writing, since a pattern writes both
	 * black and white bits. */
	std::vector<uint8_t> seen(size_t(width) * size_t(height), 0);
	std::vector<size_t> region;
	std::vector<size_t> stack{ start };
	while (!stack.empty()) {
		const size_t at = stack.back();
		stack.pop_back();
		if (seen[at] || bitmap->image[at] != target) continue;
		seen[at] = 1;
		region.push_back(at);
		const int px = int(at % size_t(width)), py = int(at / size_t(width));
		if (px > 0) stack.push_back(at - 1);
		if (px + 1 < width) stack.push_back(at + 1);
		if (py > 0) stack.push_back(at - size_t(width));
		if (py + 1 < height) stack.push_back(at + size_t(width));
	}
	for (size_t at : region) {
		const int px = int(at % size_t(width)), py = int(at / size_t(width));
		const bool black = !erase && patternBit(px, py);
		if (erase) {
			bitmap->image[at] = 0;
			bitmap->mask[at] = m_paintBackground ? 1 : 0;
		} else if (black) {
			bitmap->image[at] = 1;
			bitmap->mask[at] = 1;
		} else {
			bitmap->image[at] = 0;
			if (m_paintBackground) bitmap->mask[at] = 1;
		}
	}
	m_window->renderer().invalidatePicture(layer.bitmapId);
}

bool CardView::paintPress(QPoint pos, Tool tool) {
	if (!paintTool(tool)) return false;
	if (m_paintTextActive) {
		if (tool == Tool::Text) commitPaintText();
		else cancelPaintText();
	}
	if (m_hasSelection) clearSelection();
	m_window->beginUndo("Paint");
	RenderState &state = m_window->renderState();
	if (state.grid) pos = QPoint((pos.x() / 8) * 8, (pos.y() / 8) * 8);
	m_paintTool = tool;
	m_paintErase = tool == Tool::Eraser;
	m_paintBackground = state.editBackground;
	m_paintStart = m_paintLast = pos;
	m_multiLast = m_shapeLast = pos;
	m_shapeMoved = false;
	m_painting = true;
	MaskedBitmap *bitmap = paintBitmap();
	if (!bitmap) {
		m_painting = false;
		return true;
	}
	m_snapshot = *bitmap;
	if (tool == Tool::Text) {
		m_painting = false;
		m_paintTextActive = true;
		m_paintText.clear();
		m_window->touch();
		refresh();
		return true;
	}
	if (tool == Tool::Bucket) {
		bucket(pos.x(), pos.y(), m_paintErase);
		paintRelease();
		return true;
	}
	if (tool == Tool::Spray) {
		spray(pos.x(), pos.y(), m_paintErase);
	} else if (tool == Tool::Pencil || tool == Tool::Brush || tool == Tool::Eraser) {
		plot(pos.x(), pos.y(), m_paintErase);
	}
	refresh();
	return true;
}

void CardView::paintMove(QPoint pos) {
	if (!m_painting) return;
	if (m_window->renderState().grid) pos = QPoint((pos.x() / 8) * 8, (pos.y() / 8) * 8);
	if (m_paintTool == Tool::Spray) {
		spray(pos.x(), pos.y(), m_paintErase);
	} else if (m_paintTool == Tool::Pencil || m_paintTool == Tool::Brush ||
			m_paintTool == Tool::Eraser) {
		line(m_paintLast.x(), m_paintLast.y(), pos.x(), pos.y(), m_paintErase);
		m_paintLast = pos;
	} else {
		MaskedBitmap *bitmap = paintBitmap();
		if (!bitmap) return;
		const RenderState &state = m_window->renderState();
		const bool shapeTool = m_paintTool == Tool::Line || m_paintTool == Tool::Rectangle
			|| m_paintTool == Tool::RoundRect || m_paintTool == Tool::Oval
			|| m_paintTool == Tool::RegularPolygon;
		if (state.multiple && shapeTool) {
			m_shapeMoved = true;
			m_shapeLast = pos;
			const int distance = std::max(std::abs(pos.x() - m_multiLast.x()),
				std::abs(pos.y() - m_multiLast.y()));
			if (distance >= std::max(1, state.multiSpace)) {
				shape(m_paintStart.x(), m_paintStart.y(), pos.x(), pos.y(), m_paintTool, m_paintErase);
				m_multiLast = pos;
			}
		} else {
			*bitmap = m_snapshot;
			shape(m_paintStart.x(), m_paintStart.y(), pos.x(), pos.y(), m_paintTool, m_paintErase);
		}
	}
	refresh();
}

void CardView::paintRelease(QPoint pos) {
	if (!m_painting) return;
	const RenderState &state = m_window->renderState();
	const bool shapeTool = m_paintTool == Tool::Line || m_paintTool == Tool::Rectangle
		|| m_paintTool == Tool::RoundRect || m_paintTool == Tool::Oval
		|| m_paintTool == Tool::RegularPolygon;
	if (m_shapeMoved && state.multiple && shapeTool) {
		if (pos.x() >= 0 && pos.y() >= 0) m_shapeLast = pos;
		shape(m_paintStart.x(), m_paintStart.y(), m_shapeLast.x(), m_shapeLast.y(),
			m_paintTool, m_paintErase);
	}
	m_painting = false;
	m_window->touch();
	refresh();
}

bool CardView::partPress(QPoint pos, Tool tool) {
	if (m_hasSelection) clearSelection();
	RenderState &state = m_window->renderState();
	Layer &layer = editLayer();
	const bool button = tool == Tool::Button;
	for (auto it = layer.parts.rbegin(); it != layer.parts.rend(); ++it) {
		if (!it->visible || it->isButton != button || !it->rect.contains(pos.x(), pos.y())) continue;
		m_window->beginUndo("Move Part");
		state.selectedPart = it->id;
		state.selectedOnBackground = state.editBackground;
		m_movingPart = true;
		m_movePart = it->id;
		m_moveOffset = pos - QPoint(it->rect.left, it->rect.top);
		refresh();
		return true;
	}
	state.selectedPart = 0;
	m_window->beginUndo("New Part");
	m_creatingPart = true;
	m_partStart = pos;
	m_preview = QRect(pos, pos);
	m_showPreview = true;
	refresh();
	return true;
}

void CardView::partMove(QPoint pos) {
	RenderState &state = m_window->renderState();
	Layer &layer = editLayer();
	if (m_creatingPart) {
		m_preview = QRect(m_partStart, pos).normalized();
		refresh();
		return;
	}
	if (!m_movingPart) return;
	for (Part &part : layer.parts) {
		if (part.id != m_movePart) continue;
		QRect rect(pos - m_moveOffset, QSize(part.rect.width(), part.rect.height()));
		const int maxX = m_window->stack().width - rect.width();
		const int maxY = m_window->stack().height - rect.height();
		rect.moveLeft(std::clamp(rect.left(), 0, std::max(maxX, 0)));
		rect.moveTop(std::clamp(rect.top(), 0, std::max(maxY, 0)));
		part.rect = Rect{ rect.top(), rect.left(), rect.bottom() + 1, rect.right() + 1 };
		state.selectedPart = part.id;
		refresh();
		return;
	}
}

void CardView::partRelease(QPoint pos) {
	RenderState &state = m_window->renderState();
	Layer &layer = editLayer();
	if (m_creatingPart) {
		m_creatingPart = false;
		m_showPreview = false;
		QRect rect = QRect(m_partStart, pos).normalized();
		if (rect.width() < 8 || rect.height() < 8) {
			rect = QRect(m_partStart, QSize(100, 20));
		}
		rect.moveLeft(std::clamp(rect.left(), 0, std::max(m_window->stack().width - rect.width(), 0)));
		rect.moveTop(std::clamp(rect.top(), 0, std::max(m_window->stack().height - rect.height(), 0)));
		Part part;
		part.id = partNextId(layer);
		layer.nextPartId = part.id + 1;
		part.isButton = state.tool == Tool::Button;
		part.rect = Rect{ rect.top(), rect.left(), rect.bottom() + 1, rect.right() + 1 };
		part.style = part.isButton ? PartStyle::Standard : PartStyle::Rectangle;
		part.fontId = 3;
		part.textSize = 12;
		part.lineHeight = 16;
		part.name = part.isButton ? "Button" : "Field";
		part.showName = part.isButton;
		part.multipleLines = !part.isButton;
		layer.parts.push_back(part);
		state.selectedPart = part.id;
		state.selectedOnBackground = state.editBackground;
		m_window->touch();
		refresh();
		return;
	}
	m_movingPart = false;
	m_window->touch();
	refresh();
}

void CardView::deleteSelectedPart() {
	RenderState &state = m_window->renderState();
	if (!state.selectedPart) return;
	Layer &layer = editLayer();
	const int id = state.selectedPart;
	m_window->beginUndo("Delete Part");
	layer.parts.erase(std::remove_if(layer.parts.begin(), layer.parts.end(),
		[id](const Part &part) { return part.id == id; }), layer.parts.end());
	layer.contents.erase(std::remove_if(layer.contents.begin(), layer.contents.end(),
		[id, &state](const PartContent &content) {
			return content.partId == id && content.cardPart == !state.editBackground;
		}), layer.contents.end());
	if (state.editBackground) {
		for (Card &card : m_window->stack().cards) {
			if (card.backgroundId != layer.id) continue;
			card.contents.erase(std::remove_if(card.contents.begin(), card.contents.end(),
				[id](const PartContent &content) { return !content.cardPart && content.partId == id; }),
				card.contents.end());
		}
	}
	state.selectedPart = 0;
	m_window->touch();
	refresh();
}

void CardView::mousePressEvent(QMouseEvent *e) {
	if (e->button() != Qt::LeftButton) return;
	m_window->noteMouseClick();
	const QPoint pos = e->position().toPoint();
	m_window->setClickPoint(pos);
	const uint16_t modifiers = macEventModifiers(e->modifiers());
	if (!m_window->xcmdBusy()) {
		std::string hitTitle;
		if (m_window->forwardXcmdWindowEvent(std::string(), 1, 0, 0,
				int16_t(pos.x()), int16_t(pos.y()), modifiers, hitTitle)) {
			m_xcmdClick = true;
			m_xcmdWindow = hitTitle;
			m_xcmdFocusWindow = hitTitle;
			return;
		}
	}
	m_xcmdFocusWindow.clear();
	m_window->postXcmdEvent(1, 0, int16_t(pos.x()), int16_t(pos.y()), modifiers);
	if (m_window->xcmdBusy()) return;
	m_activity.restart();
	bool background = false;
	const Part *part = partAt(pos, background);
	RenderState &state = m_window->renderState();
	const Tool tool = ZacCardWindow::tool();
	if (m_paintTextActive && tool != Tool::Text) commitPaintText();
	if (m_polygonActive && tool != Tool::Polygon) {
		finishPolygon();
	}
	if (tool == Tool::Button || tool == Tool::Field) {
		partPress(pos, tool);
		return;
	}
	if (tool == Tool::Polygon) {
		polygonPress(pos);
		return;
	}
	if (tool == Tool::Select || tool == Tool::Lasso) {
		selectionPress(pos, tool);
		return;
	}
	if (paintTool(tool)) {
		paintPress(pos, tool);
		return;
	}
	if (tool != Tool::Browse) {
		return;
	}
	if (m_window->addColorActive()) {
		m_window->addColorClick(pos);
		return;
	}
	if (m_window->groupSelecting()) {
		bool groupBackground = false;
		if (const Part *groupPart = partAt(pos, groupBackground)) {
			m_window->toggleGroupPart(m_window->partRef(*groupPart, groupBackground));
			refresh();
		}
		return;
	}
	m_track = Track::None;
	m_inside = true;
	m_trackCard = m_window->currentCard();
	if (!part) {
		m_track = Track::Card;
		m_window->sendMessage(m_window->thisCard(), "mouseDown");
		return;
	}
	m_trackBackground = background;
	m_trackPart = part->id;
	if (!part->isButton) {
		m_window->setClickLocation(m_window->partRef(*part, background), pos);
	}
	if (part->isButton) {
		if (!part->enabled) return; /* disabled buttons get no messages */
		m_track = Track::Button;
		if (part->style == PartStyle::Popup) {
			m_window->sendMessage(m_window->partRef(*part, background), "mouseDown");
			popup(*part, background);
			m_track = Track::None;
			refresh();
			m_window->sendMessage(m_window->partRef(*part, background), "mouseUp");
			return;
		}
		if (part->autoHilite) {
			state.pressedPart = part->id;
			state.pressedOnBackground = background;
			refresh();
		}
		m_window->sendMessage(m_window->partRef(*part, background), "mouseDown");
		return;
	}
	if (part->style == PartStyle::Scrolling) {
		const QRect bar = CardRenderer::scrollBarRect(*part);
		if (bar.contains(pos)) {
			if (pos.y() < bar.top() + 17) m_track = Track::ScrollUp;
			else if (pos.y() > bar.bottom() - 17) m_track = Track::ScrollDown;
			else {
				const int scroll = state.fieldScroll[{ background, part->id }];
				const int height = m_window->renderer().fieldTextHeight(m_window->card(), *part, background);
				const int visible = std::max(CardRenderer::fieldTextRect(*part).height(), 1);
				const int knob = bar.top() + 17 + int(double(scroll) / std::max(height - visible, 1)
					* std::max(bar.height() - 34 - 16, 0));
				m_track = pos.y() < knob ? Track::PageUp : Track::PageDown;
			}
			scrollStep();
			m_repeat.start();
			return;
		}
	}
	/* A field script receives the click before the field turns into an
	 * editor; unlocked fields with no script start editing as usual. */
	if (part->lockText || !part->isButton) {
		if (part->lockText || !part->script.empty()) {
			m_track = Track::Field;
			m_window->sendMessage(m_window->partRef(*part, background), "mouseDown");
		} else {
			beginFieldEdit(*part, background);
		}
	}
}

static QTextCharFormat styleFormat(const Stack &stack, const CardRenderer &renderer, int styleId,
		const Part &part) {
	QTextCharFormat format;
	auto it = stack.styles.find(styleId);
	const int fontId = it != stack.styles.end() && it->second.fontId >= 0
		? it->second.fontId : part.fontId;
	const int size = it != stack.styles.end() && it->second.size > 0
		? it->second.size : part.textSize;
	const int bits = it != stack.styles.end() && it->second.style >= 0
		? it->second.style : part.textStyle;
	format.setFont(renderer.font(fontId, size, bits));
	format.setProperty(QTextFormat::UserProperty, styleId);
	return format;
}

bool CardView::beginFieldEditAt(QPoint pos) {
	bool background = false;
	const Part *part = partAt(pos, background);
	if (!part || part->isButton || part->lockText) return false;
	beginFieldEdit(*part, background, false);
	return true;
}

void CardView::typeIntoEditor(const std::string &text) {
	if (!m_editor) return;
	QString insert = toQString(text);
	insert.replace('\r', '\n');
	QTextCursor cursor = m_editor->textCursor();
	cursor.insertText(insert);
	m_editor->setTextCursor(cursor);
	m_editor->setFocus();
}

void CardView::selectFieldRange(bool background, int partId, int start, int end) {
	const Layer *layer = background ? static_cast<const Layer *>(m_window->stack().background(m_window->card().backgroundId))
		: static_cast<const Layer *>(&m_window->card());
	const Part *part = layer ? layer->part(partId) : nullptr;
	if (!part || part->isButton || part->lockText) return;
	if (!m_editor || m_editBackground != background || m_editPart != partId) {
		beginFieldEdit(*part, background, false);
	}
	if (!m_editor) return;
	const int length = m_editor->toPlainText().size();
	start = std::clamp(start, 0, length);
	end = std::clamp(end, start, length);
	QTextCursor cursor(m_editor->document());
	cursor.setPosition(start);
	if (end > start) cursor.setPosition(end, QTextCursor::KeepAnchor);
	m_editor->setTextCursor(cursor);
	m_editor->setFocus();
}

void CardView::tabFieldEdit() {
	struct Candidate {
		const Part *part = nullptr;
		bool background = false;
	};
	std::vector<Candidate> candidates;
	const Background &bg = m_window->background();
	for (const Part &part : bg.parts) {
		if (!part.isButton && part.visible && !part.lockText) candidates.push_back({ &part, true });
	}
	std::sort(candidates.begin(), candidates.end(), [](const Candidate &a, const Candidate &b) {
		return a.part->id < b.part->id;
	});
	const Card &card = m_window->card();
	std::vector<Candidate> cardFields;
	for (const Part &part : card.parts) {
		if (!part.isButton && part.visible && !part.lockText) cardFields.push_back({ &part, false });
	}
	std::sort(cardFields.begin(), cardFields.end(), [](const Candidate &a, const Candidate &b) {
		return a.part->id < b.part->id;
	});
	candidates.insert(candidates.end(), cardFields.begin(), cardFields.end());
	if (candidates.empty()) return;
	const int currentId = m_editor ? m_editPart : 0;
	const bool currentBg = m_editor ? m_editBackground : false;
	int currentIndex = -1;
	for (int i = 0; i < int(candidates.size()); i++) {
		if (currentId && candidates[size_t(i)].part->id == currentId
				&& candidates[size_t(i)].background == currentBg) {
			currentIndex = i;
			break;
		}
	}
	if (m_editor) finishFieldEdit(true);
	const Candidate &next = candidates[size_t((currentIndex + 1) % int(candidates.size()))];
	beginFieldEdit(*next.part, next.background, true);
}

void CardView::beginFieldEdit(const Part &part, bool background, bool selectAll) {
	finishFieldEdit(true);
	m_editPart = part.id;
	m_editBackground = background;
	m_editMultiple = part.multipleLines || part.style == PartStyle::Scrolling;
	m_editor = new QTextEdit(this);
	m_editor->setGeometry(CardRenderer::fieldTextRect(part));
	m_editor->setFont(m_window->renderer().font(part.fontId, part.textSize, part.textStyle));
	m_editor->setFrameShape(QFrame::NoFrame);
	m_editor->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
	m_editor->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
	m_editor->setLineWrapMode(part.dontWrap ? QTextEdit::NoWrap : QTextEdit::WidgetWidth);
	QPalette palette = m_editor->palette();
	palette.setColor(QPalette::Base, Qt::white);
	palette.setColor(QPalette::Text, Qt::black);
	m_editor->setPalette(palette);
	const PartContent *content = partText(m_window->stack(), m_window->card(), part, background);
	QString text = content ? toQString(content->text) : QString();
	text.replace('\r', '\n');
	m_editor->setPlainText(text);
	if (content) {
		for (size_t i = 0; i < content->runs.size(); i++) {
			const StyleRun &run = content->runs[i];
			const int end = i + 1 < content->runs.size() ? content->runs[i + 1].offset
				: int(text.size());
			if (run.offset < 0 || end <= run.offset || !m_window->stack().styles.count(run.styleId)) {
				continue;
			}
			QTextCursor cursor(m_editor->document());
			cursor.setPosition(std::min(run.offset, int(text.size())));
			cursor.setPosition(std::min(end, int(text.size())), QTextCursor::KeepAnchor);
			cursor.mergeCharFormat(styleFormat(m_window->stack(), m_window->renderer(), run.styleId, part));
		}
	}
	m_editor->selectAll();
	if (!selectAll) {
		QTextCursor cursor = m_editor->textCursor();
		cursor.movePosition(QTextCursor::End);
		m_editor->setTextCursor(cursor);
	}
	m_editor->installEventFilter(this);
	m_editor->show();
	m_editor->setFocus();
}

std::vector<StyleRun> CardView::editorRuns() const {
	std::vector<StyleRun> runs;
	if (!m_editor) return runs;
	const QTextDocument *document = m_editor->document();
	for (QTextBlock block = document->begin(); block.isValid(); block = block.next()) {
		for (auto it = block.begin(); !it.atEnd(); ++it) {
			const QTextFragment fragment = it.fragment();
			if (!fragment.isValid()) continue;
			const QTextCharFormat format = fragment.charFormat();
			const int styleId = format.hasProperty(QTextFormat::UserProperty)
				? format.intProperty(QTextFormat::UserProperty) : 0;
			if (styleId < 0) continue;
			if (runs.empty() || runs.back().styleId != styleId) {
				runs.push_back({ fragment.position(), styleId });
			}
		}
	}
	return runs;
}

void CardView::closeFieldEditor(bool background, int partId) {
	if (m_editor && m_editBackground == background && m_editPart == partId) {
		finishFieldEdit(false);
	}
}

void CardView::finishFieldEdit(bool commit) {
	if (!m_editor) return;
	QTextEdit *editor = m_editor;
	const std::vector<StyleRun> runs = editorRuns();
	m_editor = nullptr;
	QString text = editor->toPlainText();
	text.replace('\n', '\r');
	editor->removeEventFilter(this);
	editor->hide();
	editor->deleteLater();
	if (commit) {
		Stack &stack = m_window->stack();
		Layer *partLayer = m_editBackground
			? static_cast<Layer *>(stack.background(m_window->card().backgroundId))
			: static_cast<Layer *>(&m_window->card());
		Part *part = partLayer ? const_cast<Part *>(partLayer->part(m_editPart)) : nullptr;
		if (part) {
			Layer *contentLayer = nullptr;
			bool cardPart = false;
			if (!m_editBackground) {
				contentLayer = &m_window->card();
				cardPart = true;
			} else if (part->isButton || part->sharedText) {
				contentLayer = partLayer;
				cardPart = false;
			} else {
				contentLayer = &m_window->card();
				cardPart = false;
			}
			PartContent *content = contentLayer->content(cardPart, m_editPart);
			if (!content) {
				contentLayer->contents.push_back(PartContent{ cardPart, m_editPart, {}, {} });
				content = &contentLayer->contents.back();
			}
			const std::string mac = fromQString(text);
			if (content->text != mac || content->runs != runs) {
				m_window->beginUndo("Edit Text");
				content->text = mac;
				content->runs = runs;
				m_window->touch();
			}
		}
	}
	refresh();
}

bool CardView::applyTextStyle(const Part &style) {
	if (!m_editor) {
		return false;
	}
	TextStyle textStyle;
	textStyle.fontId = style.fontId;
	textStyle.style = style.textStyle;
	textStyle.size = style.textSize;
	const int id = m_window->stack().textStyleId(textStyle);
	QTextCursor cursor = m_editor->textCursor();
	if (!cursor.hasSelection()) {
		cursor.select(QTextCursor::Document);
	}
	cursor.mergeCharFormat(styleFormat(m_window->stack(), m_window->renderer(), id, style));
	m_editor->setTextCursor(cursor);
	return true;
}

bool CardView::eventFilter(QObject *object, QEvent *event) {
	if (object == m_editor) {
		if (event->type() == QEvent::FocusOut) {
			finishFieldEdit(true);
			return false;
		}
		if (event->type() == QEvent::KeyPress) {
			auto *key = static_cast<QKeyEvent *>(event);
			if (key->key() == Qt::Key_Escape) {
				finishFieldEdit(false);
				return true;
			}
			if (key->key() == Qt::Key_Return || key->key() == Qt::Key_Enter) {
				if (!m_editMultiple || (key->modifiers() & Qt::ControlModifier)) {
					finishFieldEdit(true);
					return true;
				}
			}
		}
	}
	return QWidget::eventFilter(object, event);
}

bool CardView::selectionContains(QPoint pos) const {
	if (!m_hasSelection || m_selectionCard != m_window->card().id ||
			m_selBackground != m_window->renderState().editBackground) {
		return false;
	}
	const int width = m_window->stack().width, height = m_window->stack().height;
	if (pos.x() < 0 || pos.y() < 0 || pos.x() >= width || pos.y() >= height) return false;
	const size_t at = size_t(pos.y()) * size_t(width) + size_t(pos.x());
	return at < m_selectionMask.size() && m_selectionMask[at];
}

void CardView::clearSelection() {
	m_hasSelection = false;
	m_selecting = false;
	m_movingSelection = false;
	m_selectionCard = -1;
	m_selectionMask.clear();
	m_selectionOutline.clear();
	m_lassoPoints.clear();
	refresh();
}

bool CardView::hasPixelClipboard() {
	return s_hasPixelClipboard && s_pixelClipboardCurrent;
}

void CardView::forgetPixelClipboard() {
	s_pixelClipboardCurrent = false;
}

bool CardView::copySelection(bool cut) {
	if (!m_hasSelection || m_selectionCard != m_window->card().id) {
		return false;
	}
	MaskedBitmap *bitmap = paintBitmap();
	if (!bitmap) return false;
	const QRect rect = m_selectionRect.intersected(QRect(0, 0, bitmap->width, bitmap->height));
	if (rect.isEmpty()) return false;
	s_pixelClipboard.width = rect.width();
	s_pixelClipboard.height = rect.height();
	s_pixelClipboard.image.assign(size_t(s_pixelClipboard.width) * size_t(s_pixelClipboard.height), 0);
	s_pixelClipboard.mask.assign(s_pixelClipboard.image.size(), 1);
	s_pixelSelected.assign(s_pixelClipboard.image.size(), 0);
	for (int y = 0; y < s_pixelClipboard.height; y++) {
		for (int x = 0; x < s_pixelClipboard.width; x++) {
			const int sx = rect.left() + x, sy = rect.top() + y;
			const size_t from = size_t(sy) * size_t(bitmap->width) + size_t(sx);
			if (from >= m_selectionMask.size() || !m_selectionMask[from]) continue;
			const size_t to = size_t(y) * size_t(s_pixelClipboard.width) + size_t(x);
			s_pixelClipboard.image[to] = bitmap->image[from];
			s_pixelClipboard.mask[to] = bitmap->mask[from];
			s_pixelSelected[to] = 1;
		}
	}
	s_pixelClipboardOrigin = rect.topLeft();
	s_hasPixelClipboard = true;
	s_pixelClipboardCurrent = true;
	m_window->forgetPartClipboard();
	if (cut) {
		m_window->beginUndo("Cut Selection");
		for (int y = 0; y < bitmap->height; y++) {
			for (int x = 0; x < bitmap->width; x++) {
				const size_t at = size_t(y) * size_t(bitmap->width) + size_t(x);
				if (at >= m_selectionMask.size() || !m_selectionMask[at]) continue;
				bitmap->image[at] = 0;
				bitmap->mask[at] = m_selBackground ? 1 : 0;
			}
		}
		m_window->renderer().invalidatePicture(editLayer().bitmapId);
		m_window->touch();
		refresh();
	}
	return true;
}

void CardView::pasteSelection() {
	if (!hasPixelClipboard()) return;
	MaskedBitmap *bitmap = paintBitmap();
	if (!bitmap) return;
	m_window->beginUndo("Paste Selection");
	const QPoint wanted = m_hasSelection ? m_selectionRect.topLeft() : s_pixelClipboardOrigin;
	const int dx = std::clamp(wanted.x(), 0, std::max(bitmap->width - s_pixelClipboard.width, 0));
	const int dy = std::clamp(wanted.y(), 0, std::max(bitmap->height - s_pixelClipboard.height, 0));
	for (int y = 0; y < s_pixelClipboard.height; y++) {
		for (int x = 0; x < s_pixelClipboard.width; x++) {
			const size_t from = size_t(y) * size_t(s_pixelClipboard.width) + size_t(x);
			if (from >= s_pixelSelected.size() || !s_pixelSelected[from]) continue;
			const int nx = dx + x, ny = dy + y;
			if (nx < 0 || ny < 0 || nx >= bitmap->width || ny >= bitmap->height) continue;
			const size_t to = size_t(ny) * size_t(bitmap->width) + size_t(nx);
			bitmap->image[to] = s_pixelClipboard.image[from];
			bitmap->mask[to] = s_pixelClipboard.mask[from];
		}
	}
	m_selectionCard = m_window->card().id;
	m_selBackground = m_window->renderState().editBackground;
	m_selectionMask.assign(size_t(bitmap->width) * size_t(bitmap->height), 0);
	for (int y = 0; y < s_pixelClipboard.height; y++) {
		for (int x = 0; x < s_pixelClipboard.width; x++) {
			const size_t from = size_t(y) * size_t(s_pixelClipboard.width) + size_t(x);
			if (from >= s_pixelSelected.size() || !s_pixelSelected[from]) continue;
			const int nx = dx + x, ny = dy + y;
			if (nx < 0 || ny < 0 || nx >= bitmap->width || ny >= bitmap->height) continue;
			m_selectionMask[size_t(ny) * size_t(bitmap->width) + size_t(nx)] = 1;
		}
	}
	m_selectionRect = QRect(dx, dy, s_pixelClipboard.width, s_pixelClipboard.height);
	m_selectionOutline = { m_selectionRect.topLeft(), m_selectionRect.topRight(),
		m_selectionRect.bottomRight(), m_selectionRect.bottomLeft() };
	m_hasSelection = true;
	m_window->renderer().invalidatePicture(editLayer().bitmapId);
	m_window->touch();
	refresh();
}

void CardView::clearSelectedPixels() {
if (!m_hasSelection || m_selectionCard != m_window->card().id) return;
	MaskedBitmap *bitmap = paintBitmap();
	if (!bitmap) return;
	m_window->beginUndo("Clear Selection");
	for (int y = 0; y < bitmap->height; y++) {
		for (int x = 0; x < bitmap->width; x++) {
			const size_t at = size_t(y) * size_t(bitmap->width) + size_t(x);
			if (at >= m_selectionMask.size() || !m_selectionMask[at]) continue;
			bitmap->image[at] = 0;
			bitmap->mask[at] = m_selBackground ? 1 : 0;
		}
	}
	m_window->renderer().invalidatePicture(editLayer().bitmapId);
	m_window->touch();
	refresh();
}

void CardView::selectionPress(QPoint pos, Tool tool) {
	RenderState &state = m_window->renderState();
	if (m_hasSelection && selectionContains(pos)) {
		MaskedBitmap *bitmap = paintBitmap();
		if (!bitmap) return;
		m_window->beginUndo("Move Selection");
		m_moveBase = *bitmap;
		m_moveFloat = *bitmap;
		for (int y = 0; y < m_moveBase.height; y++) {
			for (int x = 0; x < m_moveBase.width; x++) {
				const size_t at = size_t(y) * size_t(m_moveBase.width) + size_t(x);
				if (at >= m_selectionMask.size() || !m_selectionMask[at]) continue;
				m_moveBase.image[at] = 0;
				m_moveBase.mask[at] = m_selBackground ? 1 : 0;
			}
		}
		m_movingSelection = true;
		m_moveOrigin = m_selCurrent = pos;
		return;
	}
	if (m_hasSelection) {
		clearSelection();
	}
	m_selectionTool = tool;
	m_selBackground = state.editBackground;
	m_selectionCard = m_window->card().id;
	m_selecting = true;
	m_selStart = m_selCurrent = pos;
	m_lassoPoints = { pos };
	m_selectionOutline.clear();
	refresh();
}

void CardView::selectionMove(QPoint pos) {
	if (m_selecting) {
		m_selCurrent = pos;
		if (m_selectionTool == Tool::Lasso &&
				(m_lassoPoints.empty() || (m_lassoPoints.back() - pos).manhattanLength() > 3)) {
			m_lassoPoints.push_back(pos);
		}
		refresh();
		return;
	}
	if (!m_movingSelection) return;
	MaskedBitmap *bitmap = paintBitmap();
	if (!bitmap) return;
	*bitmap = m_moveBase;
	const int dx = pos.x() - m_moveOrigin.x(), dy = pos.y() - m_moveOrigin.y();
	for (int y = 0; y < m_moveFloat.height; y++) {
		for (int x = 0; x < m_moveFloat.width; x++) {
			const size_t from = size_t(y) * size_t(m_moveFloat.width) + size_t(x);
			if (from >= m_selectionMask.size() || !m_selectionMask[from]) continue;
			const int nx = x + dx, ny = y + dy;
			if (nx < 0 || ny < 0 || nx >= bitmap->width || ny >= bitmap->height) continue;
			const size_t to = size_t(ny) * size_t(bitmap->width) + size_t(nx);
			bitmap->image[to] = m_moveFloat.image[from];
			bitmap->mask[to] = m_moveFloat.mask[from];
		}
	}
	const int stepX = pos.x() - m_selCurrent.x(), stepY = pos.y() - m_selCurrent.y();
	m_selectionRect.translate(stepX, stepY);
	for (QPoint &point : m_selectionOutline) {
		point += QPoint(stepX, stepY);
	}
	m_selCurrent = pos;
	m_window->renderer().invalidatePicture(editLayer().bitmapId);
	refresh();
}

void CardView::selectionRelease(QPoint pos) {
	if (m_selecting) {
		Stack &stack = m_window->stack();
		m_selectionMask.assign(size_t(stack.width) * size_t(stack.height), 0);
		QRect bounds;
		if (m_selectionTool == Tool::Select) {
			bounds = QRect(m_selStart, pos).normalized().intersected(
				QRect(0, 0, stack.width, stack.height));
			for (int y = bounds.top(); y <= bounds.bottom(); y++) {
				for (int x = bounds.left(); x <= bounds.right(); x++) {
					m_selectionMask[size_t(y) * size_t(stack.width) + size_t(x)] = 1;
				}
			}
			m_selectionOutline = { bounds.topLeft(), bounds.topRight(), bounds.bottomRight(),
				bounds.bottomLeft() };
		} else {
			if (m_lassoPoints.size() >= 3) {
				m_lassoPoints.push_back(pos);
				int left = stack.width, top = stack.height, right = 0, bottom = 0;
				for (const QPoint &point : m_lassoPoints) {
					left = std::min(left, point.x());
					right = std::max(right, point.x());
					top = std::min(top, point.y());
					bottom = std::max(bottom, point.y());
				}
				bounds = QRect(left, top, right - left + 1, bottom - top + 1).intersected(
					QRect(0, 0, stack.width, stack.height));
				for (int y = bounds.top(); y <= bounds.bottom(); y++) {
					for (int x = bounds.left(); x <= bounds.right(); x++) {
						bool inside = false;
						for (size_t i = 0, j = m_lassoPoints.size() - 1;
								i < m_lassoPoints.size(); j = i++) {
							const QPoint &a = m_lassoPoints[i], &b = m_lassoPoints[j];
							if ((a.y() > y) != (b.y() > y) &&
									x < (b.x() - a.x()) * (y - a.y()) /
										std::max(b.y() - a.y(), 1) + a.x()) {
								inside = !inside;
							}
						}
						if (inside) {
							m_selectionMask[size_t(y) * size_t(stack.width) + size_t(x)] = 1;
						}
					}
				}
				m_selectionOutline = m_lassoPoints;
			}
		}
		m_selectionRect = bounds;
		m_hasSelection = !bounds.isEmpty();
		m_selecting = false;
		refresh();
		return;
	}
	if (!m_movingSelection) return;
	m_movingSelection = false;
	const int dx = pos.x() - m_moveOrigin.x(), dy = pos.y() - m_moveOrigin.y();
	if (dx != 0 || dy != 0) {
		Stack &stack = m_window->stack();
		std::vector<uint8_t> moved(size_t(stack.width) * size_t(stack.height), 0);
		for (int y = 0; y < stack.height; y++) {
			for (int x = 0; x < stack.width; x++) {
				const size_t from = size_t(y) * size_t(stack.width) + size_t(x);
				if (from >= m_selectionMask.size() || !m_selectionMask[from]) continue;
				const int nx = x + dx, ny = y + dy;
				if (nx < 0 || ny < 0 || nx >= stack.width || ny >= stack.height) continue;
				moved[size_t(ny) * size_t(stack.width) + size_t(nx)] = 1;
			}
		}
		m_selectionMask = std::move(moved);
	}
	m_window->touch();
	refresh();
}

void CardView::updateHover(QPoint pos) {
	bool background = false;
	const Part *part = partAt(pos, background);
	if (!part) {
		m_hoverPart = 0;
		return;
	}
	if (part->id == m_hoverPart && background == m_hoverBackground) {
		return;
	}
	m_hoverPart = part->id;
	m_hoverBackground = background;
	m_window->sendMessage(m_window->partRef(*part, background), "mouseEnter");
}

void CardView::updateCursor(QPoint pos) {
	if (m_editor) {
		setCursor(Qt::IBeamCursor);
		return;
	}
	const Tool tool = ZacCardWindow::tool();
	if (tool != Tool::Browse) {
		if (paintTool(tool) || tool == Tool::Select || tool == Tool::Lasso
				|| tool == Tool::RegularPolygon || tool == Tool::Polygon) {
			setCursor(Qt::CrossCursor);
		} else if (tool == Tool::Text) {
			setCursor(Qt::IBeamCursor);
		} else {
			setCursor(Qt::ArrowCursor);
		}
		return;
	}
	bool background = false;
	const Part *part = partAt(pos, background);
	if (!part) {
		setCursor(Qt::ArrowCursor);
		return;
	}
	if (part->isButton) {
		if (part->enabled) setCursor(handCursor());
		else setCursor(Qt::ArrowCursor);
	} else if (!part->lockText) {
		setCursor(Qt::IBeamCursor);
	} else if (!part->script.empty()) {
		/* A locked field with its own handler behaves like a link. */
		setCursor(handCursor());
	} else {
		setCursor(Qt::ArrowCursor);
	}
}

void CardView::leaveEvent(QEvent *) {
	m_hoverPart = 0;
	unsetCursor();
}

void CardView::enterEvent(QEnterEvent *) {
	updateCursor(mapFromGlobal(QCursor::pos()));
}

void CardView::mouseMoveEvent(QMouseEvent *e) {
	const QPoint pos = e->position().toPoint();
	if (m_xcmdClick) {
		if (e->buttons() & Qt::LeftButton) {
			std::string hitTitle;
			m_window->forwardXcmdWindowEvent(m_xcmdWindow, kXcmdDragMoveEvent, 0, 0,
				int16_t(pos.x()), int16_t(pos.y()), macEventModifiers(e->modifiers()), hitTitle);
		}
		return;
	}
	if (m_window->xcmdBusy()) return;
	m_activity.restart();
	updateCursor(pos);
	if (m_selecting || m_movingSelection) {
		selectionMove(pos);
		return;
	}
	if (m_painting) {
		paintMove(pos);
		return;
	}
	if (m_creatingPart || m_movingPart) {
		partMove(pos);
		return;
	}
	updateHover(pos);
	if (m_track == Track::None || m_trackCard != m_window->currentCard()) return;
	const Layer &layer = m_trackBackground ? static_cast<const Layer &>(m_window->background())
		: static_cast<const Layer &>(m_window->card());
	const Part *part = layer.part(m_trackPart);
	const bool inside = m_track == Track::Card || (part && part->rect.contains(pos.x(), pos.y()));
	if (inside == m_inside) return;
	m_inside = inside;
	if (m_track == Track::Button && part && part->autoHilite) {
		m_window->renderState().pressedPart = inside ? part->id : 0;
		refresh();
	}
}

void CardView::mouseReleaseEvent(QMouseEvent *e) {
	if (e->button() != Qt::LeftButton) return;
	const QPoint pos = e->position().toPoint();
	const uint16_t modifiers = macEventModifiers(e->modifiers());
	if (m_xcmdClick) {
		m_xcmdClick = false;
		std::string hitTitle;
		m_window->forwardXcmdWindowEvent(m_xcmdWindow, 2, 0, 0,
			int16_t(pos.x()), int16_t(pos.y()), modifiers, hitTitle);
		m_xcmdWindow.clear();
		return;
	}
	m_window->postXcmdEvent(2, 0, int16_t(pos.x()), int16_t(pos.y()), modifiers);
	if (m_window->xcmdBusy()) return;
	if (m_selecting || m_movingSelection) {
		selectionRelease(pos);
		return;
	}
	if (m_painting) {
		paintRelease(pos);
		return;
	}
	if (m_creatingPart || m_movingPart) {
		partRelease(pos);
		return;
	}
	m_repeat.stop();
	const Track track = m_track;
	m_track = Track::None;
	RenderState &state = m_window->renderState();
	state.pressedPart = 0;
	if (m_trackCard != m_window->currentCard()) {
		refresh();
		return;
	}
	if (track == Track::Card) {
		m_window->sendMessage(m_window->thisCard(), "mouseUp");
		return;
	}
	if (track != Track::Button && track != Track::Field) {
		return;
	}
	Layer &layer = m_trackBackground ? static_cast<Layer &>(*m_window->stack().background(m_window->card().backgroundId))
		: static_cast<Layer &>(m_window->card());
	Part *part = const_cast<Part *>(layer.part(m_trackPart));
	if (!part || !m_inside) {
		refresh();
		return;
	}
	if (track == Track::Button && part->autoHilite) {
		Card &card = m_window->card();
		if (part->style == PartStyle::CheckBox) {
			setPartHilite(card, *part, m_trackBackground, !partHilite(card, *part, m_trackBackground));
		} else if (part->family != 0) {
			/* Any button style in a family: only the clicked one stays on. */
			for (Part &other : layer.parts) {
				if (other.isButton && other.family == part->family) {
					setPartHilite(card, other, m_trackBackground, &other == part);
				}
			}
		} else if (part->style == PartStyle::Radio) {
			setPartHilite(card, *part, m_trackBackground, true);
		}
	}
	refresh();
	m_window->sendMessage(m_window->partRef(*part, m_trackBackground), "mouseUp");
}

void CardView::mouseDoubleClickEvent(QMouseEvent *e) {
	const QPoint pos = e->position().toPoint();
	m_window->postXcmdEvent(1, 1, int16_t(pos.x()), int16_t(pos.y()), macEventModifiers(e->modifiers()));
	if (m_window->xcmdBusy()) return;
	m_activity.restart();
	const Tool tool = ZacCardWindow::tool();
	if (tool == Tool::Polygon) {
		finishPolygon();
		return;
	}
	if (tool == Tool::Browse) {
		if (m_window->addColorActive()) {
			m_window->addColorDoubleClick(pos);
			return;
		}
		mousePressEvent(e);
		return;
	}
	if (tool != Tool::Button && tool != Tool::Field) {
		return;
	}
	const RenderState &state = m_window->renderState();
	if (state.selectedPart) {
		m_window->showInfo(state.selectedOnBackground, state.selectedPart);
	}
}

void CardView::wheelEvent(QWheelEvent *e) {
	if (m_window->xcmdBusy()) return;
	const QPoint pos = e->position().toPoint();
	const int dy = e->angleDelta().y();
	if (dy != 0) {
		/* Positive steps scroll down through an XCMD window's scrollbar. */
		const int steps = dy < 0 ? std::max(1, (-dy) / 120) : -std::max(1, dy / 120);
		std::string hitTitle;
		if (m_window->forwardXcmdWindowEvent(std::string(), kXcmdWheelEvent,
				uint32_t(int32_t(steps)), 0, int16_t(pos.x()), int16_t(pos.y()),
				macEventModifiers(e->modifiers()), hitTitle)) {
			return;
		}
	}
	m_activity.restart();
	bool background = false;
	const Part *part = partAt(pos, background);
	if (!part || part->isButton || part->style != PartStyle::Scrolling) return;
	const int line = m_window->renderer().fieldLineHeight(m_window->card(), *part, background);
	scrollField(background, part->id, e->angleDelta().y() > 0 ? -line : line);
}

void CardView::keyPressEvent(QKeyEvent *e) {
	const uint32_t message = macKeyMessage(e, true);
	const uint16_t modifiers = macEventModifiers(e->modifiers());
	if (message != 0) {
		m_window->postXcmdEvent(e->isAutoRepeat() ? 5 : 3, message, 0, 0, modifiers);
	}
	if (m_window->xcmdBusy()) return;
	m_activity.restart();
	if (e->key() == Qt::Key_Escape && m_hasSelection) {
		clearSelection();
		return;
	}
	if ((e->key() == Qt::Key_Delete || e->key() == Qt::Key_Backspace) && m_hasSelection &&
			(ZacCardWindow::tool() == Tool::Select || ZacCardWindow::tool() == Tool::Lasso)) {
		clearSelectedPixels();
		return;
	}
	if (m_paintTextActive) {
		if (e->key() == Qt::Key_Escape) {
			cancelPaintText();
			return;
		}
		if (e->key() == Qt::Key_Return || e->key() == Qt::Key_Enter) {
			typePaintText("\r");
			return;
		}
		if (e->key() == Qt::Key_Backspace) {
			if (!m_paintText.empty()) {
				m_paintText.pop_back();
				redrawPaintText();
				m_window->touch();
				refresh();
			}
			return;
		}
		if (!e->text().isEmpty() && e->text().at(0).isPrint()) {
			typePaintText(fromQString(e->text()));
			return;
		}
	}
	if (m_polygonActive) {
		if (e->key() == Qt::Key_Return || e->key() == Qt::Key_Enter) {
			finishPolygon();
			return;
		}
		if (e->key() == Qt::Key_Escape) {
			m_polygonActive = false;
			m_polygon.clear();
			refresh();
			return;
		}
	}
	if (e->key() == Qt::Key_Escape) {
		if (m_painting) {
			MaskedBitmap *bitmap = paintBitmap();
			if (bitmap) {
				*bitmap = m_snapshot;
				m_window->renderer().invalidatePicture(editLayer().bitmapId);
			}
			m_painting = false;
			refresh();
			return;
		}
		if (m_creatingPart || m_movingPart) {
			m_creatingPart = m_movingPart = false;
			m_showPreview = false;
			refresh();
			return;
		}
		/* In browse mode Escape is HyperCard's `escape` system message
		 * (Pyramids' Home stack asks whether to quit). */
		if (!e->isAutoRepeat()) {
			m_window->sendMessage(m_window->thisCard(), "escape", {}, true);
		}
		return;
	}
	if (!m_xcmdFocusWindow.empty() && message != 0) {
		std::string hitTitle;
		if (m_window->forwardXcmdWindowEvent(m_xcmdFocusWindow,
				e->isAutoRepeat() ? 5 : 3, message, 0, 0, 0, modifiers, hitTitle)) {
			return;
		}
		m_xcmdFocusWindow.clear();
	}
	if ((e->key() == Qt::Key_Delete || e->key() == Qt::Key_Backspace) &&
			(m_window->renderState().tool == Tool::Button ||
				m_window->renderState().tool == Tool::Field)) {
		deleteSelectedPart();
		return;
	}
	/* HyperCard's keyDown message carries the typed character; stacks such
	 * as People at Leisure use it for type-ahead in a list field. */
	if (!e->isAutoRepeat() && !e->text().isEmpty()
			&& !(e->modifiers() & (Qt::ControlModifier | Qt::AltModifier | Qt::MetaModifier))) {
		const std::string key = fromQString(e->text());
		if (!key.empty()) {
			const auto result = m_window->sendMessage(m_window->thisCard(), "keyDown", { key });
			if (result.ok && result.handled) return;
		}
	}
	const int n = int(m_window->stack().cards.size());
	const int i = m_window->currentCard();
	if (e->key() == Qt::Key_Left || e->key() == Qt::Key_Right) {
		/* HyperCard sent arrowKey first; unhandled, it changed cards. */
		const bool left = e->key() == Qt::Key_Left;
		const auto r = m_window->sendMessage(m_window->thisCard(), "arrowKey", { left ? "left" : "right" });
		if (!r.handled && r.ok) {
			if (e->modifiers() & Qt::ControlModifier) {
				m_window->goToCard(left ? 0 : n - 1);
			} else {
				m_window->goToCard(left ? (i + n - 1) % n : (i + 1) % n);
			}
		}
		return;
	}
	QWidget::keyPressEvent(e);
}

void CardView::keyReleaseEvent(QKeyEvent *e) {
	const uint32_t message = macKeyMessage(e, false);
	const uint16_t modifiers = macEventModifiers(e->modifiers());
	if (message != 0) {
		m_window->postXcmdEvent(4, message, 0, 0, modifiers);
		if (!m_window->xcmdBusy() && !m_xcmdFocusWindow.empty()) {
			std::string hitTitle;
			if (m_window->forwardXcmdWindowEvent(m_xcmdFocusWindow, 4, message, 0, 0, 0,
					modifiers, hitTitle)) {
				return;
			}
			m_xcmdFocusWindow.clear();
		}
	}
	if (m_window->xcmdBusy()) return;
	m_activity.restart();
	QWidget::keyReleaseEvent(e);
}
