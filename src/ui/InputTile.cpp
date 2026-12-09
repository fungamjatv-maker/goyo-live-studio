// SPDX-License-Identifier: GPL-2.0-or-later
#include "ui/InputTile.h"

#include "core/Input.h"
#include "core/NdiInput.h"
#include "core/Studio.h"
#include "core/TitleDesign.h"
#include "core/TitlePresets.h"
#include "ui/DisplayWidget.h"
#include "ui/LevelMeter.h"
#include "ui/Managers.h"
#include "ui/Prefs.h"
#include "ui/Theme.h"
#include "ui/VmixWidgets.h"

#include <QAbstractItemView>
#include <QApplication>
#include <QComboBox>
#include <QContextMenuEvent>
#include <QDrag>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QFileInfo>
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
#include <functional>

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
		p.fillRect(rect(), QColor(0x293038));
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
	case core::Input::Kind::List:
		return QStringLiteral("playlist");
	case core::Input::Kind::Mix:
	case core::Input::Kind::Virtual:
		return QStringLiteral("monitor");
	case core::Input::Kind::Camera:
		return QStringLiteral("camera");
	case core::Input::Kind::Screen:
	case core::Input::Kind::Ndi:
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

QColor colorTagColor(const core::Studio &studio, core::Input::ColorTag tag)
{
	using T = core::Input::ColorTag;
	if (int(tag) >= core::Input::kBuiltInTags)
		return QColor::fromRgb(QRgb(studio.categories()[size_t(tag)].colour));
	switch (tag) {
	case T::Red:
		return QColor(0x8b, 0x00, 0x00);
	case T::Green:
		return QColor(0x00, 0x64, 0x00);
	case T::Orange:
		return QColor(0xff, 0x8c, 0x00);
	case T::Purple:
		return QColor(0x80, 0x00, 0x80);
	case T::Aqua:
		return QColor(0x00, 0x87, 0xff);
	case T::Blue:
		return QColor(0x19, 0x19, 0x70);
	default:
		break;
	}
	return QColor(0x4a, 0x56, 0x63);
}

QString colorTagLabel(core::Input::ColorTag tag)
{
	using T = core::Input::ColorTag;
	if (int(tag) >= core::Input::kBuiltInTags)
		return QStringLiteral("Custom %1").arg(int(tag) - core::Input::kBuiltInTags + 1);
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
	default:
		break;
	}
	return QStringLiteral("None");
}

