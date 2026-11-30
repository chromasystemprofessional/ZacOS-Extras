#pragma once

/*
 * A stack window: the card, HyperCard's menus, and the HyperTalk host the
 * stack's scripts talk to. Stacks open read-only: scripts can change text
 * and properties in memory, and nothing is ever written back.
 */

#include "cardrenderer.h"
#include "hypertalk.h"
#include "macfile.h"
#include "stack.h"

#include <QMainWindow>
#include <QPointer>
#include <memory>

class QAction;
class CardView;

class ZacCardWindow : public QMainWindow, public zaccard::hypertalk::Host {
public:
	/* Open a stack in a new window; on failure tells the user and returns null. */
	static ZacCardWindow *open(const QString &path);
	/* The Open Stack dialog. */
	static void openDialog(QWidget *parent);
	/* The stack window in front, for the Message Box and the tools. */
	static ZacCardWindow *active();
	static zaccard::Tool tool();
	static void setTool(zaccard::Tool tool);
	static bool scriptsEnabled;

	ZacCardWindow(const QString &path, std::unique_ptr<zaccard::Stack> stack, const zaccard::MacFile &info);
	~ZacCardWindow() override;

	zaccard::Stack &stack() { return *m_stack; }
	zaccard::CardRenderer &renderer() { return m_renderer; }
	zaccard::RenderState &renderState() { return m_state; }
	int currentCard() const { return m_current; }
	const zaccard::Card &card() const { return m_stack->cards[size_t(m_current)]; }
	zaccard::Card &card() { return m_stack->cards[size_t(m_current)]; }
	const zaccard::Background &background() const { return *m_stack->background(card().backgroundId); }
	QString stackName() const;

	/* Go to a card by index, sending closeCard/openCard and the rest. */
	void goToCard(int index, bool remember = true);
	/* Send a message through the scripts, reporting any script error. */
	zaccard::hypertalk::Result sendMessage(const zaccard::hypertalk::ObjectRef &target,
		const std::string &message, const std::vector<std::string> &args = {}, bool system = false);
	zaccard::hypertalk::Result runMessageBox(const std::string &line);
	zaccard::hypertalk::ObjectRef partRef(const zaccard::Part &part, bool background) const;
	void refresh();
	void showInfo(bool background, int partId);
	void showCardInfo();
	void showBackgroundInfo();
	void showStackInfo();

	/* hypertalk::Host */
	zaccard::hypertalk::ObjectRef parent(const zaccard::hypertalk::ObjectRef &object) override;
	std::string script(const zaccard::hypertalk::ObjectRef &object) override;
	zaccard::hypertalk::ObjectRef thisCard() override;
	bool resolve(const zaccard::hypertalk::ObjectSpec &spec, zaccard::hypertalk::ObjectRef &out) override;
	bool property(const zaccard::hypertalk::ObjectRef &object, const std::string &name, std::string &value) override;
	bool setProperty(const zaccard::hypertalk::ObjectRef &object, const std::string &name,
		const std::string &value, std::string &error) override;
	std::string text(const zaccard::hypertalk::ObjectRef &part) override;
	void setText(const zaccard::hypertalk::ObjectRef &part, const std::string &text) override;
	bool goTo(const zaccard::hypertalk::ObjectRef &card) override;
	bool goBack() override;
	int count(zaccard::hypertalk::ObjectSpec::Type type, zaccard::hypertalk::ObjectSpec::Layer layer) override;
	std::string answer(const std::string &prompt, const std::vector<std::string> &buttons) override;
	bool ask(const std::string &prompt, const std::string &initial, std::string &reply) override;
	void beep() override;
	std::string messageBox() override;
	void setMessageBox(const std::string &text) override;
	void showMessageBox(bool show) override;
	void wait(int ticks) override;

protected:
	void closeEvent(QCloseEvent *event) override;
	void changeEvent(QEvent *event) override;

private:
	void buildMenus();
	void updateMenus();
	zaccard::Part *findPart(const zaccard::hypertalk::ObjectRef &ref, zaccard::Layer **layer = nullptr);
	void reportError(const zaccard::hypertalk::Result &result);

	QString m_path;
	std::unique_ptr<zaccard::Stack> m_stack;
	zaccard::MacFile m_info;
	zaccard::CardRenderer m_renderer;
	zaccard::hypertalk::Engine m_engine;
	zaccard::RenderState m_state;
	int m_current = 0;
	std::vector<int> m_history; /* card IDs, for Back */
	CardView *m_view = nullptr;
	QAction *m_prev = nullptr, *m_next = nullptr, *m_first = nullptr, *m_last = nullptr;
	QAction *m_back = nullptr;
	int m_errorsShown = 0;
};
