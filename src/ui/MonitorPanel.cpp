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
#include <QFocusEvent>
#include <QKeyEvent>
#include <QLabel>
#include <QMenu>
#include <QMimeData>
#include <QPainter>
#include <QStyle>
#include <QSlider>
#include <QToolButton>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>

namespace goyo::ui {

// 위치 막대. 슬라이드쇼에서는 vMix처럼 장마다 눈금을 그린다 (스타일시트를 쓴 QSlider는 눈금을 그리지 않음)
class PositionSlider : public QSlider {
public:
	explicit PositionSlider(QWidget *parent) : QSlider(Qt::Horizontal, parent) {}
	void setTicks(int count)
	{
		if (ticks_ != count) {
			ticks_ = count;
			update();
		}
	}

protected:
	void paintEvent(QPaintEvent *event) override
	{
		constexpr int kHandle = 8; // Theme.cpp의 손잡이 너비
		const int span = width() - kHandle;
		if (ticks_ > 1 && span / (ticks_ - 1) >= 3) {
			QPainter p(this);
			p.setPen(QColor(0x8a8a8a));
			for (int i = 0; i < ticks_; ++i) {
				const int x = kHandle / 2 + span * i / (ticks_ - 1);
				p.drawLine(x, height() / 2 + 5, x, height() / 2 + 8);
			}
		}
		QSlider::paintEvent(event);
	}

private:
	int ticks_ = 0;
};

namespace {

// OBS Studio의 TranslateQtKeyboardEventModifiers 와 같음 (Mac: Qt Control = Command, Meta = Control)
core::Input::InteractMods interactMods(const QInputEvent *e, Qt::MouseButtons buttons = {})
{
	core::Input::InteractMods m;
	const Qt::KeyboardModifiers k = e->modifiers();
	m.shift = k.testFlag(Qt::ShiftModifier);
	m.alt = k.testFlag(Qt::AltModifier);
#ifdef __APPLE__
	m.command = k.testFlag(Qt::ControlModifier);
	m.control = k.testFlag(Qt::MetaModifier);
#else
	m.control = k.testFlag(Qt::ControlModifier);
#endif
	m.keypad = k.testFlag(Qt::KeypadModifier);
	m.left = buttons.testFlag(Qt::LeftButton);
	m.middle = buttons.testFlag(Qt::MiddleButton);
	m.right = buttons.testFlag(Qt::RightButton);
	return m;
}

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
	header->setFixedHeight(24);
	auto *hl = new QHBoxLayout(header);
	hl->setContentsMargins(0, 0, 4, 0);
	hl->setSpacing(6);
	number_ = new QLabel(header); // vMix: 머리줄 왼쪽 어두운 칸에 입력 번호
	number_->setObjectName(QStringLiteral("MonitorNumber"));
	number_->setAlignment(Qt::AlignCenter);
	number_->setMinimumWidth(26);
	number_->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Expanding);
	hl->addWidget(number_);
	title_ = new QLabel(header);
	title_->setObjectName(QStringLiteral("MonitorTitle"));
	hl->addWidget(title_, 1);
	alert_ = new QLabel(header);
	alert_->setObjectName(QStringLiteral("OutputAlert"));
	alert_->hide();
	hl->addWidget(alert_);
	auto *label = new QLabel(isPreview ? QStringLiteral("PREVIEW") : QStringLiteral("OUTPUT"), header);
	label->setObjectName(QStringLiteral("MonitorLabel"));
	hl->addWidget(label);
	if (isPreview) {
		auto *safe = iconButton(QStringLiteral("safe-area"), QStringLiteral("Safe Areas"), header, 15);
		safe->setCheckable(true);
		hl->addWidget(safe);
		connect(safe, &QToolButton::toggled, this,
			[this](bool on) { display_->monitor().setSafeAreasVisible(on); });
	}
	auto *external = iconButton(QStringLiteral("monitor"),
				    isPreview ? QStringLiteral("Show Preview on an external display")
					      : QStringLiteral("Show Output on an external display"),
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
	// 웹 브라우저 입력이면 이 화면에서 바로 클릭·스크롤·입력 (D-051)
	display_->setMouseTracking(true);
	display_->setFocusPolicy(Qt::NoFocus);
	display_->installEventFilter(this);

	// ---- 하단 바 (vMix 비디오 컨트롤) ----
	auto *footer = new QWidget(this);
	footer->setObjectName(QStringLiteral("MonitorFooter"));
	footer->setAttribute(Qt::WA_StyledBackground);
	footer->setFixedHeight(28);
	auto *fl = new QHBoxLayout(footer);
	fl->setContentsMargins(6, 0, 6, 0);
	fl->setSpacing(6);

	// vMix 순서: 위치 막대 · 처음부터 · 이전 · 다음 · 재생. 이전·다음은 슬라이드쇼에서만 보인다
	position_ = new PositionSlider(footer);
	position_->setObjectName(QStringLiteral("Position"));
	position_->setRange(0, 1000);
	position_->setFocusPolicy(Qt::NoFocus);
	fl->addWidget(position_, 1);
	connect(position_, &QSlider::sliderReleased, this, &MonitorPanel::seekToSlider);
	connect(position_, &QSlider::actionTriggered, this, [this](int action) {
		// 트랙을 누른 경우 (끌기는 놓을 때 이동)
		if (action != QAbstractSlider::SliderMove)
			QMetaObject::invokeMethod(this, &MonitorPanel::seekToSlider, Qt::QueuedConnection);
	});

	timecode_ = new QLabel(footer);
	timecode_->setObjectName(QStringLiteral("Timecode"));
	fl->addWidget(timecode_);

	restart_ = iconButton(QStringLiteral("restart"), QStringLiteral("Restart"), footer, 14);
	fl->addWidget(restart_);
	connect(restart_, &QToolButton::clicked, this, [this]() {
		if (input_ && input_->isSlideshow()) {
			input_->goToSlide(0);
		} else if (input_ && input_->isMedia()) {
			input_->setPaused(false);
			input_->restart();
		}
		updateTransport();
	});
	previous_ = iconButton(QStringLiteral("previous"), QStringLiteral("Previous"), footer, 14);
	fl->addWidget(previous_);
	connect(previous_, &QToolButton::clicked, this, [this]() {
		if (input_)
			input_->stepItem(-1);
		updateTransport();
	});
	next_ = iconButton(QStringLiteral("next"), QStringLiteral("Next slide (Space or Enter)"), footer, 14);
	fl->addWidget(next_);
	connect(next_, &QToolButton::clicked, this, [this]() {
		if (input_)
			input_->stepItem(1);
		updateTransport();
	});
	playPause_ = iconButton(QStringLiteral("pause"), QString(), footer, 14);
	fl->addWidget(playPause_);
	connect(playPause_, &QToolButton::clicked, this, [this]() {
		if (input_ && input_->isSlideshow())
			input_->setSlideAuto(!input_->isSlideAuto());
		else if (input_ && input_->canPause())
			input_->setPaused(!input_->isPaused());
		updateTransport();
	});

	levels_ = new LevelMeter(footer);
	levels_->setFixedWidth(80);
	levels_->setToolTip(QStringLiteral("L / R Level"));
	fl->addWidget(levels_);

	mute_ = iconButton(QStringLiteral("speaker"), QStringLiteral("Audio Off"), footer, 15);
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
	volume_->setToolTip(QStringLiteral("Input Volume"));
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
	if (input_ && input_->isInteractive() && display_->hasFocus())
		input_->sendFocus(false);
	input_ = input;
	setKeyboard(input_ && input_->isKeyboardEnabled());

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
	number_->setVisible(input_);
	if (!input_) {
		title_->clear();
		return;
	}
	// vMix처럼 [번호] 이름. PREVIEW/OUTPUT 글자는 오른쪽에 작게
	number_->setText(QString::number(input_->number()));
	title_->setText(QString::fromStdString(input_->name()).toHtmlEscaped() +
			(input_->isInteractive() && input_->isKeyboardEnabled()
				 ? QStringLiteral("&nbsp;&nbsp;<span style='color:#ffd54a'>⌨ Keyboard Enabled</span>")
				 : QString()));
}

void MonitorPanel::seekToSlider()
{
	if (!input_)
		return;
	if (input_->isSlideshow())
		input_->goToSlide(position_->value());
	else if (input_->isMedia() && input_->mediaDurationMs() > 0)
		input_->seekMs(input_->mediaDurationMs() * position_->value() / 1000);
}

void MonitorPanel::updateTransport()
{
	const bool slides = input_ && input_->isSlideshow();
	const bool media = input_ && input_->isMedia();
	const bool running = slides ? input_->isSlideAuto() : !(input_ && input_->canPause() && input_->isPaused());
	previous_->setVisible(input_ && input_->hasItems());
	next_->setVisible(input_ && input_->hasItems());
	const bool live = input_ && input_->isLive();
	playPause_->setEnabled(media || slides || live);
	restart_->setEnabled(media || slides);
	position_->setEnabled(media || slides);
	// 33ms마다 불리므로 아이콘·도움말은 바뀔 때만
	const int look = int(live) * 4 + int(slides) * 2 + int(running);
	if (look != transportLook_) {
		transportLook_ = look;
		playPause_->setIcon(theme::icon(running ? QStringLiteral("pause") : QStringLiteral("play"), Qt::white));
		playPause_->setToolTip(live      ? QStringLiteral("Pause / Resume the picture (audio and MultiCorder continue)")
				       : !slides ? QStringLiteral("Play / Pause")
				       : running ? QStringLiteral("Stop Auto Advance")
						 : QStringLiteral("Start Auto Advance (interval in Input Settings)"));
		position_->setToolTip(slides ? QStringLiteral("Slide position (click or drag)")
					     : QStringLiteral("Position (click or drag)"));
		timecode_->setProperty("slides", slides);
		timecode_->style()->unpolish(timecode_);
		timecode_->style()->polish(timecode_);
	}

	if (slides) {
		const int count = input_->slideCount(), index = input_->slideIndex();
		if (!position_->isSliderDown()) {
			const QSignalBlocker block(position_);
			position_->setRange(0, std::max(0, count - 1));
			position_->setPageStep(1);
			position_->setTicks(count);
			position_->setValue(index);
		}
		timecode_->setText(count > 0 ? QStringLiteral("%1 / %2").arg(index + 1).arg(count)
					     : QStringLiteral("No slides"));
		return;
	}
	const int64_t now = media ? input_->mediaTimeMs() : 0;
	const int64_t total = media ? input_->mediaDurationMs() : 0;
	if (!position_->isSliderDown()) {
		const QSignalBlocker block(position_);
		position_->setRange(0, 1000);
		position_->setPageStep(10);
		position_->setTicks(0);
		position_->setValue(total > 0 ? int(std::clamp<int64_t>(now * 1000 / total, 0, 1000)) : 0);
	}
	timecode_->setText(QStringLiteral("%1 / %2").arg(formatTimecode(now), formatTimecode(total)));
}

void MonitorPanel::tick()
{
	float l, r;
	meter_.takePeaks(l, r);
	levels_->setLevels(l, r);
	if (input_ && (input_->canPause() || input_->isSlideshow()))
		updateTransport();
}

void MonitorPanel::setAlert(const QString &text)
{
	if (alert_->text() != text)
		alert_->setText(text);
	alert_->setVisible(!text.isEmpty());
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

bool MonitorPanel::eventFilter(QObject *watched, QEvent *event)
{
	if (watched == display_ && input_ && input_->isInteractive() && handleInteraction(event))
		return true;
	if (watched == display_ && event->type() == QEvent::MouseButtonPress &&
	    static_cast<QMouseEvent *>(event)->button() == Qt::LeftButton)
		emit clicked();
	return QFrame::eventFilter(watched, event);
}

bool MonitorPanel::handleInteraction(QEvent *event)
{
	core::Input *in = input_;
	auto canvasPos = [this](const QPointF &p, double &x, double &y) {
		return core::VideoMonitor::mapToCanvas(p.x(), p.y(), uint32_t(display_->width()),
						       uint32_t(display_->height()), x, y);
	};

	switch (event->type()) {
	case QEvent::MouseButtonPress:
	case QEvent::MouseButtonRelease:
	case QEvent::MouseButtonDblClick: {
		auto *me = static_cast<QMouseEvent *>(event);
		// vMix처럼 오른쪽 단추는 메뉴 (키보드 사용, 새로 고침, 속성)
		if (me->button() == Qt::RightButton) {
			if (event->type() == QEvent::MouseButtonPress)
				showBrowserMenu(me->globalPosition().toPoint());
			return true;
		}
		const bool up = event->type() == QEvent::MouseButtonRelease;
		if (!up && in->isKeyboardEnabled())
			display_->setFocus(Qt::MouseFocusReason);
		double x = 0, y = 0;
		if (!canvasPos(me->position(), x, y) && !up)
			return true;
		const auto button = me->button() == Qt::MiddleButton ? core::Input::MouseButton::Middle
								      : core::Input::MouseButton::Left;
		in->sendMouseClick(x, y, button, up, event->type() == QEvent::MouseButtonDblClick ? 2 : 1,
				   interactMods(me, me->buttons()));
		return true;
	}
	case QEvent::MouseMove: {
		auto *me = static_cast<QMouseEvent *>(event);
		double x = 0, y = 0;
		const bool inside = canvasPos(me->position(), x, y);
		in->sendMouseMove(x, y, !inside, interactMods(me, me->buttons()));
		return true;
	}
	case QEvent::Leave:
		in->sendMouseMove(0, 0, true, {});
		return false;
	case QEvent::Wheel: {
		auto *we = static_cast<QWheelEvent *>(event);
		int dx = 0, dy = 0;
		const QPoint angle = we->angleDelta();
		const QPoint pixel = we->pixelDelta();
		if (!pixel.isNull()) {
			dx = angle.x() ? pixel.x() : 0;
			dy = angle.x() ? 0 : pixel.y();
		} else {
			dx = angle.x();
			dy = angle.x() ? 0 : angle.y();
		}
		double x = 0, y = 0;
		if (canvasPos(we->position(), x, y))
			in->sendMouseWheel(x, y, dx, dy, interactMods(we));
		return true;
	}
	case QEvent::FocusIn:
	case QEvent::FocusOut:
		in->sendFocus(event->type() == QEvent::FocusIn);
		return false;
	case QEvent::ShortcutOverride:
		// 키보드 사용 중에는 프로그램 단축키(전환·매크로 등)보다 웹페이지가 먼저 받는다
		if (in->isKeyboardEnabled()) {
			event->accept();
			return true;
		}
		return false;
	case QEvent::KeyPress:
	case QEvent::KeyRelease: {
		if (!in->isKeyboardEnabled())
			return false;
		auto *ke = static_cast<QKeyEvent *>(event);
		in->sendKey(ke->text().toStdString(), event->type() == QEvent::KeyRelease, interactMods(ke),
			    ke->nativeModifiers(), ke->nativeScanCode(), ke->nativeVirtualKey());
		return true;
	}
	default:
		return false;
	}
}

void MonitorPanel::showBrowserMenu(const QPoint &globalPos)
{
	core::Input *in = input_;
	QMenu menu(this);
	QAction *kb = menu.addAction(QStringLiteral("Keyboard Enabled"));
	kb->setCheckable(true);
	kb->setChecked(in->isKeyboardEnabled());
	kb->setToolTip(QStringLiteral("Sends keys to the web page instead of the shortcuts of this program"));
	connect(kb, &QAction::toggled, this, [this, in](bool on) {
		if (input_ != in)
			return;
		in->setKeyboardEnabled(on);
		setKeyboard(on);
	});
	menu.addAction(QStringLiteral("Reload"), this, [in]() { in->reloadPage(); });
	menu.addSeparator();
	menu.addAction(QStringLiteral("Properties (change URL)"), this, [this, in]() { emit changeRequested(in); });
	menu.exec(globalPos);
}

void MonitorPanel::setKeyboard(bool on)
{
	display_->setFocusPolicy(on ? Qt::ClickFocus : Qt::NoFocus);
	if (on)
		display_->setFocus(Qt::OtherFocusReason);
	else if (display_->hasFocus())
		display_->clearFocus();
	updateTitle();
}

} // namespace goyo::ui