QString categoryName(const core::Studio &studio, core::Input::ColorTag tag)
{
	const std::string &label = studio.categories()[size_t(tag)].label;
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
	header_->setFixedHeight(22);
	auto *hl = new QHBoxLayout(header_);
	hl->setContentsMargins(0, 0, 0, 0);
	hl->setSpacing(4);
	number_ = new QLabel(header_);
	number_->setObjectName(QStringLiteral("TileNumber"));
	number_->setAlignment(Qt::AlignCenter);
	number_->setMinimumWidth(24);
	number_->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Expanding);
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
	auto *close = new QToolButton(header_);
	close->setObjectName(QStringLiteral("TileClose"));
	close->setText(QStringLiteral("✕"));
	close->setToolTip(QStringLiteral("Close Input"));
	close->setFixedSize(22, 22);
	close->setFocusPolicy(Qt::NoFocus);

	// ---- 썸네일 + 세로 오디오 미터 ----
	body_ = new QWidget(this);
	QWidget *body = body_;
	auto *bl = new QHBoxLayout(body);
	bl->setContentsMargins(0, 0, 0, 0);
	bl->setSpacing(0);
	display_ = new DisplayWidget(core::VideoMonitor::Mode::Source, body);
	display_->setMinimumSize(80, 40);
	display_->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
	display_->monitor().setInput(input, true);
	display_->installEventFilter(this);
	display_->setToolTip(QStringLiteral("Click to Preview. Drag to reorder, to send to Preview or Output, or to a colour tab"));
	bl->addWidget(display_, 1);
	level_ = new LevelMeter(Qt::Vertical, body);
	bl->addWidget(level_);
	root->addWidget(body, 1);

	// ---- 미디어 위치 ----
	mediaBar_ = new MediaBar(input, this);
	QSizePolicy keep = mediaBar_->sizePolicy(); // 영상이 아니어도 자리는 둔다 (모든 타일의 화면 크기가 같게)
	keep.setRetainSizeWhenHidden(true);
	mediaBar_->setSizePolicy(keep);
	root->addWidget(mediaBar_);
	mediaBar_->setVisible(input->isMedia());

	// ---- 1줄 (vMix 29): 1 2 3 4 | GO | Cut | Loop(실시간 입력은 일시정지, 슬라이드쇼는 ◀ ▶) ----
	// ---- 2줄: 5 6 7 8 | Audio | 설정 ----
	const auto makeRow = [this, root](const char *name, int top, int bottom) {
		auto *row = new QWidget(this);
		row->setObjectName(QString::fromLatin1(name));
		row->setAttribute(Qt::WA_StyledBackground);
		row->setFixedHeight(21);
		auto *l = new QHBoxLayout(row);
		l->setContentsMargins(2, top, 2, bottom);
		l->setSpacing(2);
		root->addWidget(row);
		return l;
	};
	QHBoxLayout *r1 = makeRow("TileRow", 2, 0);
	QHBoxLayout *r2 = makeRow("TileFooter", 1, 2);
	row1_ = r1->parentWidget();
	row2_ = r2->parentWidget();
	for (int i = 0; i < 8; ++i) {
		QHBoxLayout *row = i < 4 ? r1 : r2;
		auto *b = tileButton(QString::number(i + 1), "overlay", QStringLiteral("Overlay %1 On / Off").arg(i + 1),
				     row->parentWidget());
		b->setFixedWidth(22);
		row->addWidget(b);
		overlays_[size_t(i)] = b;
		connect(b, &QPushButton::clicked, this, [this, i]() { studio_.overlays().toggle(i, input_); });
	}
	go_ = tileButton(QStringLiteral("GO"), "tileAction",
			 QStringLiteral("Send this input to Output with the Quick Play transition (Preview is unchanged)"), row1_);
	cut_ = tileButton(QStringLiteral("Cut"), "tileAction", QStringLiteral("Cut this input directly to Output"), row1_);
	// vMix: 실시간 입력은 Loop 자리에 일시정지 단추 (Live Pause, D-062)
	loop_ = input->isLive()
			? tileButton(QStringLiteral("❚❚"), "tileAction",
				     QStringLiteral("Pause / Resume the picture (audio and MultiCorder continue)"), row1_)
			: tileButton(QStringLiteral("Loop"), "tileAction", QStringLiteral("Loop On / Off"), row1_);
	loop_->setCheckable(true);
	r1->addWidget(go_, 3);
	r1->addWidget(cut_, 3);
	r1->addWidget(loop_, 3);
	loop_->setVisible(input->isLive() || input->canLoop());
	if (input->isSlideshow()) {
		slidePrev_ = tileButton(QStringLiteral("◀"), "tileAction", QStringLiteral("Previous Picture"), row1_);
		slideNext_ = tileButton(QStringLiteral("▶"), "tileAction", QStringLiteral("Next slide (Space or Enter)"), row1_);
		slidePos_ = new QLabel(header_);
		slidePos_->setObjectName(QStringLiteral("TileSlidePos"));
		r1->addWidget(slidePrev_, 2);
		r1->addWidget(slideNext_, 2);
		// 장 번호는 이름 줄 오른쪽
		hl->addWidget(slidePos_);
		connect(slidePrev_, &QPushButton::clicked, this, [this]() { input_->previousSlide(); });
		connect(slideNext_, &QPushButton::clicked, this, [this]() { input_->nextSlide(); });
	}
	hl->addWidget(close);
	audio_ = tileButton(QStringLiteral("Audio"), "tileAudio", QStringLiteral("Audio On / Off"), row2_);
	audio_->setCheckable(true);
	r2->addWidget(audio_, 1);
	gear_ = new QToolButton(row2_);
	gear_->setObjectName(QStringLiteral("TileGear"));
	gear_->setIcon(theme::icon(QStringLiteral("gear"), QColor(0xffffff)));
	gear_->setIconSize(QSize(11, 11));
	gear_->setFocusPolicy(Qt::NoFocus);
	// vMix: 톱니를 오른쪽 클릭하면 자주 쓰는 일
	gear_->setContextMenuPolicy(Qt::CustomContextMenu);
	connect(gear_, &QToolButton::customContextMenuRequested, this, [this](const QPoint &pos) {
		QMenu menu(this);
		menu.addAction(QStringLiteral("Create Virtual Input"), this, [this]() { studio_.createVirtual(input_); });
		menu.addAction(QStringLiteral("Create Snapshot"), this, [this]() {
			saveSnapshot(grabInput(input_), QString::fromStdString(input_->name()), window());
		});
		menu.exec(gear_->mapToGlobal(pos));
	});
	r2->addWidget(gear_);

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

	if (input->mixer())
		buildMix();
	meter_.attach(input);
	refresh();
	if (input->isCollapsed())
		applyCollapsed();
}

