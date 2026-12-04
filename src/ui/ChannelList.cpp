// SPDX-License-Identifier: GPL-2.0-or-later
#include "ui/ChannelList.h"

#include "core/Outputs.h"
#include "core/Studio.h"
#include "ui/OutputDialogs.h"
#include "ui/Theme.h"

#include <QCheckBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QLocale>
#include <QMessageBox>
#include <QPushButton>
#include <QScrollArea>
#include <QStyle>
#include <QToolButton>
#include <QVBoxLayout>

#include <util/platform.h>

#include <functional>

namespace goyo::ui {

namespace {

using State = core::Outputs::State;

QString elapsedText(int64_t startedNs)
{
	if (startedNs <= 0)
		return {};
	const int64_t sec = (int64_t(os_gettime_ns()) - startedNs) / 1000000000;
	return QStringLiteral("%1:%2:%3")
		.arg(sec / 3600, 2, 10, QLatin1Char('0'))
		.arg((sec / 60) % 60, 2, 10, QLatin1Char('0'))
		.arg(sec % 60, 2, 10, QLatin1Char('0'));
}

QString presetIcon(const std::string &preset)
{
	if (preset == "youtube")
		return QStringLiteral("youtube");
	if (preset == "chzzk")
		return QStringLiteral("chzzk");
	return QStringLiteral("globe");
}

void repolish(QWidget *w)
{
	w->style()->unpolish(w);
	w->style()->polish(w);
}

} // namespace

// 한 줄: [사용] 아이콘 이름 · ● 상태 · 1080p30 / 6,000 kbps · [시작] [⚙] [삭제]
class ChannelRow : public QFrame {
public:
	ChannelRow(core::Studio &studio, const std::string &id, bool full, QWidget *parent)
		: QFrame(parent), studio_(studio), id_(id), full_(full)
	{
		setObjectName(QStringLiteral("ChannelRow"));
		setProperty("full", full);
		setAttribute(Qt::WA_StyledBackground);
		auto *col = new QVBoxLayout(this);
		col->setContentsMargins(full ? 10 : 8, full ? 6 : 2, 6, full ? 6 : 2);
		col->setSpacing(2);
		auto *l = new QHBoxLayout();
		l->setSpacing(8);
		col->addLayout(l);

		if (full) {
			enabled_ = new QCheckBox(this);
			enabled_->setToolTip(QStringLiteral("‘방송 송출’ 버튼으로 함께 시작"));
			QObject::connect(enabled_, &QCheckBox::toggled, this, [this](bool on) {
				const core::Outputs::Channel *c = studio_.outputs().channel(id_);
				if (!c || c->enabled == on)
					return;
				core::Outputs::Channel copy = *c;
				copy.enabled = on;
				if (studio_.outputs().updateChannel(copy) && onEdited)
					onEdited();
			});
			l->addWidget(enabled_);
		}
		icon_ = new QLabel(this);
		icon_->setFixedSize(18, 18);
		l->addWidget(icon_);
		name_ = new QLabel(this);
		name_->setObjectName(QStringLiteral("ChannelName"));
		name_->setMinimumWidth(70);
		name_->setMaximumWidth(full ? 110 : 140);
		l->addWidget(name_);
		state_ = new QLabel(this);
		state_->setObjectName(QStringLiteral("ChannelState"));
		state_->setMinimumWidth(full ? 120 : 110);
		l->addWidget(state_);
		l->addStretch(1);
		detail_ = new QLabel(this);
		detail_->setObjectName(QStringLiteral("ChannelDetail"));
		// 짧은 목록은 design.png처럼 한 줄에, 송출 채널 탭은 버튼이 많아 아랫줄에
		if (full) {
			detail_->setProperty("sub", true);
			col->addWidget(detail_);
		} else {
			l->addWidget(detail_);
		}
		if (full) {
			toggle_ = new QPushButton(this);
			toggle_->setProperty("role", "channelToggle");
			toggle_->setFocusPolicy(Qt::NoFocus);
			QObject::connect(toggle_, &QPushButton::clicked, this, [this]() {
				const State st = studio_.outputs().status(id_).state;
				if (st == State::Idle || st == State::Error) {
					std::string error;
					if (!studio_.outputs().startChannel(id_, error) && !error.empty())
						QMessageBox::warning(window(), QStringLiteral("방송 송출"),
								     QString::fromStdString(error));
				} else {
					studio_.outputs().stopChannel(id_);
				}
			});
			l->addWidget(toggle_);
		}
		gear_ = new QToolButton(this);
		gear_->setProperty("role", "channelGear");
		gear_->setIcon(theme::icon(QStringLiteral("gear")));
		gear_->setIconSize(QSize(15, 15));
		gear_->setToolTip(QStringLiteral("채널 설정"));
		QObject::connect(gear_, &QToolButton::clicked, this, [this]() {
			if (onEdit)
				onEdit(id_);
		});
		l->addWidget(gear_);
		if (full) {
			remove_ = new QToolButton(this);
			remove_->setProperty("role", "channelGear");
			remove_->setIcon(theme::icon(QStringLiteral("trash"), theme::kTextDim));
			remove_->setIconSize(QSize(15, 15));
			remove_->setToolTip(QStringLiteral("채널 삭제"));
			QObject::connect(remove_, &QToolButton::clicked, this, [this]() {
				if (onRemove)
					onRemove(id_);
			});
			l->addWidget(remove_);
			error_ = new QLabel(this);
			error_->setObjectName(QStringLiteral("ChannelError"));
			error_->setWordWrap(true);
			error_->hide();
			col->addWidget(error_);
		}
	}

