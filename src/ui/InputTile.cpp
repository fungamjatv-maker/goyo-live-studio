// SPDX-License-Identifier: GPL-2.0-or-later
#include "ui/InputTile.h"

#include "core/Input.h"
#include "core/Studio.h"
#include "ui/DisplayWidget.h"
#include "ui/LevelMeter.h"
#include "ui/Theme.h"

#include <QApplication>
#include <QContextMenuEvent>
#include <QDrag>
#include <QHBoxLayout>
#include <QLabel>
#include <QMenu>
#include <QMimeData>
#include <QMouseEvent>
#include <QPainter>
#include <QPushButton>
#include <QSignalBlocker>
#include <QStyle>
#include <QToolButton>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>

namespace goyo::ui {

namespace {

void repolish(QWidget *w)
{
	w->style()->unpolish(w);
	w->style()->polish(w);
}

void setProp(QWidget *w, const char *name, const QVariant &value)
{
	if (w->property(name) == value)
		return;
	w->setProperty(name, value);
	repolish(w);
}

QPushButton *tileButton(const QString &text, const char *role, const QString &tip, QWidget *parent)
{
	auto *b = new QPushButton(text, parent);
	b->setProperty("role", role);
	b->setToolTip(tip);
	b->setFocusPolicy(Qt::NoFocus);
	return b;
}

} // namespace

// ---------------------------------------------------------------- 미디어 위치 막대

class MediaBar : public QWidget {
public:
	explicit MediaBar(core::Input *input, QWidget *parent) : QWidget(parent), input_(input)
	{
		setFixedHeight(6);
		setCursor(Qt::PointingHandCursor);
		setToolTip(QStringLiteral("Click to seek"));
	}

	void update(int64_t time, int64_t duration)
	{
		const double r = duration > 0 ? std::clamp(double(time) / double(duration), 0.0, 1.0) : 0.0;
		if (std::abs(r - ratio_) > 0.0005) {
			ratio_ = r;
			QWidget::update();
		}
	}

protected:
	void paintEvent(QPaintEvent *) override
	{
		QPainter p(this);
		p.fillRect(rect(), QColor(0x2a2d38));
		p.fillRect(QRectF(0, 0, width() * ratio_, height()), QColor(0x3d8bfd));
	}