// vMix: 이름 줄을 오른쪽 클릭하면 이름만 세로로 남는 좁은 칸으로 접는다
void InputTile::applyCollapsed()
{
	const bool on = input_->isCollapsed();
	header_->setVisible(!on);
	body_->setVisible(!on);
	row1_->setVisible(!on);
	row2_->setVisible(!on);
	mediaBar_->setVisible(!on && input_->isMedia());
	if (side_)
		side_->setVisible(sideWidth() > 0);
	layout()->setContentsMargins(1, 1, 1 + sideWidth(), 1);
	setCursor(on ? Qt::PointingHandCursor : Qt::ArrowCursor);
	setToolTip(on ? QStringLiteral("Right click to restore %1").arg(QString::fromStdString(input_->name())) : QString());
	update();
}

void InputTile::toggleCollapsed()
{
	input_->setCollapsed(!input_->isCollapsed());
	applyCollapsed();
	emit collapseChanged();
}

void InputTile::paintEvent(QPaintEvent *event)
{
	QFrame::paintEvent(event);
	if (!input_->isCollapsed())
		return;
	QPainter p(this);
	core::Switcher &sw = studio_.switcher();
	p.fillRect(rect().adjusted(1, 1, -1, -1), sw.program() == input_   ? prefs::outputColour()
						  : sw.preview() == input_ ? prefs::previewColour()
									   : QColor(0x29, 0x30, 0x38));
	p.setPen(Qt::white);
	QFont f = font();
	f.setPixelSize(11);
	p.setFont(f);
	p.translate(width() / 2.0, height() - 8);
	p.rotate(-90);
	const QString text = QStringLiteral("%1  %2").arg(input_->number()).arg(QString::fromStdString(input_->name()));
	p.drawText(QRectF(0, -width() / 2.0, height() - 16, width()), Qt::AlignVCenter | Qt::AlignLeft,
		   p.fontMetrics().elidedText(text, Qt::ElideRight, height() - 16));
}