	void refresh()
	{
		core::Outputs &o = studio_.outputs();
		const core::Outputs::Channel *c = o.channel(id_);
		if (!c)
			return;
		const core::Outputs::ChannelStatus st = o.status(id_);
		if (iconName_ != presetIcon(c->preset)) {
			iconName_ = presetIcon(c->preset);
			icon_->setPixmap(theme::icon(iconName_, theme::kTextDim).pixmap(QSize(18, 18), devicePixelRatioF()));
		}
		name_->setText(QString::fromStdString(c->name));
		name_->setToolTip(QString::fromStdString(c->server));

		// 상태 점 색: ready(초록) live(빨강) warn(주황) off(회색)
		QString text = QString::fromUtf8(core::Outputs::stateText(st.state));
		QString tone = QStringLiteral("ready");
		switch (st.state) {
		case State::Idle:
			if (!hasKey()) {
				text = QStringLiteral("키 없음");
				tone = QStringLiteral("warn");
			} else if (!c->enabled) {
				text = QStringLiteral("사용 안 함");
				tone = QStringLiteral("off");
			}
			break;
		case State::Live:
			text += QLatin1Char(' ') + elapsedText(st.startedNs);
			tone = QStringLiteral("live");
			break;
		case State::Starting:
		case State::Stopping:
			tone = QStringLiteral("warn");
			break;
		case State::Reconnecting:
			if (st.retrySeconds > 0)
				text += QStringLiteral(" (%1초 뒤)").arg(st.retrySeconds);
			tone = QStringLiteral("warn");
			break;
		case State::Error:
			tone = QStringLiteral("live");
			break;
		}
		state_->setText(QStringLiteral("●  ") + text);
		state_->setToolTip(QString::fromStdString(st.error));
		if (state_->property("tone").toString() != tone) {
			state_->setProperty("tone", tone);
			repolish(state_);
		}
		const QString detail =
			QStringLiteral("%1 / %2 kbps")
				.arg(QString::fromStdString(core::Outputs::videoSummary()),
				     QLocale(QLocale::English).toString(o.streamSettings().videoBitrate));
		detail_->setText(detail);

		const bool busy = st.state != State::Idle && st.state != State::Error;
		gear_->setEnabled(!busy);
		if (full_) {
			{
				const QSignalBlocker block(enabled_);
				enabled_->setChecked(c->enabled);
			}
			enabled_->setEnabled(!busy);
			remove_->setEnabled(!busy);
			toggle_->setText(busy ? QStringLiteral("정지") : QStringLiteral("시작"));
			toggle_->setProperty("live", busy);
			repolish(toggle_);
			error_->setText(QString::fromStdString(st.error));
			error_->setVisible(st.state == State::Error && !st.error.empty());
		}
	}

	// 키 확인은 키체인 질의라서 채널마다 한 번만 하고, 설정을 바꾸면 다시 확인한다
	void forgetKeyState() { keyChecked_ = false; }

	std::function<void(const std::string &)> onEdit;
	std::function<void(const std::string &)> onRemove;
	std::function<void()> onEdited;

private:
	bool hasKey()
	{
		if (!keyChecked_) {
			const core::Outputs::Channel *c = studio_.outputs().channel(id_);
			// SRT는 키 없이 주소만으로 보낼 수 있다
			hasKey_ = studio_.outputs().hasStreamKey(id_) || (c && c->server.rfind("srt://", 0) == 0);
			keyChecked_ = true;
		}
		return hasKey_;
	}