	void mousePressEvent(QMouseEvent *e) override
	{
		const int64_t duration = input_->mediaDurationMs();
		if (duration > 0 && width() > 0)
			input_->seekMs(int64_t(double(duration) * std::clamp(e->position().x() / width(), 0.0, 1.0)));
	}

private:
	core::Input *input_;
	double ratio_ = 0.0;
};

// ---------------------------------------------------------------- 종류 아이콘

QString kindIconName(int kind)
{
	switch (core::Input::Kind(kind)) {
	case core::Input::Kind::Virtual:
		return QStringLiteral("monitor");
	case core::Input::Kind::Camera:
		return QStringLiteral("camera");
	case core::Input::Kind::Screen:
		return QStringLiteral("monitor");
	case core::Input::Kind::Media:
		return QStringLiteral("film");
	case core::Input::Kind::Image:
		return QStringLiteral("image");
	case core::Input::Kind::Title:
	case core::Input::Kind::Template:
		return QStringLiteral("text");
	case core::Input::Kind::Srt:
		return QStringLiteral("phone");
	case core::Input::Kind::Color:
		return QStringLiteral("palette");
	case core::Input::Kind::Audio:
		return QStringLiteral("mic");
	case core::Input::Kind::SyncTest:
		return QStringLiteral("colorbars");
	case core::Input::Kind::Browser:
		return QStringLiteral("globe");
	case core::Input::Kind::PowerPoint:
		return QStringLiteral("slides");
	case core::Input::Kind::Photos:
		return QStringLiteral("photos");
	}
	return QStringLiteral("monitor");
}

// ---------------------------------------------------------------- 분류 색

QColor colorTagColor(core::Input::ColorTag tag)
{
	using T = core::Input::ColorTag;
	switch (tag) {
	case T::Red:
		return QColor(0xd9, 0x3a, 0x3a);
	case T::Green:
		return QColor(0x2e, 0xa0, 0x3c);
	case T::Orange:
		return QColor(0xf0, 0x8a, 0x10);
	case T::Purple:
		return QColor(0x9b, 0x59, 0xd6);
	case T::Aqua:
		return QColor(0x1f, 0xb8, 0xc0);
	case T::Blue:
		return QColor(0x2f, 0x6f, 0xd6);
	case T::None:
		break;
	}
	return QColor(0x8a, 0x8f, 0x9c);
}

QString colorTagLabel(core::Input::ColorTag tag)
{
	using T = core::Input::ColorTag;
	switch (tag) {
	case T::Red:
		return QStringLiteral("Red");
	case T::Green:
		return QStringLiteral("Green");
	case T::Orange:
		return QStringLiteral("Orange");
	case T::Purple:
		return QStringLiteral("Purple");
	case T::Aqua:
		return QStringLiteral("Light Blue");
	case T::Blue:
		return QStringLiteral("Blue");
	case T::None:
		break;
	}
	return QStringLiteral("None");
}

QString categoryName(const core::Studio &studio, core::Input::ColorTag tag)
{
	const std::string &label = studio.categoryLabel(tag);
	return label.empty() ? colorTagLabel(tag) : QString::fromStdString(label);
}

// ---------------------------------------------------------------- 타일

InputTile::InputTile(core::Studio &studio, core::Input *input, QWidget *parent)
	: QFrame(parent),
	  studio_(studio),
	  input_(input)
{
	setObjectName(QStringLiteral("InputTile"));
	setAttribute(Qt::WA_StyledBackground);

	auto *root = new QVBoxLayout(this);
	root->setContentsMargins(1, 1, 1, 1);
	root->setSpacing(0);

	// ---- 헤더: [번호] 이름 ............ X ----
	header_ = new QWidget(this);
	header_->setObjectName(QStringLiteral("TileHeader"));
	header_->setAttribute(Qt::WA_StyledBackground);
	header_->setFixedHeight(20);
	auto *hl = new QHBoxLayout(header_);
	hl->setContentsMargins(0, 0, 4, 0);
	hl->setSpacing(4);
	number_ = new QLabel(header_);
	number_->setObjectName(QStringLiteral("TileNumber"));
	number_->setAlignment(Qt::AlignCenter);
	number_->setMinimumWidth(24);
	number_->setAttribute(Qt::WA_TransparentForMouseEvents);
	hl->addWidget(number_);
	title_ = new QLabel(header_);
	title_->setObjectName(QStringLiteral("TileTitle"));
	title_->setCursor(Qt::PointingHandCursor);
	title_->setToolTip(QStringLiteral("Click the name for Input Settings"));
	title_->setMinimumWidth(10);
	title_->installEventFilter(this);
	hl->addWidget(title_, 1);
	header_->installEventFilter(this);
	root->addWidget(header_);

	// ---- 썸네일 + 세로 오디오 미터 ----
	auto *body = new QWidget(this);
	auto *bl = new QHBoxLayout(body);
	bl->setContentsMargins(0, 0, 0, 0);
	bl->setSpacing(0);
	display_ = new DisplayWidget(core::VideoMonitor::Mode::Source, body);
	display_->setMinimumSize(80, 40);
	display_->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
	display_->monitor().setInput(input);
	display_->installEventFilter(this);
	display_->setToolTip(QStringLiteral("Click to Preview. Drag to reorder, to send to Preview or Output, or to a colour tab"));
	bl->addWidget(display_, 1);
	level_ = new LevelMeter(Qt::Vertical, body);
	bl->addWidget(level_);
	root->addWidget(body, 1);

	// ---- 미디어 위치 ----
	mediaBar_ = new MediaBar(input, this);
	root->addWidget(mediaBar_);
	mediaBar_->setVisible(input->isMedia());

	// ---- 1줄 (vMix): 닫기 | Quick Play | Cut | Loop | ▸ ----
	auto *row1 = new QWidget(this);
	row1->setObjectName(QStringLiteral("TileRow"));
	row1->setAttribute(Qt::WA_StyledBackground);
	auto *r1 = new QHBoxLayout(row1);
	r1->setContentsMargins(2, 2, 2, 1);
	r1->setSpacing(2);
	auto *close = tileButton(QStringLiteral("Close"), "tileAction", QStringLiteral("Close Input"), row1);
	go_ = tileButton(QStringLiteral("Quick Play"), "tileAction",
			 QStringLiteral("Send this input to Output with the selected transition (Preview is unchanged)"), row1);
	cut_ = tileButton(QStringLiteral("Cut"), "tileAction", QStringLiteral("Cut this input directly to Output"), row1);
	// vMix: 실시간 입력은 Loop 자리에 일시정지 단추 (Live Pause, D-062)
	loop_ = input->isLive()
			? tileButton(QStringLiteral("❚❚"), "tileAction",
				     QStringLiteral("Pause / Resume the picture (audio and MultiCorder continue)"), row1)
			: tileButton(QStringLiteral("Loop"), "tileAction", QStringLiteral("Loop On / Off"), row1);
	loop_->setCheckable(true);
	auto *more = new QToolButton(row1);
	more->setObjectName(QStringLiteral("TileMore"));
	more->setText(QStringLiteral("▸"));
	more->setToolTip(QStringLiteral("More: Overlays 5-8, rename, category ..."));
	more->setFocusPolicy(Qt::NoFocus);
	r1->addWidget(close, 3);
	r1->addWidget(go_, 5);
	r1->addWidget(cut_, 3);
	r1->addWidget(loop_, 3);
	if (input->isSlideshow()) {
		slidePrev_ = tileButton(QStringLiteral("◀"), "tileAction", QStringLiteral("Previous Picture"), row1);
		slideNext_ = tileButton(QStringLiteral("▶"), "tileAction", QStringLiteral("Next slide (Space or Enter)"), row1);
		slidePos_ = new QLabel(header_);
		slidePos_->setObjectName(QStringLiteral("TileSlidePos"));
		r1->addWidget(slidePrev_, 2);
		r1->addWidget(slideNext_, 2);
		// 장 번호는 이름 줄 오른쪽
		hl->addWidget(slidePos_);
		connect(slidePrev_, &QPushButton::clicked, this, [this]() { input_->previousSlide(); });
		connect(slideNext_, &QPushButton::clicked, this, [this]() { input_->nextSlide(); });
	}
	r1->addWidget(more);
	root->addWidget(row1);

	// ---- 2줄 (vMix): 1 2 3 4 | Audio | 설정 ----
	auto *row2 = new QWidget(this);
	row2->setObjectName(QStringLiteral("TileFooter"));
	row2->setAttribute(Qt::WA_StyledBackground);
	auto *r2 = new QHBoxLayout(row2);
	r2->setContentsMargins(2, 1, 2, 2);
	r2->setSpacing(2);
	for (int i = 0; i < 4; ++i) {
		auto *b = tileButton(QString::number(i + 1), "overlay",
				     QStringLiteral("Overlay %1 On / Off").arg(i + 1), row2);
		r2->addWidget(b, 1);
		overlays_[i] = b;
		connect(b, &QPushButton::clicked, this, [this, i]() { studio_.overlays().toggle(i, input_); });
	}
	audio_ = tileButton(QStringLiteral("Audio"), "tileAudio", QStringLiteral("Audio On / Off"), row2);
	audio_->setCheckable(true);
	r2->addWidget(audio_, 4);
	gear_ = new QToolButton(row2);
	gear_->setObjectName(QStringLiteral("TileGear"));
	gear_->setIcon(theme::icon(QStringLiteral("gear"), QColor(0xffffff)));
	gear_->setIconSize(QSize(11, 11));
	gear_->setFocusPolicy(Qt::NoFocus);
	r2->addWidget(gear_);
	root->addWidget(row2);
	connect(more, &QToolButton::clicked, this,
		[this, more]() { showMenu(more->mapToGlobal(QPoint(0, more->height()))); });

	// ---- 동작 ----
	connect(close, &QToolButton::clicked, this, [this]() { emit removeRequested(input_); });
	connect(gear_, &QToolButton::clicked, this, [this]() { emit settingsRequested(input_); });
	connect(audio_, &QPushButton::toggled, this, [this](bool on) {
		// 체크 = 오디오 켜짐 (vMix의 Audio 버튼)
		studio_.setInputMuted(input_, !on);
	});
	connect(go_, &QPushButton::clicked, this, [this]() {
		studio_.runInputAction(input_, input_->options().goAction);
	});
	connect(cut_, &QPushButton::clicked, this,
		[this]() { studio_.switcher().sendToProgram(input_, core::Switcher::Effect::Cut); });
	connect(loop_, &QPushButton::toggled, this, [this](bool on) {
		if (input_->isLive())
			input_->setPaused(on);
		else
			input_->setLooping(on);
	});

	meter_.attach(input);
	refresh();
}

InputTile::~InputTile()
{
	// 볼륨미터와 화면을 입력보다 먼저 뗀다
	meter_.attach(nullptr);
	display_->monitor().setInput(nullptr);
}

void InputTile::refresh()
{
	number_->setText(QString::number(input_->number()));
	title_->setText(QString::fromStdString(input_->name()));

	core::Switcher &sw = studio_.switcher();
	QString state;
	if (sw.program() == input_)
		state = QStringLiteral("program");
	else if (sw.preview() == input_)
		state = QStringLiteral("preview");
	setProp(this, "state", state);
	setProp(header_, "state", state);

	for (int i = 0; i < int(overlays_.size()); ++i)
		if (overlays_[i])
			setProp(overlays_[i], "on", studio_.overlays().input(i) == input_);

	// vMix: 분류 색을 정하면 입력 설정 버튼이 그 색으로 바뀐다
	const core::Input::ColorTag tag = input_->colorTag();
	setProp(gear_, "tag", QString::fromLatin1(core::Input::colorTagKey(tag)));
	gear_->setToolTip(tag == core::Input::ColorTag::None
				  ? QStringLiteral("Input Settings")
				  : QStringLiteral("Input Settings. Category: %1").arg(categoryName(studio_, tag)));

	const bool hasAudio = input_->hasAudio();
	const bool audioOn = hasAudio && !input_->isMuted();
	audio_->blockSignals(true);
	audio_->setChecked(audioOn);
	audio_->blockSignals(false);
	audio_->setEnabled(hasAudio);
	level_->setVisible(hasAudio);

	const bool busy = sw.isTransitioning();
	go_->setEnabled(!busy && sw.program() != input_);
	cut_->setEnabled(!busy && sw.program() != input_);

	const bool canLoop = input_->canLoop();
	loop_->setEnabled(canLoop || input_->isLive());
	loop_->blockSignals(true);
	loop_->setChecked(input_->isLive() ? input_->isPaused() : canLoop && input_->isLooping());
	loop_->blockSignals(false);
	mediaBar_->setVisible(input_->isMedia());
}

void InputTile::tick()
{
	float l, r;
	meter_.takePeaks(l, r);
	level_->setLevels(l, r);
	// 모니터 아래 단추·매크로로도 멈출 수 있으므로 여기서 맞춘다
	if (input_->isLive() && loop_->isChecked() != input_->isPaused()) {
		const QSignalBlocker block(loop_);
		loop_->setChecked(input_->isPaused());
	}
	if (slidePos_) {
		const int count = input_->slideCount();
		const QString text = count > 0 ? QStringLiteral("%1 / %2").arg(input_->slideIndex() + 1).arg(count)
					       : QStringLiteral("No slides");
		if (slidePos_->text() != text)
			slidePos_->setText(text);
	}
	if (mediaBar_->isVisible())
		mediaBar_->update(input_->mediaTimeMs(), input_->mediaDurationMs());
}

void InputTile::setDropHighlight(bool on)
{
	setProp(this, "dropTarget", on);
}

void InputTile::select()
{
	studio_.runInputAction(input_, input_->options().clickAction);
}

bool InputTile::eventFilter(QObject *watched, QEvent *event)
{
	// 썸네일(네이티브 위젯)·헤더·이름: 누르기 = 선택(놓을 때), 끌기 = 입력 끌기, 두 번 = 설정
	switch (event->type()) {
	case QEvent::MouseButtonPress: {
		auto *me = static_cast<QMouseEvent *>(event);
		if (me->button() == Qt::LeftButton) {
			pressed_ = true;
			pressPos_ = me->globalPosition().toPoint();
		} else if (me->button() == Qt::RightButton) {
			showMenu(me->globalPosition().toPoint());
		}
		return true;
	}
	case QEvent::MouseMove: {
		auto *me = static_cast<QMouseEvent *>(event);
		if (pressed_ && (me->buttons() & Qt::LeftButton) &&
		    (me->globalPosition().toPoint() - pressPos_).manhattanLength() >= QApplication::startDragDistance()) {
			pressed_ = false;
			startDrag();
		}
		return true;
	}
	case QEvent::MouseButtonRelease: {
		auto *me = static_cast<QMouseEvent *>(event);
		if (pressed_ && me->button() == Qt::LeftButton) {
			pressed_ = false;
			if (watched == title_)
				emit settingsRequested(input_); // vMix: 입력 이름을 누르면 설정
			else
				select();
		}
		return true;
	}
	case QEvent::MouseButtonDblClick:
		if (static_cast<QMouseEvent *>(event)->button() == Qt::LeftButton && watched != title_)
			emit settingsRequested(input_);
		return true;
	default:
		break;
	}
	return QFrame::eventFilter(watched, event);
}

void InputTile::startDrag()
{
	auto *mime = new QMimeData();
	mime->setData(QString::fromLatin1(kInputMimeType), QByteArray::number(input_->number()));

	// 끄는 동안 보이는 작은 이름표 (썸네일은 네이티브 화면이라 grab으로 찍히지 않음)
	const QString label = QStringLiteral("%1  %2")
				      .arg(input_->number(), 2, 10, QLatin1Char('0'))
				      .arg(QString::fromStdString(input_->name()));
	QFont font = this->font();
	font.setBold(true);
	const QFontMetrics fm(font);
	const qreal dpr = devicePixelRatioF();
	const QSize size(std::min(fm.horizontalAdvance(label) + 24, 260), 30);
	QPixmap pm(size * dpr);
	pm.setDevicePixelRatio(dpr);
	pm.fill(Qt::transparent);
	{
		QPainter p(&pm);
		p.setRenderHint(QPainter::Antialiasing);
		p.setBrush(QColor(0x3d8bfd));
		p.setPen(QColor(0xb79cff));
		p.drawRoundedRect(QRectF(0.5, 0.5, size.width() - 1, size.height() - 1), 5, 5);
		p.setPen(Qt::white);
		p.setFont(font);
		p.drawText(QRect(QPoint(0, 0), size).adjusted(12, 0, -12, 0), Qt::AlignVCenter | Qt::AlignLeft,
			   fm.elidedText(label, Qt::ElideRight, size.width() - 24));
	}

	auto *drag = new QDrag(this);
	drag->setMimeData(mime);
	drag->setPixmap(pm);
	drag->setHotSpot(QPoint(12, size.height() / 2));
	drag->exec(Qt::MoveAction | Qt::CopyAction, Qt::MoveAction);
}

void InputTile::moveEvent(QMoveEvent *event)
{
	QFrame::moveEvent(event);
	// 격자 배치가 모두 끝난 뒤 영상 창을 타일 자리로 맞춘다
	QMetaObject::invokeMethod(display_, [d = display_]() { d->syncNativePosition(); }, Qt::QueuedConnection);
}

void InputTile::contextMenuEvent(QContextMenuEvent *event)
{
	showMenu(event->globalPos());
}

void InputTile::showMenu(const QPoint &globalPos)
{
	QMenu menu(this);
	menu.addAction(QStringLiteral("Preview"), this, [this]() { studio_.switcher().setPreview(input_); });
	menu.addAction(QStringLiteral("Cut"), this,
		       [this]() { studio_.switcher().sendToProgram(input_, core::Switcher::Effect::Cut); });
	menu.addSeparator();
	// 타일에는 오버레이 1~4만 있다 (vMix와 같음). 5~8은 여기서
	QMenu *more = menu.addMenu(QStringLiteral("Overlays 5-8"));
	for (int i = 4; i < core::Overlays::kCount; ++i) {
		QAction *a = more->addAction(QStringLiteral("Overlay %1").arg(i + 1));
		a->setCheckable(true);
		a->setChecked(studio_.overlays().input(i) == input_);
		connect(a, &QAction::triggered, this, [this, i]() { studio_.overlays().toggle(i, input_); });
	}
	menu.addSeparator();
	menu.addAction(QStringLiteral("Input Settings"), this, [this]() { emit settingsRequested(input_); });
	if (input_->kind() == core::Input::Kind::Template)
		menu.addAction(QStringLiteral("Title Editor"), this, [this]() { emit changeRequested(input_); });
	menu.addAction(QStringLiteral("Rename"), this, [this]() { emit renameRequested(input_); });
	// vMix: 입력 분류 색 (입력 창 왼쪽 위 색 탭과 같은 색)
	QMenu *colors = menu.addMenu(QStringLiteral("Category"));
	for (int i = 0; i < core::Input::kColorTagCount; ++i) {
		const auto tag = core::Input::ColorTag(i);
		QPixmap swatch(12, 12);
		swatch.fill(colorTagColor(tag));
		QAction *a = colors->addAction(QIcon(swatch), i == 0 ? QStringLiteral("None") : categoryName(studio_, tag));
		a->setCheckable(true);
		a->setChecked(input_->colorTag() == tag);
		connect(a, &QAction::triggered, this, [this, tag]() { studio_.setColorTag(input_, tag); });
		if (i == 0)
			colors->addSeparator();
	}
	if (input_->isSlideshow()) {
		menu.addSeparator();
		menu.addAction(QStringLiteral("SlideShow Settings"), this, [this]() { emit changeRequested(input_); });
		QAction *autoPlay = menu.addAction(QStringLiteral("Auto Advance"));
		autoPlay->setCheckable(true);
		autoPlay->setChecked(input_->isSlideAuto());
		connect(autoPlay, &QAction::triggered, this, [this](bool on) { input_->setSlideAuto(on); });
		menu.addAction(QStringLiteral("Next Picture"), this, [this]() { input_->nextSlide(); });
		menu.addAction(QStringLiteral("Previous Picture"), this, [this]() { input_->previousSlide(); });
		if (input_->kind() == core::Input::Kind::PowerPoint)
			menu.addAction(QStringLiteral("Reload Presentation"), this,
				       [this]() { emit reloadSlidesRequested(input_); });
		else
			menu.addAction(QStringLiteral("Refresh Photos"), this, [this]() { input_->refreshSlides(); });
	}
	if (input_->isMedia()) {
		menu.addSeparator();
		menu.addAction(QStringLiteral("Restart"), this, [this]() { input_->restart(); });
	}
	menu.addSeparator();
	menu.addAction(QStringLiteral("Close"), this, [this]() { emit removeRequested(input_); });
	menu.exec(globalPos);
}

} // namespace goyo::ui
