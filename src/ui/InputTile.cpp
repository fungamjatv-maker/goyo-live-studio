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
		setToolTip(QStringLiteral("누르면 그 위치로 이동"));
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
		p.fillRect(QRectF(0, 0, width() * ratio_, height()), QColor(0x8b5cf6));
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
	case core::Input::Kind::Camera:
		return QStringLiteral("camera");
	case core::Input::Kind::Screen:
		return QStringLiteral("monitor");
	case core::Input::Kind::Media:
		return QStringLiteral("film");
	case core::Input::Kind::Image:
		return QStringLiteral("image");
	case core::Input::Kind::Title:
		return QStringLiteral("text");
	case core::Input::Kind::Srt:
		return QStringLiteral("phone");
	case core::Input::Kind::Color:
		return QStringLiteral("palette");
	}
	return QStringLiteral("monitor");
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

	// ---- 헤더 ----
	auto *header = new QWidget(this);
	header->setObjectName(QStringLiteral("TileHeader"));
	header->setAttribute(Qt::WA_StyledBackground);
	header->setFixedHeight(24);
	auto *hl = new QHBoxLayout(header);
	hl->setContentsMargins(6, 0, 2, 0);
	hl->setSpacing(5);
	auto *kindIcon = new QLabel(header);
	kindIcon->setPixmap(theme::icon(kindIconName(int(input->kind()))).pixmap(14, 14));
	hl->addWidget(kindIcon);
	title_ = new QLabel(header);
	title_->setObjectName(QStringLiteral("TileTitle"));
	title_->setCursor(Qt::PointingHandCursor);
	title_->setToolTip(QStringLiteral("이름을 누르면 입력 설정"));
	title_->setMinimumWidth(10);
	title_->installEventFilter(this);
	hl->addWidget(title_, 1);
	badge_ = new QLabel(header);
	badge_->setObjectName(QStringLiteral("TileBadge"));
	badge_->hide();
	hl->addWidget(badge_);
	auto *close = new QToolButton(header);
	close->setProperty("role", "icon");
	close->setIcon(theme::icon(QStringLiteral("x")));
	close->setIconSize(QSize(12, 12));
	close->setToolTip(QStringLiteral("입력 닫기 (삭제)"));
	close->setFocusPolicy(Qt::NoFocus);
	hl->addWidget(close);
	header->installEventFilter(this);
	root->addWidget(header);

	// ---- 썸네일 ----
	display_ = new DisplayWidget(core::VideoMonitor::Mode::Source, this);
	display_->setMinimumSize(80, 40);
	display_->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
	display_->monitor().setInput(input);
	display_->installEventFilter(this);
	display_->setToolTip(QStringLiteral("누르면 프리뷰 · 끌어서 순서 변경 또는 PREVIEW/PROGRAM으로 보내기"));
	root->addWidget(display_, 1);

	// ---- 미디어 위치 ----
	mediaBar_ = new MediaBar(input, this);
	root->addWidget(mediaBar_);
	mediaBar_->setVisible(input->isMedia());

	// ---- 1줄: QUICK PLAY / CUT / LOOP ----
	auto *row1 = new QWidget(this);
	row1->setObjectName(QStringLiteral("TileRow"));
	row1->setAttribute(Qt::WA_StyledBackground);
	auto *r1 = new QHBoxLayout(row1);
	r1->setContentsMargins(3, 3, 3, 1);
	r1->setSpacing(3);
	quickPlay_ = tileButton(QStringLiteral("QUICK PLAY"), "tileAction",
				QStringLiteral("이 입력을 마지막 효과로 프로그램에 전환 (프리뷰는 그대로)"), row1);
	cut_ = tileButton(QStringLiteral("CUT"), "tileAction", QStringLiteral("이 입력을 프로그램으로 즉시 전환"), row1);
	loop_ = tileButton(QStringLiteral("LOOP"), "tileAction", QStringLiteral("반복 재생 켜기/끄기"), row1);
	loop_->setCheckable(true);
	r1->addWidget(quickPlay_, 5);
	r1->addWidget(cut_, 3);
	r1->addWidget(loop_, 3);
	root->addWidget(row1);

	// ---- 2줄: 오버레이 1~4, 오디오, 미터, 설정 ----
	auto *row2 = new QWidget(this);
	row2->setObjectName(QStringLiteral("TileFooter"));
	row2->setAttribute(Qt::WA_StyledBackground);
	auto *r2 = new QHBoxLayout(row2);
	r2->setContentsMargins(3, 1, 3, 3);
	r2->setSpacing(3);
	for (int i = 0; i < 4; ++i) {
		auto *b = tileButton(QString::number(i + 1), "overlay",
				     QStringLiteral("오버레이 %1번 채널에 올리기/내리기").arg(i + 1), row2);
		r2->addWidget(b);
		overlays_[i] = b;
		connect(b, &QPushButton::clicked, this, [this, i]() { studio_.overlays().toggle(i, input_); });
	}
	r2->addSpacing(2);
	audio_ = new QToolButton(row2);
	audio_->setProperty("role", "icon");
	audio_->setCheckable(true);
	audio_->setIconSize(QSize(15, 15));
	audio_->setToolTip(QStringLiteral("오디오 켜기/끄기"));
	audio_->setFocusPolicy(Qt::NoFocus);
	r2->addWidget(audio_);
	level_ = new LevelMeter(row2);
	level_->setFixedHeight(12);
	level_->setMinimumWidth(30);
	r2->addWidget(level_, 1);
	auto *gear = new QToolButton(row2);
	gear->setProperty("role", "icon");
	gear->setIcon(theme::icon(QStringLiteral("gear")));
	gear->setIconSize(QSize(15, 15));
	gear->setToolTip(QStringLiteral("입력 설정"));
	gear->setFocusPolicy(Qt::NoFocus);
	r2->addWidget(gear);
	root->addWidget(row2);

	// ---- 동작 ----
	connect(close, &QToolButton::clicked, this, [this]() { emit removeRequested(input_); });
	connect(gear, &QToolButton::clicked, this, [this]() { emit settingsRequested(input_); });
	connect(audio_, &QToolButton::toggled, this, [this](bool on) {
		// 체크 = 오디오 켜짐 (vMix의 Audio 버튼)
		input_->setMuted(!on);
		refresh();
	});
	connect(quickPlay_, &QPushButton::clicked, this, [this]() {
		core::Switcher &sw = studio_.switcher();
		const auto effect = sw.lastEffect() == core::Switcher::Effect::Cut ? core::Switcher::Effect::Fade
										   : sw.lastEffect();
		sw.sendToProgram(input_, effect);
	});
	connect(cut_, &QPushButton::clicked, this,
		[this]() { studio_.switcher().sendToProgram(input_, core::Switcher::Effect::Cut); });
	connect(loop_, &QPushButton::toggled, this, [this](bool on) { input_->setLooping(on); });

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
	title_->setText(QStringLiteral("<b>%1</b>&nbsp;&nbsp;%2")
				.arg(input_->number(), 2, 10, QLatin1Char('0'))
				.arg(QString::fromStdString(input_->name()).toHtmlEscaped()));

	core::Switcher &sw = studio_.switcher();
	QString state;
	if (sw.program() == input_)
		state = QStringLiteral("program");
	else if (sw.preview() == input_)
		state = QStringLiteral("preview");
	setProp(this, "state", state);
	if (!state.isEmpty()) {
		badge_->setText(state == QLatin1String("program") ? QStringLiteral("PGM") : QStringLiteral("PVW"));
		setProp(badge_, "state", state);
		badge_->show();
	} else {
		badge_->hide();
	}
	for (QWidget *w : findChildren<QWidget *>(QStringLiteral("TileHeader")))
		setProp(w, "state", state);

	for (int i = 0; i < 4; ++i)
		setProp(overlays_[i], "on", studio_.overlays().input(i) == input_);

	const bool hasAudio = input_->hasAudio();
	const bool audioOn = hasAudio && !input_->isMuted();
	audio_->blockSignals(true);
	audio_->setChecked(audioOn);
	audio_->blockSignals(false);
	audio_->setIcon(theme::icon(audioOn ? QStringLiteral("speaker") : QStringLiteral("speaker-mute"),
				    audioOn ? QColor(0x4ade80) : QColor(0x8a90a0)));
	audio_->setEnabled(hasAudio);

	const bool busy = sw.isTransitioning();
	quickPlay_->setEnabled(!busy && sw.program() != input_);
	cut_->setEnabled(!busy && sw.program() != input_);

	const bool canLoop = input_->canLoop();
	loop_->setEnabled(canLoop);
	loop_->blockSignals(true);
	loop_->setChecked(canLoop && input_->isLooping());
	loop_->blockSignals(false);
	mediaBar_->setVisible(input_->isMedia());
}