	core::Studio &studio_;
	std::string id_;
	bool full_;
	bool keyChecked_ = false;
	bool hasKey_ = false;
	QString iconName_;
	QCheckBox *enabled_ = nullptr;
	QLabel *icon_ = nullptr;
	QLabel *name_ = nullptr;
	QLabel *state_ = nullptr;
	QLabel *detail_ = nullptr;
	QPushButton *toggle_ = nullptr;
	QToolButton *gear_ = nullptr;
	QToolButton *remove_ = nullptr;
	QLabel *error_ = nullptr;
};

// ---------------------------------------------------------------- 목록

ChannelList::ChannelList(core::Studio &studio, bool full, QWidget *parent)
	: QFrame(parent), studio_(studio), full_(full)
{
	setObjectName(full ? QStringLiteral("ChannelListFull") : QStringLiteral("ChannelList"));
	setAttribute(Qt::WA_StyledBackground);
	auto *root = new QVBoxLayout(this);
	root->setContentsMargins(0, 0, 0, 0);
	root->setSpacing(6);

	if (full) {
		auto *head = new QHBoxLayout();
		head->setSpacing(6);
		auto *add = new QPushButton(theme::icon(QStringLiteral("plus"), Qt::white), QStringLiteral("채널 추가"), this);
		add->setProperty("role", "channelAdd");
		connect(add, &QPushButton::clicked, this, &ChannelList::addChannel);
		head->addWidget(add);
		auto *settings = new QPushButton(theme::icon(QStringLiteral("gear")), QStringLiteral("송출 설정"), this);
		settings->setProperty("role", "busSelect");
		connect(settings, &QPushButton::clicked, this, &ChannelList::editStreamSettings);
		head->addWidget(settings);
		head->addStretch(1);
		encoder_ = new QLabel(this);
		encoder_->setObjectName(QStringLiteral("ChannelDetail"));
		encoder_->setMaximumWidth(220);
		head->addWidget(encoder_);
		root->addLayout(head);
	}

	auto *scroll = new QScrollArea(this);
	scroll->setObjectName(QStringLiteral("ChannelScroll"));
	scroll->setFrameShape(QFrame::NoFrame);
	scroll->setWidgetResizable(true);
	scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
	auto *body = new QWidget();
	body->setObjectName(QStringLiteral("ChannelBody"));
	rows_ = new QVBoxLayout(body);
	rows_->setContentsMargins(0, 0, 0, 0);
	rows_->setSpacing(full ? 6 : 0);
	empty_ = new QLabel(full ? QStringLiteral("송출 채널이 없습니다.\n‘채널 추가’로 YouTube, 치지직, RTMP/SRT 서버를 넣으세요.")
				 : QStringLiteral("송출 채널 없음 · ‘송출 채널’ 탭에서 추가"),
			    body);
	empty_->setObjectName(QStringLiteral("InputEmptyHint"));
	empty_->setAlignment(Qt::AlignCenter);
	rows_->addWidget(empty_, full ? 1 : 0);
	rows_->addStretch(full ? 0 : 1);
	scroll->setWidget(body);
	root->addWidget(scroll, 1);

	rebuild();
}

void ChannelList::rebuild()
{
	for (ChannelRow *row : rowWidgets_)
		delete row;
	rowWidgets_.clear();
	ids_.clear();
	int pos = 0;
	for (const core::Outputs::Channel &c : studio_.outputs().channels()) {
		auto *row = new ChannelRow(studio_, c.id, full_, rows_->parentWidget());
		row->onEdit = [this](const std::string &id) { editChannel(id); };
		row->onRemove = [this](const std::string &id) { removeChannel(id); };
		row->onEdited = [this]() { emit edited(); };
		rows_->insertWidget(pos++, row);
		rowWidgets_.push_back(row);
		ids_.push_back(c.id);
	}
	empty_->setVisible(ids_.empty());
}

void ChannelList::refresh()
{
	std::vector<std::string> ids;
	for (const core::Outputs::Channel &c : studio_.outputs().channels())
		ids.push_back(c.id);
	if (ids != ids_)
		rebuild();
	for (ChannelRow *row : rowWidgets_)
		row->refresh();
	if (encoder_) {
		const QString enc = QStringLiteral("인코더: %1").arg(QString::fromStdString(studio_.outputs().videoEncoderName()));
		encoder_->setToolTip(enc);
		encoder_->setText(encoder_->fontMetrics().elidedText(enc, Qt::ElideRight, encoder_->maximumWidth()));
	}
}

void ChannelList::addChannel()
{
	ChannelDialog dialog(studio_.outputs(), {}, window());
	if (dialog.exec() == QDialog::Accepted) {
		refresh();
		emit edited();
	}
}

void ChannelList::editChannel(const std::string &id)
{
	ChannelDialog dialog(studio_.outputs(), id, window());
	if (dialog.exec() == QDialog::Accepted) {
		for (size_t i = 0; i < ids_.size(); ++i)
			if (ids_[i] == id)
				rowWidgets_[i]->forgetKeyState();
		refresh();
		emit edited();
	}
}

void ChannelList::removeChannel(const std::string &id)
{
	const core::Outputs::Channel *c = studio_.outputs().channel(id);
	if (!c)
		return;
	if (!askConfirm(window(), QStringLiteral("송출 채널 삭제"),
			QStringLiteral("‘%1’ 채널을 삭제할까요?\n키체인에 저장된 스트림 키도 함께 지웁니다.")
				.arg(QString::fromStdString(c->name)),
			QStringLiteral("삭제")))
		return;
	studio_.outputs().removeChannel(id);
	refresh();
	emit edited();
}

void ChannelList::editStreamSettings()
{
	StreamSettingsDialog dialog(studio_.outputs(), window());
	if (dialog.exec() == QDialog::Accepted) {
		refresh();
		emit edited();
	}
}

} // namespace goyo::ui