void InputTile::mousePressEvent(QMouseEvent *event)
{
	if (!input_->isCollapsed())
		return QFrame::mousePressEvent(event);
	if (event->button() == Qt::RightButton)
		toggleCollapsed();
	else if (event->button() == Qt::LeftButton)
		select();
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
	setProp(gear_, "tag", QString::fromStdString(core::Input::colorTagKey(tag)));
	const QString style = int(tag) < core::Input::kBuiltInTags
				      ? QString()
				      : QStringLiteral("background-color: %1;").arg(colorTagColor(studio_, tag).name());
	if (gear_->styleSheet() != style)
		gear_->setStyleSheet(style);
	gear_->setToolTip(tag == core::Input::ColorTag::None
				  ? QStringLiteral("Input Settings")
				  : QStringLiteral("Input Settings. Category: %1").arg(categoryName(studio_, tag)));

	const bool hasAudio = input_->hasAudio();
	const bool audioOn = hasAudio && !input_->isMuted();
	audio_->blockSignals(true);
	audio_->setChecked(audioOn);
	audio_->blockSignals(false);
	audio_->setEnabled(hasAudio);
	level_->setVisible(hasAudio && prefs::flag(prefs::kInputMeters));

	const bool busy = sw.isTransitioning();
	go_->setEnabled(!busy && sw.program() != input_);
	cut_->setEnabled(!busy && sw.program() != input_);

	const bool canLoop = input_->canLoop();
	loop_->setEnabled(canLoop || input_->isLive());
	loop_->blockSignals(true);
	loop_->setChecked(input_->isLive() ? input_->isPaused() : canLoop && input_->isLooping());
	loop_->blockSignals(false);
	mediaBar_->setVisible(input_->isMedia() && !input_->isCollapsed());
	if (side_)
		refreshMix();
	if (input_->isCollapsed())
		update();
}

// ---------------------------------------------------------------- Mix 입력 (vMix Mix, D-083)

int InputTile::sideWidth() const
{
	return side_ && !input_->isCollapsed() && !input_->isOutputOnly() ? 208 : 0;
}

void InputTile::buildMix()
{
	side_ = new QWidget(this);
	side_->setObjectName(QStringLiteral("MixSide"));
	side_->setAttribute(Qt::WA_StyledBackground);
	auto *g = new QGridLayout(side_);
	g->setContentsMargins(1, 0, 0, 0);
	g->setSpacing(0);
	g->setColumnStretch(0, 1);
	g->setColumnStretch(1, 1);
	const auto column = [&](int c, const QString &name, QLabel *&head, QComboBox *&combo) {
		head = new QLabel(name, side_);
		head->setObjectName(QStringLiteral("MixHead"));
		head->setFixedHeight(22);
		g->addWidget(head, 0, c);
		combo = new QComboBox(side_);
		combo->setFocusPolicy(Qt::NoFocus); // 단축키가 목록으로 가지 않게
		combo->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
		combo->setMinimumContentsLength(4);
		combo->setMinimumWidth(0);
		combo->setMaxVisibleItems(20);
		g->addWidget(combo, 1, c);
		connect(combo, &QComboBox::activated, this, [this, combo, c]() {
			chooseMixSource(c == 1, reinterpret_cast<core::Input *>(combo->currentData().value<quintptr>()));
		});
	};
	column(0, QStringLiteral("Preview"), mixPreviewHead_, mixPreview_);
	column(1, QStringLiteral("Output"), mixOutputHead_, mixOutput_);
	mixPreview_->setToolTip(QStringLiteral("Input to show next in this Mix"));
	mixOutput_->setToolTip(QStringLiteral("Input shown in this Mix now"));
	auto *buttons = new QVBoxLayout();
	buttons->setContentsMargins(8, 12, 8, 4);
	buttons->setSpacing(6);
	mixCut_ = new QPushButton(QStringLiteral("Cut"), side_);
	mixCut_->setToolTip(QStringLiteral("Cut Preview to Output in this Mix"));
	mixFade_ = new QToolButton(side_);
	mixFade_->setPopupMode(QToolButton::MenuButtonPopup);
	mixFade_->setToolButtonStyle(Qt::ToolButtonTextOnly);
	mixFade_->setToolTip(QStringLiteral("Transition Preview to Output in this Mix. Click the arrow to change the effect and duration"));
	for (QWidget *b : {static_cast<QWidget *>(mixCut_), static_cast<QWidget *>(mixFade_)}) {
		b->setProperty("role", "transition");
		b->setFocusPolicy(Qt::NoFocus);
		b->setFixedSize(110, 28);
		buttons->addWidget(b);
	}
	buttons->addStretch(1);
	g->addLayout(buttons, 2, 0, 1, 2);
	g->setRowStretch(2, 1);
	auto *menu = new QMenu(mixFade_);
	mixFade_->setMenu(menu);
	connect(menu, &QMenu::aboutToShow, this, [this, menu]() {
		fillTransitionMenu(menu, input_->mixer()->slot(0),
				   [this](const core::Switcher::Slot &s) { studio_.setMixTransition(input_, s); });
	});
	connect(mixCut_, &QPushButton::clicked, this, [this]() { input_->mixer()->cut(); });
	connect(mixFade_, &QToolButton::clicked, this, [this]() { input_->mixer()->runSlot(0); });
}

