#include "cardview.h"

#include "zaccardwindow.h"

#include <QKeyEvent>
#include <QMenu>
#include <QMouseEvent>
#include <QPainter>
#include <QPlainTextEdit>
#include <QWheelEvent>
#include <algorithm>
#include <cmath>
#include <vector>

using namespace zaccard;

namespace {

bool paintTool(Tool tool) {
	switch (tool) {
	case Tool::Pencil: case Tool::Brush: case Tool::Eraser: case Tool::Line:
	case Tool::Rectangle: case Tool::Bucket: case Tool::Oval:
		return true;
	default:
		return false;
	}
}

int partNextId(const Layer &layer) {
	int id = std::max(layer.nextPartId, 1);
	for (const Part &part : layer.parts) {
		id = std::max(id, part.id + 1);
	}
	return id;
}

} // namespace

CardView::CardView(ZacCardWindow *window) : QWidget(window), m_window(window) {
	setFixedSize(window->stack().width, window->stack().height);
	setFocusPolicy(Qt::StrongFocus);
	setMouseTracking(false);
	m_repeat.setInterval(80);
	m_repeat.callOnTimeout(this, [this] { scrollStep(); });
	refresh();
}

QSize CardView::sizeHint() const {
	return QSize(m_window->stack().width, m_window->stack().height);
}

void CardView::refresh() {
	m_image = m_window->renderer().render(m_window->currentCard(), m_window->renderState());
	update();
}

