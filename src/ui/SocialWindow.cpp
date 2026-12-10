// SPDX-License-Identifier: GPL-2.0-or-later
#include "ui/SocialWindow.h"

#include "core/ChatOverlay.h"
#include "core/Input.h"
#include "core/Overlays.h"
#include "core/Studio.h"
#include "core/TitleDesign.h"
#include "core/TitleTemplate.h"
#include "core/YouTubeAuth.h"

#include <QAction>
#include <QCheckBox>
#include <QComboBox>
#include <QDesktopServices>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QJsonDocument>
#include <QKeySequence>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMessageBox>
#include <QPushButton>
#include <QSpinBox>
#include <QTimer>
#include <QUrl>
#include <QVBoxLayout>

#include <obs.hpp>
#include <util/base.h>

namespace goyo::ui {

namespace {

constexpr int kMessageRole = Qt::UserRole + 1;
constexpr int kMaxIncoming = 300;

QString lineOf(const QJsonObject &m)
{
	QString s = m.value(QStringLiteral("author")).toString();
	if (const QString amount = m.value(QStringLiteral("amount")).toString(); !amount.isEmpty())
		s += QStringLiteral(" [%1]").arg(amount);
	return s + QStringLiteral(": ") + m.value(QStringLiteral("text")).toString();
}

} // namespace

SocialWindow::SocialWindow(core::Studio &studio, QWidget *parent)
	: QWidget(parent, Qt::Window),
	  studio_(studio),
	  auth_(new core::YouTubeAuth(this))
{
	setWindowTitle(QStringLiteral("Social"));
	setObjectName(QStringLiteral("DetachedWindow"));
	setAttribute(Qt::WA_StyledBackground);
	resize(900, 560);
	auto *root = new QVBoxLayout(this);

	// ---- 계정 · 방송 ----
	auto *top = new QHBoxLayout();
	account_ = new QLabel(this);
	signIn_ = new QPushButton(this);
	signIn_->setAutoDefault(false);
	top->addWidget(new QLabel(QStringLiteral("YouTube"), this));
	top->addWidget(account_, 1);
	top->addWidget(signIn_);
	root->addLayout(top);
	auto *source = new QHBoxLayout();
	url_ = new QLineEdit(this);
	url_->setPlaceholderText(QStringLiteral("YouTube live URL (no sign-in needed). Empty = my current live stream (needs sign-in)"));
	connect_ = new QPushButton(QStringLiteral("Connect"), this);
	connect_->setCheckable(true);
	connect_->setAutoDefault(false);
	source->addWidget(url_, 1);
	source->addWidget(connect_);
	root->addLayout(source);
	status_ = new QLabel(this);
	status_->setObjectName(QStringLiteral("Hint"));
	root->addWidget(status_);

	// ---- Incoming | Queue | Live (vMix Social과 같은 흐름) ----
	auto *grid = new QGridLayout();
	const auto heading = [this](const QString &t) {
		auto *l = new QLabel(t, this);
		l->setStyleSheet(QStringLiteral("font-weight:700"));
		return l;
	};
	incoming_ = new QListWidget(this);
	incoming_->setSelectionMode(QAbstractItemView::ExtendedSelection);
	incoming_->setWordWrap(true);
	incoming_->setToolTip(QStringLiteral("Double-click to add to the Queue"));
	queue_ = new QListWidget(this);
	queue_->setWordWrap(true);
	queue_->setDragDropMode(QAbstractItemView::InternalMove);
	queue_->setToolTip(QStringLiteral("Double-click to Go Live. Drag to reorder, Delete to remove"));
	live_ = new QLabel(QStringLiteral("—"), this);
	live_->setWordWrap(true);
	live_->setAlignment(Qt::AlignTop | Qt::AlignLeft);
	live_->setMinimumWidth(200);
	live_->setStyleSheet(QStringLiteral("background:#3a1214;border:1px solid #c0392b;padding:8px;border-radius:4px"));
	// 어두운 창에 맞춰 목록도 어둡게 (흰 바탕에 연한 글자로 안 보이던 문제)
	for (QListWidget *list : {incoming_, queue_})
		list->setStyleSheet(QStringLiteral("QListWidget{background:#16181d;color:#eceef2;border:1px solid #3a3d45;font-size:13px}"
						   "QListWidget::item{padding:5px 4px;border-bottom:1px solid #262930}"
						   "QListWidget::item:selected{background:#2f5d8a;color:white}"));
	grid->addWidget(heading(QStringLiteral("Incoming")), 0, 0);
	grid->addWidget(heading(QStringLiteral("Queue")), 0, 2);
	grid->addWidget(heading(QStringLiteral("Live")), 0, 3);
	grid->addWidget(incoming_, 1, 0);
	auto *mid = new QVBoxLayout();
	auto *add = new QPushButton(QStringLiteral("▶"), this);
	add->setToolTip(QStringLiteral("Add the selected comments to the Queue"));
	add->setFixedWidth(36);
	add->setAutoDefault(false);
	mid->addStretch(1);
	mid->addWidget(add);
	mid->addStretch(1);
	grid->addLayout(mid, 1, 1);
	grid->addWidget(queue_, 1, 2);
	grid->addWidget(live_, 1, 3);
	grid->setColumnStretch(0, 3);
	grid->setColumnStretch(2, 2);
	grid->setColumnStretch(3, 2);
	root->addLayout(grid, 1);

	// ---- 자막 · 띄우기 ----
	auto *bottom = new QHBoxLayout();
	title_ = new QComboBox(this);
	title_->setMinimumWidth(180);
	title_->setToolTip(QStringLiteral("Title input to fill: first text field = name, second = message"));
	overlay_ = new QSpinBox(this);
	overlay_->setRange(1, 4);
	overlay_->setPrefix(QStringLiteral("Overlay "));
	auto *liveButton = new QPushButton(QStringLiteral("Go Live"), this);
	liveButton->setStyleSheet(QStringLiteral("font-weight:700"));
	auto *off = new QPushButton(QStringLiteral("Off"), this);
	for (QPushButton *b : {liveButton, off})
		b->setAutoDefault(false);
	autoApprove_ = new QCheckBox(QStringLiteral("Auto Queue"), this);
	autoApprove_->setToolTip(QStringLiteral("Every new comment goes straight to the Queue"));
	autoPlay_ = new QCheckBox(QStringLiteral("Auto Play"), this);
	autoPlay_->setToolTip(QStringLiteral("Show the Queue one by one at the interval, then go off"));
	interval_ = new QSpinBox(this);
	interval_->setRange(3, 120);
	interval_->setValue(8);
	interval_->setSuffix(QStringLiteral(" s"));
	bottom->addWidget(new QLabel(QStringLiteral("Title"), this));
	bottom->addWidget(title_);
	bottom->addWidget(overlay_);
	bottom->addSpacing(12);
	bottom->addWidget(liveButton);
	bottom->addWidget(off);
	bottom->addStretch(1);
	bottom->addWidget(autoApprove_);
	bottom->addWidget(autoPlay_);
	bottom->addWidget(interval_);
	root->addLayout(bottom);

	pullTimer_ = new QTimer(this);
	pullTimer_->setInterval(1000);
	connect(pullTimer_, &QTimer::timeout, this, [this]() { pull(); });
	autoTimer_ = new QTimer(this);
	connect(autoTimer_, &QTimer::timeout, this, [this]() {
		if (queue_->count() > 0)
			goLive(queue_->item(0));
		else
			goOff();
	});

	connect(signIn_, &QPushButton::clicked, this, [this]() {
		if (auth_->signedIn()) {
			connectChat(false);
			auth_->signOut();
			refreshAccount();
			return;
		}
		if (!core::YouTubeAuth::configured()) {
			QMessageBox::information(this, windowTitle(),
						 QStringLiteral("This build has no Google app registration yet, so YouTube sign-in is not available.\n"
								"(Set GOYO_YT_CLIENT_ID / GOYO_YT_CLIENT_SECRET when building.)"));
			return;
		}
		signIn_->setEnabled(false);
		account_->setText(QStringLiteral("Waiting for sign-in in the browser…"));
		auth_->signIn([](const QString &url) { QDesktopServices::openUrl(QUrl(url)); },
			      [this](bool ok, const QString &error) {
				      signIn_->setEnabled(true);
				      refreshAccount();
				      if (!ok)
					      account_->setText(QStringLiteral("Sign-in failed: %1").arg(error));
			      });
	});
	connect(connect_, &QPushButton::toggled, this, [this](bool on) { connectChat(on); });
	connect(add, &QPushButton::clicked, this, [this]() { queueSelected(); });
	connect(incoming_, &QListWidget::itemDoubleClicked, this, [this]() { queueSelected(); });
	connect(queue_, &QListWidget::itemDoubleClicked, this, [this](QListWidgetItem *item) { goLive(item); });
	connect(liveButton, &QPushButton::clicked, this, [this]() {
		const auto sel = queue_->selectedItems();
		goLive(sel.isEmpty() ? queue_->item(0) : sel.first());
	});
	connect(off, &QPushButton::clicked, this, [this]() { goOff(); });
	connect(autoPlay_, &QCheckBox::toggled, this, [this](bool on) {
		if (on) {
			autoTimer_->start(interval_->value() * 1000);
			if (!liveInput_ && queue_->count() > 0)
				goLive(queue_->item(0));
		} else {
			autoTimer_->stop();
		}
	});
	connect(interval_, &QSpinBox::valueChanged, this, [this](int s) {
		if (autoTimer_->isActive())
			autoTimer_->start(s * 1000);
	});
	auto *del = new QAction(this);
	del->setShortcut(QKeySequence::Delete);
	del->setShortcutContext(Qt::WidgetShortcut);
	queue_->addAction(del);
	connect(del, &QAction::triggered, this, [this]() { qDeleteAll(queue_->selectedItems()); });

	refreshAccount();
}

SocialWindow::~SocialWindow() = default;

void SocialWindow::showEvent(QShowEvent *e)
{
	QWidget::showEvent(e);
	refreshTitles();
	refreshAccount();
}

void SocialWindow::refreshAccount()
{
	const bool in = auth_->signedIn();
	account_->setText(in ? QStringLiteral("Signed in") : QStringLiteral("Not signed in"));
	signIn_->setText(in ? QStringLiteral("Sign Out") : QStringLiteral("Sign in with Google"));
}

void SocialWindow::refreshTitles()
{
	const int keep = title_->currentData().toInt();
	title_->clear();
	for (const auto &in : studio_.inputs())
		if (in->kind() == core::Input::Kind::Template)
			title_->addItem(QStringLiteral("%1 %2").arg(in->number()).arg(QString::fromStdString(in->name())), in->number());
	// 자막 입력이 없으면 Go Live 때 이름 · 직함 자막을 새로 만든다
	if (title_->count() == 0)
		title_->addItem(QStringLiteral("New title: Social Comment"), -1);
	title_->setCurrentIndex(std::max(0, title_->findData(keep)));
}

void SocialWindow::connectChat(bool on)
{
	delete chat_;
	chat_ = nullptr;
	pullTimer_->stop();
	if (!on) {
		status_->setText(QString());
		return;
	}
	const std::string id = core::chat_overlay::videoIdFrom(url_->text().toStdString());
	if (!url_->text().trimmed().isEmpty() && id.empty()) {
		status_->setText(QStringLiteral("That is not a YouTube live URL."));
		connect_->setChecked(false);
		return;
	}
	if (id.empty() && !auth_->signedIn()) {
		status_->setText(QStringLiteral("Paste the live URL (or sign in with Google to use your current live stream)."));
		connect_->setChecked(false);
		return;
	}
	// 주소가 있으면 키 · 로그인 없이 공개 채팅을 읽는다 (D-108). 비어 있으면 로그인한 계정의 지금 방송
	if (id.empty())
		chat_ = new core::YouTubeChat(nullptr, id, auth_, this);
	else
		chat_ = new core::YouTubePublicChat(id, this);
	pullTimer_->start();
	status_->setText(id.empty() ? QStringLiteral("Reading the chat of your current live stream…")
				    : QStringLiteral("Reading the chat of %1…").arg(QString::fromStdString(id)));
}

void SocialWindow::addItem(QListWidget *list, const QJsonObject &m, int row)
{
	auto *item = new QListWidgetItem(lineOf(m));
	item->setData(kMessageRole, QJsonDocument(m).toJson(QJsonDocument::Compact));
	if (m.value(QStringLiteral("kind")).toString() == QLatin1String("super"))
		item->setForeground(QColor(0xffa94d));
	if (row < 0)
		list->addItem(item);
	else
		list->insertItem(row, item);
}

void SocialWindow::pull()
{
	if (!chat_)
		return;
	for (const std::string &json : chat_->take()) {
		const QJsonObject m = QJsonDocument::fromJson(QByteArray::fromStdString(json)).object();
		addItem(incoming_, m, 0); // 새 댓글이 맨 위
		if (autoApprove_->isChecked())
			addItem(queue_, m);
	}
	if (!chat_->status().isEmpty())
		status_->setText(chat_->status());
	while (incoming_->count() > kMaxIncoming)
		delete incoming_->takeItem(incoming_->count() - 1);
}

void SocialWindow::queueSelected()
{
	for (QListWidgetItem *item : incoming_->selectedItems())
		addItem(queue_, QJsonDocument::fromJson(item->data(kMessageRole).toByteArray()).object());
	incoming_->clearSelection();
}

void SocialWindow::goLive(QListWidgetItem *item)
{
	if (!item)
		return;
	core::Input *title = studio_.inputByNumber(title_->currentData().toInt());
	if (title_->currentData().toInt() == -1) {
		OBSDataAutoRelease s = core::titles::defaultSettings("name_caption");
		title = studio_.createInput(core::Input::Kind::Template, "Social Comment", s);
		refreshTitles();
		if (title)
			title_->setCurrentIndex(std::max(0, title_->findData(title->number())));
	}
	if (!title || title->kind() != core::Input::Kind::Template) {
		QMessageBox::information(this, windowTitle(), QStringLiteral("Choose a Title input to show the comment on."));
		return;
	}
	const QJsonObject m = QJsonDocument::fromJson(item->data(kMessageRole).toByteArray()).object();
	OBSDataAutoRelease s = title->settings();
	const auto fields = core::titles::fieldsOf(s);
	QString name = m.value(QStringLiteral("author")).toString();
	if (const QString amount = m.value(QStringLiteral("amount")).toString(); !amount.isEmpty())
		name += QStringLiteral("  ") + amount;
	const QString text = m.value(QStringLiteral("text")).toString();
	if (fields.size() >= 2) {
		core::titles::setFieldText(s, fields[0].key, name.toStdString());
		core::titles::setFieldText(s, fields[1].key, text.toStdString());
	} else if (!fields.empty()) {
		core::titles::setFieldText(s, fields[0].key, (name + QStringLiteral(": ") + text).toStdString());
	}
	title->updateSettings(s);
	if (studio_.onInputEdited)
		studio_.onInputEdited();
	const int channel = overlay_->value() - 1;
	if (studio_.overlays().input(channel) != title)
		studio_.overlays().show(channel, title);
	liveInput_ = title->number();
	live_->setText(QStringLiteral("<b>%1</b><br>%2").arg(name.toHtmlEscaped(), text.toHtmlEscaped()));
	delete queue_->takeItem(queue_->row(item));
	blog(LOG_INFO, "[소셜] 댓글 띄움: 입력 %d, 오버레이 %d", liveInput_, channel + 1);
	if (autoPlay_->isChecked())
		autoTimer_->start(interval_->value() * 1000);
}

void SocialWindow::goOff()
{
	const int channel = overlay_->value() - 1;
	if (liveInput_ && studio_.overlays().input(channel) == studio_.inputByNumber(liveInput_))
		studio_.overlays().hide(channel);
	liveInput_ = 0;
	live_->setText(QStringLiteral("—"));
}

} // namespace goyo::ui