// 이 Mix에 쓸 수 있는 입력 (자기 자신을 다시 보여 주게 되는 입력은 뺀다)
std::vector<core::Input *> InputTile::mixSources() const
{
	std::vector<core::Input *> list;
	for (const auto &in : studio_.inputs())
		if (in.get() != input_ && in->hasVideo() && !input_->mixer()->wouldLoop(in.get()))
			list.push_back(in.get());
	return list;
}

void InputTile::chooseMixSource(bool output, core::Input *source)
{
	if (!source)
		return;
	if (output)
		input_->mixer()->sendToProgram(source, core::Switcher::Effect::Cut);
	else
		input_->mixer()->setPreview(source);
	if (studio_.onInputEdited)
		studio_.onInputEdited();
	refreshMix(); // 바꾸지 못했으면 원래 값으로
}

void InputTile::refreshMix()
{
	const core::Switcher &m = *input_->mixer();
	const int width = sideWidth();
	if (side_->isHidden() == (width > 0))
		side_->setVisible(width > 0);
	layout()->setContentsMargins(1, 1, 1 + width, 1);
	display_->monitor().setInput(input_, true);
	const std::vector<core::Input *> sources = mixSources();
	const auto fill = [&](QComboBox *combo, core::Input *now) {
		if (combo->view()->isVisible())
			return; // 고르는 중에는 목록을 바꾸지 않는다
		const QSignalBlocker block(combo);
		combo->clear();
		for (core::Input *in : sources)
			combo->addItem(QStringLiteral("%1 %2").arg(in->number()).arg(QString::fromStdString(in->name())), quintptr(in));
		combo->setCurrentIndex(now ? combo->findData(quintptr(now)) : -1);
	};
	fill(mixPreview_, m.preview());
	fill(mixOutput_, m.incoming() ? m.incoming() : m.program());
	const auto paint = [](QLabel *l, const QColor &c) {
		const QString style = QStringLiteral("background-color: %1;").arg(c.name());
		if (l->styleSheet() != style)
			l->setStyleSheet(style);
	};
	paint(mixPreviewHead_, prefs::previewColour());
	paint(mixOutputHead_, prefs::outputColour());
	mixFade_->setText(QString::fromUtf8(core::transitions::label(m.slot(0).effect)));
	const bool ready = m.preview() && !m.isTransitioning() && m.preview() != m.program() && !m.wouldLoop(m.preview());
	mixCut_->setEnabled(ready);
	mixFade_->setEnabled(true); // 화살표 메뉴는 언제나 (준비가 안 됐으면 눌러도 아무 일이 없다)
}

void InputTile::resizeEvent(QResizeEvent *event)
{
	QFrame::resizeEvent(event);
	if (side_ && sideWidth() > 0)
		side_->setGeometry(width() - 1 - sideWidth(), 1, sideWidth(), height() - 2);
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
			if (watched == header_ || watched == title_)
				toggleCollapsed();
			else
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
	// 이름 줄 · 접힌 칸의 오른쪽 클릭은 접기 · 펴기
	if (input_->isCollapsed() || header_->underMouse() || header_->geometry().contains(event->pos()))
		return;
	showMenu(event->globalPos());
}