void InputTile::tick()
{
	float l, r;
	meter_.takePeaks(l, r);
	level_->setLevels(l, r);
	if (mediaBar_->isVisible())
		mediaBar_->update(input_->mediaTimeMs(), input_->mediaDurationMs());
}

void InputTile::setDropHighlight(bool on)
{
	setProp(this, "dropTarget", on);
}

void InputTile::select()
{
	studio_.switcher().setPreview(input_);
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
		p.setBrush(QColor(0x8b5cf6));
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

void InputTile::contextMenuEvent(QContextMenuEvent *event)
{
	showMenu(event->globalPos());
}

void InputTile::showMenu(const QPoint &globalPos)
{
	QMenu menu(this);
	menu.addAction(QStringLiteral("프리뷰로 보내기"), this, [this]() { select(); });
	menu.addAction(QStringLiteral("프로그램으로 CUT"), this,
		       [this]() { studio_.switcher().sendToProgram(input_, core::Switcher::Effect::Cut); });
	menu.addSeparator();
	menu.addAction(QStringLiteral("설정…"), this, [this]() { emit settingsRequested(input_); });
	menu.addAction(QStringLiteral("이름 바꾸기…"), this, [this]() { emit renameRequested(input_); });
	QAction *fav = menu.addAction(QStringLiteral("즐겨찾기"));
	fav->setCheckable(true);
	fav->setChecked(input_->isFavorite());
	connect(fav, &QAction::toggled, this, [this](bool on) { studio_.setFavorite(input_, on); });
	if (input_->isMedia()) {
		menu.addSeparator();
		menu.addAction(QStringLiteral("처음부터 재생"), this, [this]() { input_->restart(); });
	}
	menu.addSeparator();
	menu.addAction(QStringLiteral("닫기 (삭제)"), this, [this]() { emit removeRequested(input_); });
	menu.exec(globalPos);
}

} // namespace goyo::ui
