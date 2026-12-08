// SPDX-License-Identifier: GPL-2.0-or-later
#include "ui/PluginWidgets.h"

#include <QApplication>
#include <QComboBox>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QHash>
#include <QLabel>
#include <QListWidget>
#include <QMessageBox>
#include <QPointer>
#include <QPushButton>
#include <QResizeEvent>
#include <QTimer>
#include <QToolButton>
#include <QVBoxLayout>

namespace goyo::ui {

// ---------------------------------------------------------------- Plugins 탭

PluginPage::PluginPage(core::PluginChain *chain, QString title, std::function<void()> changed, QWidget *parent)
	: QWidget(parent),
	  chain_(chain),
	  title_(std::move(title)),
	  changed_(std::move(changed))
{
	auto *g = new QGridLayout(this);
	g->setContentsMargins(12, 10, 10, 10);
	g->setHorizontalSpacing(4);
	g->setVerticalSpacing(10);
	list_ = new QListWidget(this);
	list_->setObjectName(QStringLiteral("PluginList"));
	g->addWidget(list_, 0, 0);

	auto *order = new QVBoxLayout();
	order->setSpacing(4);
	order->addStretch(1);
	up_ = new QToolButton(this);
	up_->setArrowType(Qt::UpArrow);
	up_->setToolTip(QStringLiteral("Move Up"));
	down_ = new QToolButton(this);
	down_->setArrowType(Qt::DownArrow);
	down_->setToolTip(QStringLiteral("Move Down"));
	for (QToolButton *b : {up_, down_}) {
		b->setObjectName(QStringLiteral("PluginOrder"));
		b->setFixedSize(30, 30);
		order->addWidget(b);
	}
	order->addStretch(1);
	g->addLayout(order, 0, 1);

	auto *row = new QHBoxLayout();
	row->setSpacing(4);
	auto *add = new QPushButton(QStringLiteral("+"), this);
	add->setToolTip(QStringLiteral("Add Plugin"));
	remove_ = new QPushButton(QStringLiteral("-"), this);
	remove_->setToolTip(QStringLiteral("Remove Plugin"));
	for (QPushButton *b : {add, remove_}) {
		b->setObjectName(QStringLiteral("PluginAdd"));
		b->setFixedSize(36, 36);
		b->setAutoDefault(false);
		row->addWidget(b);
	}
	row->addStretch(1);
	editor_ = new QPushButton(QStringLiteral("Show Editor"), this);
	editor_->setFixedSize(208, 34);
	editor_->setAutoDefault(false);
	row->addWidget(editor_);
	g->addLayout(row, 1, 0);

	connect(add, &QPushButton::clicked, this, &PluginPage::addPlugin);
	connect(remove_, &QPushButton::clicked, this, [this]() {
		chain_->remove(list_->currentRow());
		changed_();
	});
	const auto move = [this](int by) {
		const int from = list_->currentRow(), to = from + by;
		chain_->move(from, to);
		changed_();
		list_->setCurrentRow(to);
	};
	connect(up_, &QToolButton::clicked, this, [move]() { move(-1); });
	connect(down_, &QToolButton::clicked, this, [move]() { move(1); });
	connect(editor_, &QPushButton::clicked, this, &PluginPage::showEditor);
	connect(list_, &QListWidget::itemDoubleClicked, this, &PluginPage::showEditor);
	connect(list_, &QListWidget::currentRowChanged, this, &PluginPage::updateButtons);
	connect(list_, &QListWidget::itemChanged, this, [this](QListWidgetItem *it) {
		const int row = list_->row(it);
		if (filling_ || row < 0 || row >= int(chain_->items().size()))
			return;
		chain_->items()[size_t(row)]->on = it->checkState() == Qt::Checked;
		changed_();
	});
	refresh();
}

void PluginPage::refresh()
{
	filling_ = true;
	const auto &items = chain_->items();
	const int current = list_->currentRow();
	while (list_->count() > int(items.size()))
		delete list_->takeItem(list_->count() - 1);
	for (int i = 0; i < int(items.size()); ++i) {
		if (i >= list_->count())
			list_->addItem(new QListWidgetItem());
		QListWidgetItem *it = list_->item(i);
		const auto &p = items[size_t(i)];
		const QString name = QString::fromStdString(p->info.name);
		it->setFlags(Qt::ItemIsEnabled | Qt::ItemIsSelectable | Qt::ItemIsUserCheckable);
		it->setText(p->plugin ? name : QStringLiteral("%1 (not available)").arg(name));
		it->setToolTip(p->plugin ? QStringLiteral("Latency %1 ms").arg(p->plugin->latencyMs(), 0, 'f', 1) : QString::fromStdString(p->error));
		it->setCheckState(p->on ? Qt::Checked : Qt::Unchecked);
	}
	if (list_->currentRow() < 0 && list_->count() > 0)
		list_->setCurrentRow(std::clamp(current, 0, list_->count() - 1));
	filling_ = false;
	updateButtons();
}

void PluginPage::updateButtons()
{
	const int row = list_->currentRow(), n = int(chain_->items().size());
	const bool any = row >= 0 && row < n;
	up_->setEnabled(any && row > 0);
	down_->setEnabled(any && row < n - 1);
	remove_->setEnabled(any);
	editor_->setEnabled(any && chain_->items()[size_t(row)]->plugin);
}

void PluginPage::addPlugin()
{
	AddPluginDialog dlg(this);
	if (dlg.exec() != QDialog::Accepted)
		return;
	std::string error;
	if (!chain_->add(dlg.plugin(), error)) {
		QMessageBox::warning(this, QStringLiteral("Add Plugin"), QString::fromStdString(error));
		return;
	}
	changed_();
	list_->setCurrentRow(list_->count() - 1);
}

void PluginPage::showEditor()
{
	const int row = list_->currentRow();
	if (row < 0 || row >= int(chain_->items().size()))
		return;
	const auto &item = chain_->items()[size_t(row)];
	if (!item->plugin)
		return;
	// 설정 창을 닫아도 편집 창은 남도록 메인 창에 붙인다
	if (!PluginEditor::open(item, title_, changed_, window()->parentWidget() ? window()->parentWidget() : window()))
		QMessageBox::information(this, QStringLiteral("Show Editor"), QStringLiteral("This plugin does not have an editor."));
}

// ---------------------------------------------------------------- Add Plugin

AddPluginDialog::AddPluginDialog(QWidget *parent) : QDialog(parent)
{
	setObjectName(QStringLiteral("AudioSettings"));
	setWindowTitle(QStringLiteral("Add Plugin"));
	auto *root = new QVBoxLayout(this);
	root->setContentsMargins(0, 0, 0, 0);
	root->setSpacing(0);
	auto *g = new QGridLayout();
	g->setContentsMargins(20, 18, 40, 8);
	g->setHorizontalSpacing(12);
	g->setVerticalSpacing(6);
	const auto combo = [this, g](const QString &name, int row) {
		auto *l = new QLabel(name, this);
		l->setObjectName(QStringLiteral("AudioSmall"));
		l->setMinimumWidth(90);
		l->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
		g->addWidget(l, row, 0);
		auto *c = new QComboBox(this);
		c->setMinimumWidth(310);
		g->addWidget(c, row, 1);
		return c;
	};
	driver_ = combo(QStringLiteral("Driver"), 0);
	plugin_ = combo(QStringLiteral("Plugin"), 1);
	message_ = new QLabel(this);
	message_->setObjectName(QStringLiteral("AudioHint"));
	message_->setWordWrap(true);
	message_->setMinimumHeight(30);
	g->addWidget(message_, 2, 1);
	root->addLayout(g);

	auto *foot = new QWidget(this);
	foot->setObjectName(QStringLiteral("AudioFoot"));
	foot->setAttribute(Qt::WA_StyledBackground);
	auto *fl = new QHBoxLayout(foot);
	fl->setContentsMargins(8, 8, 8, 8);
	fl->addStretch(1);
	ok_ = new QPushButton(QStringLiteral("OK"), foot);
	auto *cancel = new QPushButton(QStringLiteral("Cancel"), foot);
	ok_->setFixedSize(112, 36);
	cancel->setFixedSize(150, 36);
	ok_->setDefault(true);
	for (QPushButton *b : {ok_, cancel}) {
		b->setObjectName(QStringLiteral("AudioClose"));
		fl->addWidget(b);
	}
	root->addWidget(foot);
	connect(ok_, &QPushButton::clicked, this, &QDialog::accept);
	connect(cancel, &QPushButton::clicked, this, &QDialog::reject);

	for (const core::PluginDriver &d : core::plugins::drivers())
		driver_->addItem(QString::fromStdString(d.name), QString::fromStdString(d.id));
	connect(driver_, &QComboBox::currentIndexChanged, this, &AddPluginDialog::loadEffects);
	loadEffects();
	layout()->setSizeConstraint(QLayout::SetFixedSize);
}

void AddPluginDialog::loadEffects()
{
	plugin_->clear();
	effects_.clear();
	std::string error;
	if (driver_->count() == 0) {
		error = "No VST3 plugins found. Install a plugin and open this window again.";
	} else {
		QApplication::setOverrideCursor(Qt::WaitCursor);
		effects_ = core::plugins::effects(driver_->currentData().toString().toStdString(), error);
		QApplication::restoreOverrideCursor();
	}
	for (const core::PluginInfo &p : effects_)
		plugin_->addItem(QString::fromStdString(p.name));
	message_->setText(QString::fromStdString(error));
	ok_->setEnabled(!effects_.empty());
}

core::PluginInfo AddPluginDialog::plugin() const
{
	const int i = plugin_->currentIndex();
	return i >= 0 && i < int(effects_.size()) ? effects_[size_t(i)] : core::PluginInfo();
}

// ---------------------------------------------------------------- 편집 창

namespace {
QHash<core::PluginChain::Item *, PluginEditor *> &openEditors()
{
	static QHash<core::PluginChain::Item *, PluginEditor *> map;
	return map;
}
} // namespace

bool PluginEditor::open(const core::PluginChain::ItemPtr &item, const QString &title, std::function<void()> changed, QWidget *parent)
{
	PluginEditor *w = openEditors().value(item.get());
	if (!w) {
		w = new PluginEditor(item, std::move(changed), parent);
		w->setWindowTitle(QStringLiteral("%1 - %2").arg(QString::fromStdString(item->info.name), title));
		if (!w->attach()) {
			delete w;
			return false;
		}
	}
	w->show();
	w->raise();
	w->activateWindow();
	return true;
}

PluginEditor::PluginEditor(core::PluginChain::ItemPtr item, std::function<void()> changed, QWidget *parent)
	: QWidget(parent, Qt::Dialog),
	  item_(std::move(item)),
	  changed_(std::move(changed))
{
	setAttribute(Qt::WA_DeleteOnClose);
	host_ = new QWidget(this);
	host_->setAttribute(Qt::WA_DontCreateNativeAncestors);
	host_->setAttribute(Qt::WA_NativeWindow);
	openEditors().insert(item_.get(), this);
	item_->onGone = [this]() {
		changed_ = nullptr; // 입력이 지워지는 중일 수 있다
		delete this;
	};
	auto *timer = new QTimer(this);
	timer->setInterval(40);
	connect(timer, &QTimer::timeout, this, [this]() { item_->plugin->poll(); });
	timer->start();
}

PluginEditor::~PluginEditor()
{
	openEditors().remove(item_.get());
	item_->plugin->closeEditor();
	// onGone 안에서 지워지는 중이면 그 함수가 끝난 뒤에 비워져야 하므로 여기서는 손대지 않는다
	if (changed_)
		item_->onGone = nullptr;
}

bool PluginEditor::attach()
{
	int w = 0, h = 0;
	bool resizable = false;
	const auto fit = [this](int width, int height) {
		if (resizing_) // 크기를 맞추는 중에 다시 불린 것
			return;
		resizing_ = true;
		const bool fixed = minimumSize() == maximumSize();
		if (fixed)
			setFixedSize(width, height);
		else
			resize(width, height);
		host_->setGeometry(0, 0, width, height);
		resizing_ = false;
	};
	if (!item_->plugin->openEditor(reinterpret_cast<void *>(host_->winId()), w, h, resizable, fit))
		return false;
	if (resizable) {
		setMinimumSize(80, 60);
		resize(w, h);
	} else {
		setFixedSize(w, h);
	}
	host_->setGeometry(0, 0, w, h);
	return true;
}

void PluginEditor::resizeEvent(QResizeEvent *event)
{
	QWidget::resizeEvent(event);
	if (resizing_)
		return;
	host_->setGeometry(rect());
	item_->plugin->resizeEditor(width(), height());
}

void PluginEditor::closeEvent(QCloseEvent *event)
{
	if (changed_)
		changed_(); // 편집 화면에서 값이 바뀌었을 수 있다
	QWidget::closeEvent(event);
}

} // namespace goyo::ui
