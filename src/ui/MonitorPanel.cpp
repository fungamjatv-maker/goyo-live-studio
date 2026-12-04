// SPDX-License-Identifier: GPL-2.0-or-later
#include "ui/MonitorPanel.h"

#include "core/Studio.h"

#include "core/Input.h"
#include "ui/DisplayWidget.h"
#include "ui/InputPanel.h"
#include "ui/InputTile.h"
#include "ui/LevelMeter.h"
#include "ui/Theme.h"

#include <QHBoxLayout>
#include <QDragEnterEvent>
#include <QLabel>
#include <QMimeData>
#include <QStyle>
#include <QSlider>
#include <QToolButton>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>

namespace goyo::ui {

namespace {

constexpr int kFps = 30; // 타임코드 프레임 표시 기준 (출력 30p)

QString formatTimecode(int64_t ms)
{
	if (ms < 0)
		ms = 0;
	const int64_t totalFrames = ms * kFps / 1000;
	const int64_t frames = totalFrames % kFps;
	const int64_t seconds = (totalFrames / kFps) % 60;
	const int64_t minutes = (totalFrames / kFps / 60) % 60;
	const int64_t hours = totalFrames / kFps / 3600;
	return QStringLiteral("%1:%2:%3;%4")
		.arg(hours, 2, 10, QLatin1Char('0'))
		.arg(minutes, 2, 10, QLatin1Char('0'))
		.arg(seconds, 2, 10, QLatin1Char('0'))
		.arg(frames, 2, 10, QLatin1Char('0'));
}

QToolButton *iconButton(const QString &iconName, const QString &tip, QWidget *parent, int size = 20)
{
	auto *b = new QToolButton(parent);
	b->setProperty("role", "icon");
	b->setIcon(theme::icon(iconName, Qt::white));
	b->setIconSize(QSize(size, size));
	b->setToolTip(tip);
	b->setAutoRaise(true);
	b->setCursor(Qt::PointingHandCursor);
	return b;
}

// 볼륨 슬라이더(0~100) ↔ 배율. OBS의 cubic 페이더와 같은 곡선
float sliderToMul(int v)
{
	const float x = float(v) / 100.0f;
	return x * x * x;
}

int mulToSlider(float mul)
{
	return int(std::lround(std::cbrt(std::max(0.0f, mul)) * 100.0f));
}

} // namespace

MonitorPanel::MonitorPanel(core::Studio &studio, Kind kind, QWidget *parent)
	: QFrame(parent),
	  studio_(studio),
	  kind_(kind)
{
	const bool isPreview = kind == Kind::Preview;
	const char *kindName = isPreview ? "preview" : "program";
	setObjectName(QStringLiteral("Monitor"));
	setAcceptDrops(true); // 입력 타일·파일을 끌어다 놓아 프리뷰/프로그램으로 보내기
	setProperty("kind", kindName);

	auto *layout = new QVBoxLayout(this);
	layout->setContentsMargins(1, 1, 1, 1);
	layout->setSpacing(0);

	// ---- 제목 줄 (vMix: 프리뷰 주황 / 출력 초록, 얇게) ----
	auto *header = new QWidget(this);
	header->setObjectName(QStringLiteral("MonitorHeader"));
	header->setProperty("kind", kindName);
	header->setAttribute(Qt::WA_StyledBackground);
	header->setFixedHeight(22);
	auto *hl = new QHBoxLayout(header);
	hl->setContentsMargins(8, 0, 4, 0);
	hl->setSpacing(6);
	title_ = new QLabel(header);
	title_->setObjectName(QStringLiteral("MonitorTitle"));
	hl->addWidget(title_, 1);
	if (isPreview) {
		auto *safe = iconButton(QStringLiteral("safe-area"), QStringLiteral("세이프 영역 표시"), header, 15);
		safe->setCheckable(true);
		hl->addWidget(safe);
		connect(safe, &QToolButton::toggled, this,
			[this](bool on) { display_->monitor().setSafeAreasVisible(on); });
	}
	auto *external = iconButton(QStringLiteral("monitor"),
				    isPreview ? QStringLiteral("프리뷰 화면을 외부 모니터로 출력")
					      : QStringLiteral("프로그램 화면을 외부 모니터로 출력"),
				    header, 15);
	connect(external, &QToolButton::clicked, this,
		[this, external]() { emit projectorRequested(external->mapToGlobal(QPoint(0, external->height()))); });
	hl->addWidget(external);
	layout->addWidget(header);

	// ---- 실시간 화면 ----
	display_ = new DisplayWidget(isPreview ? core::VideoMonitor::Mode::Source
					       : core::VideoMonitor::Mode::ProgramOutput,
				     this);
	layout->addWidget(display_, 1);

	// ---- 하단 바 (vMix 비디오 컨트롤) ----
	auto *footer = new QWidget(this);
	footer->setObjectName(QStringLiteral("MonitorFooter"));
	footer->setAttribute(Qt::WA_StyledBackground);
	footer->setFixedHeight(28);
	auto *fl = new QHBoxLayout(footer);
	fl->setContentsMargins(6, 0, 6, 0);
	fl->setSpacing(6);

	playPause_ = iconButton(QStringLiteral("pause"), QStringLiteral("일시정지 / 재생"), footer, 14);
	fl->addWidget(playPause_);
	connect(playPause_, &QToolButton::clicked, this, [this]() {
		if (input_ && input_->isMedia()) {
			input_->setPaused(!input_->isPaused());
			updateTransport();
		}
	});
	restart_ = iconButton(QStringLiteral("restart"), QStringLiteral("처음부터"), footer, 14);
	fl->addWidget(restart_);
	connect(restart_, &QToolButton::clicked, this, [this]() {
		if (input_ && input_->isMedia()) {
			input_->setPaused(false);
			input_->restart();
			updateTransport();
		}
	});

	position_ = new QSlider(Qt::Horizontal, footer);
	position_->setObjectName(QStringLiteral("Position"));
	position_->setRange(0, 1000);
	position_->setFocusPolicy(Qt::NoFocus);
	position_->setToolTip(QStringLiteral("재생 위치 (누르거나 끌어서 이동)"));
	fl->addWidget(position_, 1);
	connect(position_, &QSlider::sliderReleased, this, [this]() {
		if (input_ && input_->isMedia() && input_->mediaDurationMs() > 0)
			input_->seekMs(input_->mediaDurationMs() * position_->value() / 1000);
	});
	connect(position_, &QSlider::actionTriggered, this, [this](int action) {
		// 트랙을 누른 경우 (끌기는 놓을 때 이동)
		if (action != QAbstractSlider::SliderMove && input_ && input_->isMedia() && input_->mediaDurationMs() > 0)
			QMetaObject::invokeMethod(this, [this]() {
				if (input_ && input_->isMedia())
					input_->seekMs(input_->mediaDurationMs() * position_->value() / 1000);
			}, Qt::QueuedConnection);
	});

	timecode_ = new QLabel(footer);
	timecode_->setObjectName(QStringLiteral("Timecode"));
	fl->addWidget(timecode_);

	levels_ = new LevelMeter(footer);
	levels_->setFixedWidth(80);
	levels_->setToolTip(QStringLiteral("L / R 레벨"));
	fl->addWidget(levels_);

	mute_ = iconButton(QStringLiteral("speaker"), QStringLiteral("음소거"), footer, 15);
	mute_->setCheckable(true);
	fl->addWidget(mute_);
	connect(mute_, &QToolButton::toggled, this, [this](bool muted) {
		mute_->setIcon(theme::icon(muted ? QStringLiteral("speaker-mute") : QStringLiteral("speaker"),
					   Qt::white));
		if (input_)
			studio_.setInputMuted(input_, muted);
	});

	volume_ = new QSlider(Qt::Horizontal, footer);
	volume_->setObjectName(QStringLiteral("Volume"));
	volume_->setRange(0, 100);
	volume_->setFixedWidth(70);
	volume_->setToolTip(QStringLiteral("입력 볼륨"));
	fl->addWidget(volume_);
	connect(volume_, &QSlider::valueChanged, this, [this](int v) {
		if (input_)
			studio_.setInputVolume(input_, sliderToMul(v));
	});

	layout->addWidget(footer);

	setInput(nullptr);
}

void MonitorPanel::setDropActive(bool on)
{
	if (property("dropActive").toBool() == on)
		return;
	setProperty("dropActive", on);
	style()->unpolish(this);
	style()->polish(this);
}

void MonitorPanel::dragEnterEvent(QDragEnterEvent *event)
{
	const QMimeData *mime = event->mimeData();
	if (mime->hasFormat(QString::fromLatin1(kInputMimeType)) || !InputPanel::droppableFiles(mime).isEmpty()) {
		event->acceptProposedAction();
		setDropActive(true);
	} else {
		event->ignore();
	}
}

void MonitorPanel::dragLeaveEvent(QDragLeaveEvent *)
{
	setDropActive(false);
}

void MonitorPanel::dropEvent(QDropEvent *event)
{
	setDropActive(false);
	const QMimeData *mime = event->mimeData();
	if (mime->hasFormat(QString::fromLatin1(kInputMimeType))) {
		const int number = mime->data(QString::fromLatin1(kInputMimeType)).toInt();
		event->acceptProposedAction();
		emit inputDropped(number);
		return;
	}
	const QStringList files = InputPanel::droppableFiles(mime);
	if (files.isEmpty())
		return;
	event->acceptProposedAction();
	QMetaObject::invokeMethod(this, [this, files]() { emit filesDropped(files); }, Qt::QueuedConnection);
}

void MonitorPanel::setInput(core::Input *input)
{
	if (input == input_ && input)
		return;
	input_ = input;

	if (kind_ == Kind::Preview)
		display_->monitor().setInput(input);
	meter_.attach(input);
	levels_->reset();

	refreshAudio();

	updateTitle();
	updateTransport();
}

void MonitorPanel::updateTitle()
{
	const QString label = kind_ == Kind::Preview ? QStringLiteral("PREVIEW") : QStringLiteral("OUTPUT");
	if (!input_) {
		title_->setText(label);
		return;
	}
	// vMix처럼 "번호  이름", 앞에 작은 PREVIEW/OUTPUT
	title_->setText(QStringLiteral("<span style='font-weight:800'>%1</span>&nbsp;&nbsp;&nbsp;%2&nbsp;&nbsp;%3")
				.arg(label)
				.arg(input_->number())
				.arg(QString::fromStdString(input_->name()).toHtmlEscaped()));
}

void MonitorPanel::updateTransport()
{
	const bool media = input_ && input_->isMedia();
	playPause_->setEnabled(media);
	restart_->setEnabled(media);
	position_->setEnabled(media);
	const bool paused = media && input_->isPaused();
	playPause_->setIcon(theme::icon(paused ? QStringLiteral("play") : QStringLiteral("pause"), Qt::white));

	const int64_t now = media ? input_->mediaTimeMs() : 0;
	const int64_t total = media ? input_->mediaDurationMs() : 0;
	if (!position_->isSliderDown()) {
		const QSignalBlocker block(position_);
		position_->setValue(total > 0 ? int(std::clamp<int64_t>(now * 1000 / total, 0, 1000)) : 0);
	}
	timecode_->setText(QStringLiteral("%1 / %2").arg(formatTimecode(now), formatTimecode(total)));
}

void MonitorPanel::tick()
{
	float l, r;
	meter_.takePeaks(l, r);
	levels_->setLevels(l, r);
	if (input_ && input_->isMedia())
		updateTransport();
}

void MonitorPanel::refreshAudio()
{
	const bool hasAudio = input_ && input_->hasAudio();
	volume_->blockSignals(true);
	volume_->setValue(input_ ? mulToSlider(input_->volume()) : 100);
	volume_->blockSignals(false);
	volume_->setEnabled(hasAudio);
	mute_->blockSignals(true);
	mute_->setChecked(input_ && input_->isMuted());
	mute_->setIcon(theme::icon(mute_->isChecked() ? QStringLiteral("speaker-mute") : QStringLiteral("speaker"),
				   Qt::white));
	mute_->blockSignals(false);
	mute_->setEnabled(hasAudio);
}

} // namespace goyo::ui