void InputTile::showMenu(const QPoint &globalPos)
{
	QMenu menu(this);
	menu.addAction(QStringLiteral("Preview"), this, [this]() { studio_.switcher().setPreview(input_); });
	menu.addAction(QStringLiteral("Cut"), this,
		       [this]() { studio_.switcher().sendToProgram(input_, core::Switcher::Effect::Cut); });
	menu.addSeparator();
	menu.addAction(QStringLiteral("Input Settings"), this, [this]() { emit settingsRequested(input_); });
	if (input_->kind() == core::Input::Kind::Template) {
		using core::titles::Phase;
		menu.addAction(QStringLiteral("Title Editor"), this, [this]() { emit changeRequested(input_); });
		const bool in = core::titles::totalMs(input_->content(), Phase::In) > 0;
		const bool out = core::titles::totalMs(input_->content(), Phase::Out) > 0;
		menu.addAction(QStringLiteral("TransitionIn"), this, [this]() { core::titles::play(input_->content(), Phase::In); })
			->setEnabled(in || out);
		menu.addAction(QStringLiteral("TransitionOut"), this, [this]() { core::titles::play(input_->content(), Phase::Out); })
			->setEnabled(out);
		OBSDataAutoRelease s = input_->settings();
		if (const auto presets = core::titles::textPresets(s); !presets.empty()) {
			QMenu *list = menu.addMenu(QStringLiteral("Title Presets"));
			list->addAction(QStringLiteral("Next"), this, [this]() { studio_.stepTitlePreset(input_, 1); });
			list->addAction(QStringLiteral("Previous"), this, [this]() { studio_.stepTitlePreset(input_, -1); });
			list->addSeparator();
			const std::vector<core::titles::Field> fields = core::titles::fieldsOf(s);
			const int now = core::titles::currentPreset(s);
			for (int i = 0; i < int(presets.size()); ++i) {
				QString label = QString::fromStdString(core::titles::presetLabel(presets[size_t(i)], fields));
				label.replace(QLatin1Char('&'), QLatin1String("&&"));
				QAction *a = list->addAction(QStringLiteral("%1  %2").arg(i + 1).arg(label));
				a->setCheckable(true);
				a->setChecked(i == now);
				connect(a, &QAction::triggered, this, [this, i]() { studio_.selectTitlePreset(input_, i); });
			}
		}
		QMenu *countdown = menu.addMenu(QStringLiteral("Countdown"));
		countdown->setEnabled(core::Countdown::supports(input_));
		countdown->addAction(QStringLiteral("Start"), this, [this]() { studio_.countdown().start(input_); });
		countdown->addAction(QStringLiteral("Pause / Resume"), this, [this]() { studio_.countdown().pause(input_); });
		countdown->addAction(QStringLiteral("Stop"), this, [this]() { studio_.countdown().stop(input_); });
	}
	menu.addAction(QStringLiteral("Rename"), this, [this]() { emit renameRequested(input_); });
	// vMix: 입력 분류 색 (입력 창 왼쪽 위 색 탭과 같은 색)
	QMenu *colors = menu.addMenu(QStringLiteral("Category"));
	for (int i = 0; i < core::Input::kColorTagCount; ++i) {
		const auto tag = core::Input::ColorTag(i);
		if (!studio_.categoryUsed(tag))
			continue;
		QPixmap swatch(12, 12);
		swatch.fill(colorTagColor(studio_, tag));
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
	if (core::Switcher *mix = input_->mixer()) {
		menu.addSeparator();
		QAction *only = menu.addAction(QStringLiteral("Show Output Only"));
		only->setCheckable(true);
		only->setChecked(input_->isOutputOnly());
		connect(only, &QAction::triggered, this, [this](bool on) {
			studio_.setMixOutputOnly(input_, on);
			emit collapseChanged();
		});
		for (const bool output : {false, true}) {
			QMenu *list = menu.addMenu(output ? QStringLiteral("Mix Output") : QStringLiteral("Mix Preview"));
			const core::Input *now = output ? mix->program() : mix->preview();
			for (core::Input *in : mixSources()) {
				QString name = QString::fromStdString(in->name());
				name.replace(QLatin1Char('&'), QLatin1String("&&"));
				QAction *a = list->addAction(QStringLiteral("%1 %2").arg(in->number()).arg(name));
				a->setCheckable(true);
				a->setChecked(in == now);
				connect(a, &QAction::triggered, this, [this, output, in]() { chooseMixSource(output, in); });
			}
			list->setEnabled(!list->isEmpty());
		}
	}
	if (input_->isList()) {
		menu.addSeparator();
		menu.addAction(QStringLiteral("List Settings"), this, [this]() { emit changeRequested(input_); });
		menu.addAction(QStringLiteral("Next Item"), this, [this]() { input_->stepItem(1); });
		menu.addAction(QStringLiteral("Previous Item"), this, [this]() { input_->stepItem(-1); });
		QMenu *items = menu.addMenu(QStringLiteral("Select Item"));
		const auto files = input_->listFiles();
		for (int i = 0; i < int(files.size()); ++i) {
			QAction *a = items->addAction(QStringLiteral("%1  %2").arg(i + 1).arg(
				QFileInfo(QString::fromStdString(files[size_t(i)])).fileName()));
			a->setCheckable(true);
			a->setChecked(i == input_->listIndex());
			connect(a, &QAction::triggered, this, [this, i]() { input_->playListItem(i); });
		}
	}
	if (input_->kind() == core::Input::Kind::Ndi) { // vMix: 원본 바꾸기 · Low Bandwidth Mode · Audio Only
		menu.addSeparator();
		OBSDataAutoRelease s = input_->settings();
		QMenu *from = menu.addMenu(QStringLiteral("NDI Source"));
		const std::string now = obs_data_get_string(s, core::ndi::kSourceName);
		std::vector<std::string> names = core::ndi::sourceNames();
		if (std::find(names.begin(), names.end(), now) == names.end() && !now.empty())
			names.insert(names.begin(), now); // 지금 꺼져 있다
		const auto change = [this](const std::function<void(obs_data_t *)> &edit) {
			OBSDataAutoRelease v = obs_data_create();
			edit(v);
			studio_.changeSettings(input_, v);
		};
		for (const std::string &n : names) {
			QAction *a = from->addAction(QString::fromStdString(n).replace(QLatin1Char('&'), QLatin1String("&&")));
			a->setCheckable(true);
			a->setChecked(n == now);
			connect(a, &QAction::triggered, this, [change, n]() {
				change([&n](obs_data_t *v) { obs_data_set_string(v, core::ndi::kSourceName, n.c_str()); });
			});
		}
		from->setEnabled(!names.empty());
		const std::pair<const char *, const char *> flags[] = {{"Low Bandwidth Mode", core::ndi::kLowBandwidth},
								       {"Audio Only", core::ndi::kAudioOnly}};
		for (const auto &[label, key] : flags) {
			QAction *a = menu.addAction(QString::fromUtf8(label));
			a->setCheckable(true);
			a->setChecked(obs_data_get_bool(s, key));
			connect(a, &QAction::triggered, this, [change, key = key](bool on) {
				change([key, on](obs_data_t *v) { obs_data_set_bool(v, key, on); });
			});
		}
	}
	if (input_->isMedia()) {
		menu.addSeparator();
		menu.addAction(QStringLiteral("Restart"), this, [this]() { input_->restart(); });
	}
	menu.addSeparator();
	menu.addAction(QStringLiteral("Collapse"), this, &InputTile::toggleCollapsed);
	menu.addAction(QStringLiteral("Close"), this, [this]() { emit removeRequested(input_); });
	menu.exec(globalPos);
}

} // namespace goyo::ui
