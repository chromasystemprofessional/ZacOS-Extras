#include "cardview.h"

#include "zaccardwindow.h"

#include <QKeyEvent>
#include <QMenu>
#include <QMouseEvent>
#include <QPainter>
#include <QWheelEvent>

using namespace zaccard;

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

void CardView::mousePressEvent(QMouseEvent *e) {
	if (e->button() != Qt::LeftButton) return;
	const QPoint pos = e->position().toPoint();
	bool background = false;
	const Part *part = partAt(pos, background);
	RenderState &state = m_window->renderState();
	const Tool tool = ZacCardWindow::tool();
	if (tool != Tool::Browse) {
		/* The Button and Field tools select a card part of their kind. */
		const Card &card = m_window->card();
		state.selectedPart = 0;
		for (auto it = card.parts.rbegin(); it != card.parts.rend(); ++it) {
			if (it->visible && it->isButton == (tool == Tool::Button) && it->rect.contains(pos.x(), pos.y())) {
				state.selectedPart = it->id;
				state.selectedOnBackground = false;
				break;
			}
		}
		refresh();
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
	}
	/* Clicking an unlocked field would start editing it: stacks open read-only. */
}

void CardView::mouseMoveEvent(QMouseEvent *e) {
	if (m_track == Track::None || m_trackCard != m_window->currentCard()) return;
	const QPoint pos = e->position().toPoint();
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