void CardView::paintEvent(QPaintEvent *) {
	QPainter p(this);
	p.drawImage(0, 0, m_image);
	if (m_showPreview) {
		p.setBrush(Qt::NoBrush);
		p.setPen(QPen(Qt::white, 1, Qt::DotLine));
		p.drawRect(m_preview.adjusted(-1, -1, 1, 1));
		p.setPen(QPen(Qt::black, 1, Qt::DotLine));
		p.drawRect(m_preview);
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

void CardView::plot(int x, int y, bool erase) {
	Layer &layer = editLayer();
	MaskedBitmap *bitmap = paintBitmap();
	if (!bitmap) return;
	const int radius = (m_paintTool == Tool::Brush || m_paintTool == Tool::Eraser) ? 1 : 0;
	for (int dy = -radius; dy <= radius; dy++) {
		for (int dx = -radius; dx <= radius; dx++) {
			const int px = x + dx, py = y + dy;
			if (px < 0 || py < 0 || px >= bitmap->width || py >= bitmap->height) continue;
			const size_t at = size_t(py) * size_t(bitmap->width) + size_t(px);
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
	if (tool == Tool::Line) {
		line(x0, y0, x1, y1, erase);
		return;
	}
	if (tool == Tool::Rectangle) {
		line(x0, y0, x1, y0, erase);
		line(x1, y0, x1, y1, erase);
		line(x1, y1, x0, y1, erase);
		line(x0, y1, x0, y0, erase);
		return;
	}
	if (tool == Tool::Oval) {
		const int left = std::min(x0, x1), right = std::max(x0, x1);
		const int top = std::min(y0, y1), bottom = std::max(y0, y1);
		const double cx = (left + right) / 2.0, cy = (top + bottom) / 2.0;
		const double rx = std::max((right - left) / 2.0, 0.5);
		const double ry = std::max((bottom - top) / 2.0, 0.5);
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

void CardView::bucket(int x, int y, bool erase) {
	Layer &layer = editLayer();
	MaskedBitmap *bitmap = paintBitmap();
	if (!bitmap || bitmap->width <= 0 || bitmap->height <= 0 ||
			x < 0 || y < 0 || x >= bitmap->width || y >= bitmap->height) {
		return;
	}
	const uint8_t target = bitmap->image[size_t(y) * size_t(bitmap->width) + size_t(x)];
	const uint8_t fill = erase ? 0 : 1;
	if (target == fill) return;
	std::vector<size_t> stack{ size_t(y) * size_t(bitmap->width) + size_t(x) };
	bitmap->image[stack.front()] = fill;
	bitmap->mask[stack.front()] = 1;
	while (!stack.empty()) {
		const size_t at = stack.back();
		stack.pop_back();
		const int px = int(at % size_t(bitmap->width));
		const int py = int(at / size_t(bitmap->width));
		const int dx[4] = { 1, -1, 0, 0 }, dy[4] = { 0, 0, 1, -1 };
		for (int i = 0; i < 4; i++) {
			const int nx = px + dx[i], ny = py + dy[i];
			if (nx < 0 || ny < 0 || nx >= bitmap->width || ny >= bitmap->height) continue;
			const size_t next = size_t(ny) * size_t(bitmap->width) + size_t(nx);
			if (bitmap->image[next] != target) continue;
			bitmap->image[next] = fill;
			bitmap->mask[next] = 1;
			stack.push_back(next);
		}
	}
	m_window->renderer().invalidatePicture(layer.bitmapId);
}

bool CardView::paintPress(QPoint pos, Tool tool) {
	if (!paintTool(tool)) return false;
	m_window->beginUndo("Paint");
	RenderState &state = m_window->renderState();
	m_paintTool = tool;
	m_paintErase = tool == Tool::Eraser;
	m_paintBackground = state.editBackground;
	m_paintStart = m_paintLast = pos;
	m_painting = true;
	MaskedBitmap *bitmap = paintBitmap();
	if (!bitmap) {
		m_painting = false;
		return true;
	}
	m_snapshot = *bitmap;
	if (tool == Tool::Bucket) {
		bucket(pos.x(), pos.y(), m_paintErase);
		paintRelease();
		return true;
	}
	if (tool == Tool::Pencil || tool == Tool::Brush || tool == Tool::Eraser) {
		plot(pos.x(), pos.y(), m_paintErase);
	}
	refresh();
	return true;
}

void CardView::paintMove(QPoint pos) {
	if (!m_painting) return;
	if (m_paintTool == Tool::Pencil || m_paintTool == Tool::Brush || m_paintTool == Tool::Eraser) {
		line(m_paintLast.x(), m_paintLast.y(), pos.x(), pos.y(), m_paintErase);
		m_paintLast = pos;
	} else {
		MaskedBitmap *bitmap = paintBitmap();
		if (!bitmap) return;
		*bitmap = m_snapshot;
		shape(m_paintStart.x(), m_paintStart.y(), pos.x(), pos.y(), m_paintTool, m_paintErase);
	}
	refresh();
}

void CardView::paintRelease() {
	if (!m_painting) return;
	m_painting = false;
	m_window->touch();
	refresh();
}

bool CardView::partPress(QPoint pos, Tool tool) {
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
	const QPoint pos = e->position().toPoint();
	bool background = false;
	const Part *part = partAt(pos, background);
	RenderState &state = m_window->renderState();
	const Tool tool = ZacCardWindow::tool();
	if (tool == Tool::Button || tool == Tool::Field) {
		partPress(pos, tool);
		return;
	}
	if (paintTool(tool)) {
		paintPress(pos, tool);
		return;
	}
	if (tool != Tool::Browse) {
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
	if (part->lockText) {
		m_track = Track::Field;
		m_window->sendMessage(m_window->partRef(*part, background), "mouseDown");
	} else if (!part->isButton) {
		beginFieldEdit(*part, background);
	}
}

void CardView::beginFieldEdit(const Part &part, bool background) {
	finishFieldEdit(true);
	m_editPart = part.id;
	m_editBackground = background;
	m_editMultiple = part.multipleLines || part.style == PartStyle::Scrolling;
	m_editor = new QPlainTextEdit(this);
	m_editor->setGeometry(CardRenderer::fieldTextRect(part));
	m_editor->setFont(m_window->renderer().font(part.fontId, part.textSize, part.textStyle));
	m_editor->setFrameShape(QFrame::NoFrame);
	m_editor->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
	m_editor->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
	m_editor->setLineWrapMode(part.dontWrap ? QPlainTextEdit::NoWrap : QPlainTextEdit::WidgetWidth);
	QPalette palette = m_editor->palette();
	palette.setColor(QPalette::Base, Qt::white);
	palette.setColor(QPalette::Text, Qt::black);
	m_editor->setPalette(palette);
	const PartContent *content = partText(m_window->stack(), m_window->card(), part, background);
	QString text = content ? toQString(content->text) : QString();
	text.replace('\r', '\n');
	m_editor->setPlainText(text);
	m_editor->selectAll();
	m_editor->installEventFilter(this);
	m_editor->show();
	m_editor->setFocus();
}

void CardView::finishFieldEdit(bool commit) {
	if (!m_editor) return;
	QPlainTextEdit *editor = m_editor;
	m_editor = nullptr;
	QString text = editor->toPlainText();
	text.replace('\n', '\r');
	editor->removeEventFilter(this);
	editor->hide();
	editor->deleteLater();
	if (commit) {
		Layer &layer = m_editBackground
			? static_cast<Layer &>(*m_window->stack().background(m_window->card().backgroundId))
			: static_cast<Layer &>(m_window->card());
		Part *part = const_cast<Part *>(layer.part(m_editPart));
		if (part) {
			const PartContent *current = partText(m_window->stack(), m_window->card(), *part,
				m_editBackground);
			if (!current || current->text != fromQString(text)) {
				m_window->beginUndo("Edit Text");
				setPartText(m_window->stack(), m_window->card(), *part, m_editBackground,
					fromQString(text));
				m_window->touch();
			}
		}
	}
	refresh();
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

void CardView::mouseMoveEvent(QMouseEvent *e) {
	const QPoint pos = e->position().toPoint();
	if (m_painting) {
		paintMove(pos);
		return;
	}
	if (m_creatingPart || m_movingPart) {
		partMove(pos);
		return;
	}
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
	if (m_painting) {
		paintRelease();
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
		} else if (part->style == PartStyle::Radio) {
			/* radio buttons in a family: only one is on */
			for (Part &other : layer.parts) {
				if (other.isButton && part->family != 0 && other.family == part->family) {
					setPartHilite(card, other, m_trackBackground, false);
				}
			}
			setPartHilite(card, *part, m_trackBackground, true);
		}
	}
	refresh();
	m_window->sendMessage(m_window->partRef(*part, m_trackBackground), "mouseUp");
}

void CardView::mouseDoubleClickEvent(QMouseEvent *e) {
	const Tool tool = ZacCardWindow::tool();
	if (tool == Tool::Browse) {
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
	bool background = false;
	const Part *part = partAt(e->position().toPoint(), background);
	if (!part || part->isButton || part->style != PartStyle::Scrolling) return;
	const int line = m_window->renderer().fieldLineHeight(m_window->card(), *part, background);
	scrollField(background, part->id, e->angleDelta().y() > 0 ? -line : line);
}

void CardView::keyPressEvent(QKeyEvent *e) {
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
	}
	if ((e->key() == Qt::Key_Delete || e->key() == Qt::Key_Backspace) &&
			(m_window->renderState().tool == Tool::Button ||
				m_window->renderState().tool == Tool::Field)) {
		deleteSelectedPart();
		return;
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
