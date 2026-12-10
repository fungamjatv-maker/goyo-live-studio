// SPDX-License-Identifier: GPL-2.0-or-later
#include "ui/VerticalWindow.h"

#include "core/ChatOverlay.h"
#include "core/Input.h"
#include "core/Picture.h"
#include "core/Studio.h"
#include "core/Outputs.h"
#include "core/VerticalCanvas.h"
#include "ui/DisplayWidget.h"
#include "ui/VmixWidgets.h"

#include <QAbstractButton>
#include <algorithm>
#include <QButtonGroup>
#include <QCheckBox>
#include <QComboBox>
#include <QDesktopServices>
#include <QDir>
#include <QFileInfo>
#include <QFrame>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLinearGradient>
#include <QMessageBox>
#include <QPainter>
#include <QPainterPath>
#include <QPushButton>
#include <QScrollArea>
#include <QSettings>
#include <QTimer>
#include <QUrl>
#include <util/platform.h>
#include <QVBoxLayout>

namespace goyo::ui {

namespace {

using core::VerticalLayout;

const struct {
	const char *key;
	const char *label;
	const char *tip;
} kStyles[] = {
	{"blur", "Blur Fill", "The whole landscape picture on a blurred copy of itself (like YouTube's automatic vertical)"},
	{"crop", "Full Crop", "Cut a 9:16 part out of the landscape picture. Move it left or right to follow the speaker"},
	{"split", "Split", "Program on top, another input (camera, game, slides) below"},
	{"card", "Card", "Program as a rounded card with a shadow and a coloured border, room for chat below"},
};

const char *kStyleSheet = R"(
#VerticalWindow { background: #121218; }
#VerticalWindow QLabel { color: #e8e8ee; }
QLabel#VTitle { font-size: 20px; font-weight: 800; color: #ffffff; }
QLabel#VSub { color: #9a9aab; }
QLabel#VSection { font-size: 11px; font-weight: 800; color: #ff5a7a; letter-spacing: 1.5px; padding-top: 10px; }
QLabel#VHint { color: #8d8da0; font-size: 11px; }
QLabel#VBadge { color: white; font-weight: 800; font-size: 11px; padding: 3px 10px; border-radius: 10px;
	background: qlineargradient(x1:0, y1:0, x2:1, y2:0, stop:0 #ff2d55, stop:1 #8e44ff); }
QLabel#VLive { font-weight: 700; font-size: 11px; padding: 3px 10px; border-radius: 10px; background: #2a2a35; color: #9a9aab; }
QLabel#VLive[tone="live"] { background: #e0102f; color: white; }
QLabel#VLive[tone="weak"] { background: #e8710a; color: white; }
QLabel#VLive[tone="on"] { background: #1f6f43; color: white; }
QFrame#VPhone { background: #000; border: 3px solid #3a3a48; border-radius: 26px; }
QFrame#VCard { background: #1b1b24; border: 1px solid #2a2a36; border-radius: 10px; }
QPushButton#VToggle { min-height: 44px; font-size: 15px; font-weight: 800; border-radius: 22px; color: #c8c8d4;
	background: #2a2a35; border: 1px solid #3a3a48; padding: 0 22px; }
QPushButton#VToggle:checked { color: white; border: none;
	background: qlineargradient(x1:0, y1:0, x2:1, y2:0, stop:0 #ff2d55, stop:1 #8e44ff); }
QPushButton#VSeg { min-height: 26px; padding: 0 12px; border: 1px solid #3a3a48; background: #23232d; color: #b8b8c6; font-weight: 700; }
QPushButton#VSeg[seg="l"] { border-top-left-radius: 13px; border-bottom-left-radius: 13px; }
QPushButton#VSeg[seg="r"] { border-top-right-radius: 13px; border-bottom-right-radius: 13px; }
QPushButton#VSeg[seg="l"]:checked { background: #3d6fd8; color: white; border-color: #3d6fd8; }
QPushButton#VSeg[seg="r"]:checked { color: white; border: none;
	background: qlineargradient(x1:0, y1:0, x2:1, y2:0, stop:0 #ff2d55, stop:1 #8e44ff); }
QPushButton#VAction { min-height: 30px; padding: 0 14px; border-radius: 15px; font-weight: 700; color: white;
	background: #2f2f3c; border: 1px solid #44445a; }
QPushButton#VAction:hover { background: #3a3a4a; }
QPushButton#VShorts { min-height: 34px; padding: 0 18px; border-radius: 17px; font-weight: 800; color: white; border: none;
	background: qlineargradient(x1:0, y1:0, x2:1, y2:0, stop:0 #ff2d55, stop:1 #8e44ff); }
QPushButton#VShorts:hover { background: qlineargradient(x1:0, y1:0, x2:1, y2:0, stop:0 #ff4d6f, stop:1 #a060ff); }
QLabel#VDestName { font-weight: 700; }
QLabel#VDestState { color: #9a9aab; font-size: 11px; }
)";

// 꾸밈 그림 단추 (휴대폰 모양 작은 그림)
class StyleTile : public QAbstractButton {
public:
	StyleTile(const QString &key, const QString &label, QWidget *parent) : QAbstractButton(parent), key_(key)
	{
		setText(label);
		setCheckable(true);
		setCursor(Qt::PointingHandCursor);
		setFixedSize(112, 150);
	}

protected:
	void paintEvent(QPaintEvent *) override
	{
		QPainter p(this);
		p.setRenderHint(QPainter::Antialiasing);
		const QRectF outer = QRectF(rect()).adjusted(1.5, 1.5, -1.5, -1.5);
		p.setPen(QPen(isChecked() ? QColor(0xff, 0x2d, 0x55) : underMouse() ? QColor(0x55, 0x55, 0x6a) : QColor(0x2e, 0x2e, 0x3a),
			      isChecked() ? 3 : 1.5));
		p.setBrush(isChecked() ? QColor(0x2a, 0x1a, 0x24) : QColor(0x1b, 0x1b, 0x24));
		p.drawRoundedRect(outer, 12, 12);

		// 휴대폰 (9:16)
		const double ph = 104, pw = ph * 9 / 16;
		const QRectF phone((width() - pw) / 2, 10, pw, ph);
		QPainterPath clip;
		clip.addRoundedRect(phone, 7, 7);
		p.save();
		p.setClipPath(clip);
		const auto scene = [&](const QRectF &r) { // 가로 화면 그림 (하늘 · 해 · 언덕)
			QLinearGradient g(r.topLeft(), r.bottomLeft());
			g.setColorAt(0, QColor(0x3d, 0x9b, 0xff));
			g.setColorAt(1, QColor(0x6f, 0xe0, 0xc8));
			p.fillRect(r, g);
			p.setPen(Qt::NoPen);
			p.setBrush(QColor(0xff, 0xe0, 0x66));
			p.drawEllipse(QPointF(r.left() + r.width() * 0.72, r.top() + r.height() * 0.32), r.height() * 0.14, r.height() * 0.14);
			p.setBrush(QColor(0x1f, 0x8a, 0x5a));
			QPainterPath hill;
			hill.moveTo(r.bottomLeft());
			hill.quadTo(QPointF(r.left() + r.width() * 0.35, r.top() + r.height() * 0.45), QPointF(r.right(), r.bottom() - r.height() * 0.1));
			hill.lineTo(r.bottomRight());
			hill.closeSubpath();
			p.drawPath(hill);
		};
		const auto blurBg = [&](const QRectF &r) {
			QLinearGradient g(r.topLeft(), r.bottomRight());
			g.setColorAt(0, QColor(0x23, 0x3c, 0x66));
			g.setColorAt(1, QColor(0x1d, 0x4d, 0x45));
			p.fillRect(r, g);
		};
		const auto chat = [&](double y) {
			p.setPen(Qt::NoPen);
			for (int i = 0; i < 3; ++i) {
				p.setBrush(QColor(255, 255, 255, 150 - i * 30));
				p.drawRoundedRect(QRectF(phone.left() + 5, y + i * 8, pw * (0.75 - i * 0.12), 5.5), 2.5, 2.5);
			}
		};
		const double sw = pw, sh = sw * 9 / 16;
		if (key_ == QLatin1String("blur")) {
			blurBg(phone);
			scene(QRectF(phone.left(), phone.top() + ph * 0.28, sw, sh));
			chat(phone.top() + ph * 0.66);
		} else if (key_ == QLatin1String("crop")) {
			scene(QRectF(phone.left() - pw * 1.1, phone.top(), ph * 16 / 9, ph));
			chat(phone.top() + ph * 0.62);
		} else if (key_ == QLatin1String("split")) {
			scene(QRectF(phone.left() - pw * 0.4, phone.top(), ph / 2 * 16 / 9, ph / 2));
			QLinearGradient g(phone.topLeft(), phone.bottomLeft());
			g.setColorAt(0, QColor(0x5b, 0x3a, 0x7a));
			g.setColorAt(1, QColor(0x2e, 0x22, 0x44));
			p.fillRect(QRectF(phone.left(), phone.top() + ph / 2, pw, ph / 2), g);
			p.setBrush(QColor(0xf2, 0xc3, 0xa0));
			p.drawEllipse(QPointF(phone.center().x(), phone.top() + ph * 0.7), 8, 8);
			p.drawRoundedRect(QRectF(phone.center().x() - 13, phone.top() + ph * 0.8, 26, 20), 8, 8);
			p.fillRect(QRectF(phone.left(), phone.top() + ph / 2 - 1, pw, 2), QColor(0xff, 0x2d, 0x55));
		} else {
			blurBg(phone);
			const QRectF c(phone.left() + 5, phone.top() + ph * 0.12, pw - 10, (pw - 10) * 9 / 16);
			p.setPen(Qt::NoPen);
			p.setBrush(QColor(0, 0, 0, 90));
			p.drawRoundedRect(c.translated(0, 3).adjusted(-2, -2, 2, 2), 5, 5);
			QPainterPath cp;
			cp.addRoundedRect(c, 4, 4);
			p.save();
			p.setClipPath(cp, Qt::IntersectClip);
			scene(c);
			p.restore();
			p.setPen(QPen(QColor(0xff, 0x2d, 0x55), 1.5));
			p.setBrush(Qt::NoBrush);
			p.drawRoundedRect(c, 4, 4);
			chat(phone.top() + ph * 0.55);
		}
		p.restore();
		p.setPen(QPen(QColor(0x55, 0x55, 0x66), 1.5));
		p.setBrush(Qt::NoBrush);
		p.drawRoundedRect(phone, 7, 7);

		p.setPen(isChecked() ? Qt::white : QColor(0xc8, 0xc8, 0xd4));
		QFont f = font();
		f.setBold(true);
		p.setFont(f);
		p.drawText(QRectF(0, phone.bottom() + 6, width(), 24), Qt::AlignCenter, text());
	}
	void enterEvent(QEnterEvent *e) override
	{
		update();
		QAbstractButton::enterEvent(e);
	}
	void leaveEvent(QEvent *e) override
	{
		update();
		QAbstractButton::leaveEvent(e);
	}

private:
	QString key_;
};

QLabel *section(const QString &text, QWidget *parent)
{
	auto *l = new QLabel(text.toUpper(), parent);
	l->setObjectName(QStringLiteral("VSection"));
	return l;
}

QLabel *hint(const QString &text, QWidget *parent)
{
	auto *l = new QLabel(text, parent);
	l->setObjectName(QStringLiteral("VHint"));
	l->setWordWrap(true);
	return l;
}

// "이름  [값 막대]" 한 줄
QWidget *row(const QString &label, QWidget *field, QWidget *parent)
{
	auto *w = new QWidget(parent);
	auto *l = new QHBoxLayout(w);
	l->setContentsMargins(0, 0, 0, 0);
	auto *name = new QLabel(label, w);
	name->setFixedWidth(104);
	l->addWidget(name);
	l->addWidget(field, 1);
	return w;
}

void repolish(QWidget *w)
{
	w->style()->unpolish(w);
	w->style()->polish(w);
}

bool busy(core::Outputs::State s)
{
	return s != core::Outputs::State::Idle && s != core::Outputs::State::Error;
}

} // namespace

VerticalWindow::VerticalWindow(core::Studio &studio, QWidget *parent) : QWidget(parent, Qt::Window), studio_(studio)
{
	setObjectName(QStringLiteral("VerticalWindow"));
	setAttribute(Qt::WA_StyledBackground);
	setWindowTitle(QStringLiteral("Vertical Canvas 9:16"));
	setStyleSheet(QString::fromLatin1(kStyleSheet));
	resize(1180, 860);

	auto *root = new QHBoxLayout(this);
	root->setContentsMargins(20, 18, 20, 18);
	root->setSpacing(22);

	// ================= 왼쪽: 휴대폰 미리보기 =================
	auto *left = new QVBoxLayout();
	left->setSpacing(10);
	auto *badges = new QHBoxLayout();
	auto *badge = new QLabel(QStringLiteral("9:16  VERTICAL"), this);
	badge->setObjectName(QStringLiteral("VBadge"));
	badges->addWidget(badge);
	liveBadge_ = new QLabel(this);
	liveBadge_->setObjectName(QStringLiteral("VLive"));
	badges->addWidget(liveBadge_);
	badges->addStretch(1);
	left->addLayout(badges);
	auto *phone = new QFrame(this);
	phone->setObjectName(QStringLiteral("VPhone"));
	auto *pl = new QVBoxLayout(phone);
	pl->setContentsMargins(10, 14, 10, 14);
	display_ = new DisplayWidget(core::VideoMonitor::Mode::Source, phone);
	display_->setFixedSize(378, 672);
	display_->monitor().setCanvasSize(core::VerticalCanvas::kWidth, core::VerticalCanvas::kHeight);
	display_->monitor().setSource(studio_.vertical().source());
	pl->addWidget(display_);
	left->addWidget(phone, 0, Qt::AlignHCenter);
	guides_ = new QCheckBox(QStringLiteral("Show where the Shorts app covers the picture"), this);
	guides_->setToolTip(QStringLiteral("Pink areas: YouTube puts its buttons, title and chat box there on phones.\n"
					   "Only shown here, never streamed."));
	guides_->setChecked(true);
	display_->monitor().setShortsGuides(true);
	connect(guides_, &QCheckBox::toggled, this, [this](bool on) { display_->monitor().setShortsGuides(on); });
	left->addWidget(guides_);
	left->addStretch(1);
	root->addLayout(left);

	// ================= 오른쪽: 설정 =================
	auto *scroll = new QScrollArea(this);
	scroll->setWidgetResizable(true);
	scroll->setFrameShape(QFrame::NoFrame);
	scroll->setStyleSheet(QStringLiteral("QScrollArea { background: transparent; } QScrollArea > QWidget > QWidget { background: transparent; }"));
	auto *panel = new QWidget(scroll);
	auto *rl = new QVBoxLayout(panel);
	rl->setContentsMargins(0, 0, 8, 0);
	rl->setSpacing(8);
	scroll->setWidget(panel);
	root->addWidget(scroll, 1);

	auto *head = new QHBoxLayout();
	auto *titles = new QVBoxLayout();
	auto *title = new QLabel(QStringLiteral("Vertical Canvas"), panel);
	title->setObjectName(QStringLiteral("VTitle"));
	titles->addWidget(title);
	auto *sub = new QLabel(QStringLiteral("A separate 9:16 screen for YouTube Shorts, TikTok and Reels,\nstreamed at the same time as the landscape program."), panel);
	sub->setObjectName(QStringLiteral("VSub"));
	titles->addWidget(sub);
	head->addLayout(titles, 1);
	toggle_ = new QPushButton(QStringLiteral("OFF"), panel);
	toggle_->setObjectName(QStringLiteral("VToggle"));
	toggle_->setCheckable(true);
	toggle_->setCursor(Qt::PointingHandCursor);
	toggle_->setToolTip(QStringLiteral("On: the vertical screen is drawn all the time (preview, chat).\n"
					   "Choosing 9:16 for a destination turns it on."));
	head->addWidget(toggle_, 0, Qt::AlignTop);
	rl->addLayout(head);
	const int clipAt = rl->count(); // 쇼츠 클립은 머리 바로 아래 (스크롤 없이 보이게)

	// ---- 꾸밈 ----
	rl->addWidget(section(QStringLiteral("Layout"), panel));
	auto *tilesRow = new QHBoxLayout();
	tilesRow->setSpacing(10);
	auto *group = new QButtonGroup(this);
	for (size_t i = 0; i < tiles_.size(); ++i) {
		auto *t = new StyleTile(QString::fromLatin1(kStyles[i].key), QString::fromLatin1(kStyles[i].label), panel);
		t->setToolTip(QString::fromLatin1(kStyles[i].tip));
		group->addButton(t);
		tilesRow->addWidget(t);
		tiles_[i] = t;
		const QString key = QString::fromLatin1(kStyles[i].key);
		connect(t, &QAbstractButton::clicked, this, [this, key]() { pickStyle(key); });
	}
	tilesRow->addStretch(1);
	rl->addLayout(tilesRow);

	// ---- 자리 ----
	rl->addWidget(section(QStringLiteral("Position"), panel));
	zoom_ = new ValueRow(0.3, 3.0, 1.0, 2, true, panel);
	zoomRow_ = row(QStringLiteral("Zoom"), zoom_, panel);
	rl->addWidget(zoomRow_);
	offsetY_ = new ValueRow(-1.0, 1.0, 0.0, 2, true, panel);
	offsetRow_ = row(QStringLiteral("Up / Down"), offsetY_, panel);
	rl->addWidget(offsetRow_);
	panX_ = new ValueRow(-1.0, 1.0, 0.0, 2, true, panel);
	panRow_ = row(QStringLiteral("Left / Right"), panX_, panel);
	rl->addWidget(panRow_);
	split_ = new ValueRow(0.2, 0.8, 0.5, 2, true, panel);
	splitRow_ = row(QStringLiteral("Top Size"), split_, panel);
	rl->addWidget(splitRow_);
	splitInput_ = new QComboBox(panel);
	splitInRow_ = row(QStringLiteral("Bottom Input"), splitInput_, panel);
	rl->addWidget(splitInRow_);
	dim_ = new ValueRow(0.0, 0.9, 0.45, 2, true, panel);
	dimRow_ = row(QStringLiteral("Darken Back"), dim_, panel);
	rl->addWidget(dimRow_);
	cardRow_ = new QWidget(panel);
	{
		auto *cl = new QVBoxLayout(cardRow_);
		cl->setContentsMargins(0, 0, 0, 0);
		radius_ = new ValueRow(0.0, 0.3, 0.06, 2, true, cardRow_);
		cl->addWidget(row(QStringLiteral("Corners"), radius_, cardRow_));
		auto *line = new QWidget(cardRow_);
		auto *ll = new QHBoxLayout(line);
		ll->setContentsMargins(0, 0, 0, 0);
		accent_ = new ColourButton(line);
		accent_->setFixedSize(40, 24);
		ll->addWidget(accent_);
		border_ = new QCheckBox(QStringLiteral("Border"), line);
		ll->addWidget(border_);
		ll->addStretch(1);
		cl->addWidget(row(QStringLiteral("Colour"), line, cardRow_));
	}
	rl->addWidget(cardRow_);

	// ---- 채팅 ----
	rl->addWidget(section(QStringLiteral("Live Chat"), panel));
	chat_ = new QComboBox(panel);
	chat_->setToolTip(QStringLiteral("Show a chat overlay input on the vertical screen too (same design, same comments)"));
	rl->addWidget(row(QStringLiteral("Chat Input"), chat_, panel));
	chatY_ = new ValueRow(0.0, 0.95, 0.62, 2, true, panel);
	rl->addWidget(row(QStringLiteral("Chat Position"), chatY_, panel));
	chatH_ = new ValueRow(0.1, 0.6, 0.26, 2, true, panel);
	rl->addWidget(row(QStringLiteral("Chat Height"), chatH_, panel));
	chatScale_ = new ValueRow(0.6, 2.0, 1.3, 2, true, panel);
	rl->addWidget(row(QStringLiteral("Chat Size"), chatScale_, panel));
	chatHint_ = hint(QStringLiteral("No chat input yet. Add one with Add Input → Chat (YouTube live URL), then pick it here."), panel);
	rl->addWidget(chatHint_);

	// ---- 목적지 ----
	rl->addWidget(section(QStringLiteral("Stream To"), panel));
	auto *destCard = new QFrame(panel);
	destCard->setObjectName(QStringLiteral("VCard"));
	auto *dl = new QVBoxLayout(destCard);
	dl->setContentsMargins(12, 10, 12, 10);
	destList_ = new QVBoxLayout();
	destList_->setSpacing(6);
	dl->addLayout(destList_);
	rl->addWidget(destCard);
	rl->addWidget(hint(QStringLiteral("The Stream button starts only the 16:9 destinations, and the 9:16 button only the Shorts "
					  "destinations, so each can go live on its own (Stream ▾ › Start Landscape + Shorts for both). "
					  "Keep your YouTube destination on 16:9 and add a SECOND destination for Shorts with its own stream key "
					  "(YouTube Studio vertical / encoder key, or a separate live stream). One stream key can carry only one picture."),
			   panel));
	auto *actions = new QHBoxLayout();
	auto *addShorts = new QPushButton(QStringLiteral("+  Add YouTube Shorts Destination"), panel);
	addShorts->setObjectName(QStringLiteral("VShorts"));
	addShorts->setCursor(Qt::PointingHandCursor);
	connect(addShorts, &QPushButton::clicked, this, [this]() {
		if (!studio_.vertical().enabled())
			toggle_->setChecked(true);
		emit addShortsRequested();
	});
	actions->addWidget(addShorts);
	auto *setup = new QPushButton(QStringLiteral("Streaming Settings…"), panel);
	setup->setObjectName(QStringLiteral("VAction"));
	setup->setCursor(Qt::PointingHandCursor);
	connect(setup, &QPushButton::clicked, this, &VerticalWindow::streamSettingsRequested);
	actions->addWidget(setup);
	actions->addStretch(1);
	rl->addLayout(actions);

	// ---- 쇼츠 클립 (D-117): 켜 두면 세로 화면 최근 N초를 메모리에 두고, Save Clip을 누를 때만 파일로 ----
	rl->insertWidget(clipAt, section(QStringLiteral("Shorts Clips"), panel));
	auto *clipCard = new QFrame(panel);
	clipCard->setObjectName(QStringLiteral("VCard"));
	auto *cl2 = new QVBoxLayout(clipCard);
	cl2->setContentsMargins(12, 10, 12, 10);
	cl2->setSpacing(8);
	auto *clipRow = new QHBoxLayout();
	clipToggle_ = new QPushButton(QStringLiteral("Clip Buffer OFF"), clipCard);
	clipToggle_->setObjectName(QStringLiteral("VAction"));
	clipToggle_->setCheckable(true);
	clipToggle_->setCursor(Qt::PointingHandCursor);
	clipToggle_->setToolTip(QStringLiteral("Keep the last seconds of the 9:16 screen in memory so you can save a clip"));
	clipRow->addWidget(clipToggle_);
	clipLength_ = new QComboBox(clipCard);
	for (int s : {15, 30, 45, 60, 90})
		clipLength_->addItem(QStringLiteral("Last %1 s").arg(s), s);
	{
		const int want = QSettings().value(QStringLiteral("shortsClip/seconds"), 30).toInt();
		const int at = clipLength_->findData(want);
		clipLength_->setCurrentIndex(at >= 0 ? at : 1);
		studio_.outputs().setClipSeconds(clipLength_->currentData().toInt());
	}
	clipRow->addWidget(clipLength_);
	clipSave_ = new QPushButton(QStringLiteral("✂  Save Clip"), clipCard);
	clipSave_->setObjectName(QStringLiteral("VShorts"));
	clipSave_->setCursor(Qt::PointingHandCursor);
	clipSave_->setToolTip(QStringLiteral("Save what just happened on the 9:16 screen as an MP4 (web control: SaveShortsClip)"));
	clipRow->addWidget(clipSave_);
	clipRow->addStretch(1);
	auto *openFolder = new QPushButton(QStringLiteral("Open Folder"), clipCard);
	openFolder->setObjectName(QStringLiteral("VAction"));
	openFolder->setCursor(Qt::PointingHandCursor);
	clipRow->addWidget(openFolder);
	cl2->addLayout(clipRow);
	clipState_ = new QLabel(clipCard);
	clipState_->setWordWrap(true);
	clipState_->setStyleSheet(QStringLiteral("color:#a8a8b8;"));
	cl2->addWidget(clipState_);
	rl->insertWidget(clipAt + 1, clipCard);
	clipCard->setToolTip(QStringLiteral("Nothing is saved on its own: turn on the Clip Buffer, and press Save Clip right after a good moment.\n"
					    "The clip is the 9:16 screen at 1080x1920 with the program sound, ready to upload as a Short.\n"
					    "Works with or without streaming."));
	connect(clipToggle_, &QPushButton::toggled, this, [this](bool on) {
		if (loading_)
			return;
		core::Outputs &out = studio_.outputs();
		if (on) {
			if (!studio_.vertical().enabled())
				toggle_->setChecked(true); // 세로 화면이 꺼져 있으면 켠다
			std::string error;
			if (!out.startClipBuffer(clipLength_->currentData().toInt(), error))
				QMessageBox::warning(this, QStringLiteral("Shorts Clips"), QString::fromStdString(error));
		} else {
			out.stopClipBuffer();
		}
		refreshClip();
	});
	connect(clipLength_, &QComboBox::currentIndexChanged, this, [this](int) {
		const int s = clipLength_->currentData().toInt();
		QSettings().setValue(QStringLiteral("shortsClip/seconds"), s);
		core::Outputs &out = studio_.outputs();
		out.setClipSeconds(s);
		if (out.clipStatus().active) { // 길이를 바꾸면 버퍼를 새로 (이전 내용은 버린다)
			out.stopClipBuffer();
			std::string error;
			if (!out.startClipBuffer(s, error))
				QMessageBox::warning(this, QStringLiteral("Shorts Clips"), QString::fromStdString(error));
		}
		refreshClip();
	});
	connect(clipSave_, &QPushButton::clicked, this, &VerticalWindow::saveClip);
	connect(openFolder, &QPushButton::clicked, this, [this]() {
		const QString dir = QString::fromStdString(studio_.outputs().clipFolder());
		QDir().mkpath(dir);
		QDesktopServices::openUrl(QUrl::fromLocalFile(dir));
	});
	rl->addStretch(1);

	// ---- 연결 ----
	connect(toggle_, &QPushButton::toggled, this, [this](bool on) {
		toggle_->setText(on ? QStringLiteral("ON") : QStringLiteral("OFF"));
		if (loading_)
			return;
		studio_.vertical().setEnabled(on);
		refresh();
		emit changed();
	});
	for (ValueRow *v : {zoom_, offsetY_, panX_, split_, dim_, radius_, chatY_, chatH_, chatScale_})
		connect(v, &ValueRow::edited, this, [this](double) { apply(); });
	connect(splitInput_, &QComboBox::currentIndexChanged, this, [this](int) { apply(); });
	connect(chat_, &QComboBox::currentIndexChanged, this, [this](int) { apply(); });
	connect(border_, &QCheckBox::toggled, this, [this](bool) { apply(); });
	connect(accent_, &ColourButton::edited, this, [this](const QColor &) { apply(); });

	load();
	refresh();
}

QImage VerticalWindow::snapshot()
{
	QImage img = grab().toImage().convertToFormat(QImage::Format_ARGB32);
	const QSize sz = display_->size();
	const std::vector<uint8_t> rgba = core::picture::grab(studio_.vertical().source(), uint32_t(sz.width()), uint32_t(sz.height()));
	if (!rgba.empty()) {
		const QImage pv(rgba.data(), sz.width(), sz.height(), sz.width() * 4, QImage::Format_RGBA8888);
		QPainter p(&img);
		const QPoint at = display_->mapTo(this, QPoint(0, 0)) * img.devicePixelRatio();
		p.drawImage(QRect(at, sz * img.devicePixelRatio()), pv);
	}
	return img;
}

void VerticalWindow::load()
{
	loading_ = true;
	const VerticalLayout &l = studio_.vertical().layout();
	shown_ = l;
	toggle_->setChecked(studio_.vertical().enabled());
	toggle_->setText(toggle_->isChecked() ? QStringLiteral("ON") : QStringLiteral("OFF"));
	for (size_t i = 0; i < tiles_.size(); ++i)
		tiles_[i]->setChecked(l.style == kStyles[i].key);
	zoom_->setValue(l.zoom);
	offsetY_->setValue(l.offsetY);
	panX_->setValue(l.panX);
	split_->setValue(l.splitRatio);
	dim_->setValue(l.bgDim);
	radius_->setValue(l.radius);
	accent_->setColour(QColor::fromRgb(QRgb(l.accent)));
	border_->setChecked(l.border);
	chatY_->setValue(l.chatY);
	chatH_->setValue(l.chatH);
	chatScale_->setValue(l.chatScale);
	inputsKey_.clear();
	fillInputs();
	loading_ = false;
	updateVisibility();
}

void VerticalWindow::apply()
{
	if (loading_)
		return;
	VerticalLayout l = studio_.vertical().layout();
	l.zoom = float(zoom_->value());
	l.offsetY = float(offsetY_->value());
	l.panX = float(panX_->value());
	l.splitRatio = float(split_->value());
	l.splitInput = splitInput_->currentData().toInt();
	l.bgDim = float(dim_->value());
	l.radius = float(radius_->value());
	l.accent = accent_->colour().rgb() & 0xFFFFFF;
	l.border = border_->isChecked();
	l.chatInput = chat_->currentData().toInt();
	l.chatY = float(chatY_->value());
	l.chatH = float(chatH_->value());
	l.chatScale = float(chatScale_->value());
	if (l == studio_.vertical().layout())
		return;
	studio_.vertical().setLayout(l);
	shown_ = l;
	updateVisibility();
	emit changed();
}

void VerticalWindow::pickStyle(const QString &style)
{
	// 꾸밈을 바꾸면 자리 값은 그 꾸밈의 기본으로 (채팅 · 아래 입력 · 색은 그대로)
	const VerticalLayout old = studio_.vertical().layout();
	VerticalLayout l = VerticalLayout::preset(style.toStdString());
	l.chatInput = old.chatInput;
	l.splitInput = old.splitInput;
	l.accent = old.accent;
	l.bgDim = old.bgDim;
	l.chatScale = old.chatScale;
	studio_.vertical().setLayout(l);
	load();
	emit changed();
}

void VerticalWindow::updateVisibility()
{
	const std::string &s = studio_.vertical().layout().style;
	offsetRow_->setVisible(s != "split");
	panRow_->setVisible(s == "crop" || s == "split");
	splitRow_->setVisible(s == "split");
	splitInRow_->setVisible(s == "split");
	dimRow_->setVisible(s != "crop");
	cardRow_->setVisible(s == "card");
	const bool chatOn = chat_->currentData().toInt() > 0;
	chatY_->parentWidget()->setVisible(chatOn);
	chatH_->parentWidget()->setVisible(chatOn);
	chatScale_->parentWidget()->setVisible(chatOn);
}

void VerticalWindow::fillInputs()
{
	// 입력 목록이 그대로면 다시 채우지 않는다 (고르는 중 목록이 닫히지 않게)
	QString key;
	std::vector<std::pair<int, QString>> videos, chats;
	for (const auto &in : studio_.inputs()) {
		const QString name = QStringLiteral("%1  %2").arg(in->number()).arg(QString::fromStdString(in->name()));
		std::string id;
		if (in->kind() == core::Input::Kind::Browser && core::chat_overlay::parse(in->userUrl(), id))
			chats.emplace_back(in->number(), name);
		else if (in->hasVideo())
			videos.emplace_back(in->number(), name);
		key += name + QLatin1Char('\n');
	}
	if (key == inputsKey_)
		return;
	inputsKey_ = key;
	const VerticalLayout &l = studio_.vertical().layout();
	const bool was = loading_;
	loading_ = true;
	splitInput_->clear();
	splitInput_->addItem(QStringLiteral("(blurred program)"), 0);
	for (const auto &[n, name] : videos)
		splitInput_->addItem(name, n);
	splitInput_->setCurrentIndex(std::max(0, splitInput_->findData(l.splitInput)));
	chat_->clear();
	chat_->addItem(QStringLiteral("None"), 0);
	for (const auto &[n, name] : chats)
		chat_->addItem(name, n);
	chat_->setCurrentIndex(std::max(0, chat_->findData(l.chatInput)));
	chatHint_->setVisible(chats.empty());
	loading_ = was;
}

void VerticalWindow::fillDestinations()
{
	core::Outputs &out = studio_.outputs();
	QString key;
	for (const auto &c : out.channels())
		key += QString::fromStdString(c.id + c.name + c.canvas) + QString::number(c.slot) + QLatin1Char('\n');
	if (key != destKey_) {
		destKey_ = key;
		while (QLayoutItem *it = destList_->takeAt(0)) {
			delete it->widget();
			delete it;
		}
		if (out.channels().empty())
			destList_->addWidget(hint(QStringLiteral("No destinations yet. Open Streaming Settings to add one."), this));
		std::vector<const core::Outputs::Channel *> list;
		for (const auto &c : out.channels())
			list.push_back(&c);
		std::sort(list.begin(), list.end(), [](auto *a, auto *b) { return a->slot < b->slot; });
		for (const core::Outputs::Channel *c : list) {
			auto *line = new QWidget(this);
			auto *ll = new QHBoxLayout(line);
			ll->setContentsMargins(0, 0, 0, 0);
			auto *name = new QLabel(QStringLiteral("%1   %2").arg(c->slot + 1).arg(QString::fromStdString(c->name)), line);
			name->setObjectName(QStringLiteral("VDestName"));
			ll->addWidget(name);
			auto *state = new QLabel(line);
			state->setObjectName(QStringLiteral("VDestState"));
			state->setProperty("channel", QString::fromStdString(c->id));
			ll->addWidget(state, 1);
			auto *seg = new QButtonGroup(line);
			const std::string id = c->id;
			const bool vertical = c->canvas == "vertical";
			for (int k = 0; k < 2; ++k) {
				auto *b = new QPushButton(k == 0 ? QStringLiteral("16:9 Landscape") : QStringLiteral("9:16 Vertical"), line);
				b->setObjectName(QStringLiteral("VSeg"));
				b->setProperty("seg", k == 0 ? QStringLiteral("l") : QStringLiteral("r"));
				b->setCheckable(true);
				b->setChecked(vertical == (k == 1));
				b->setCursor(Qt::PointingHandCursor);
				seg->addButton(b);
				ll->addWidget(b);
				connect(b, &QPushButton::clicked, this, [this, id, k]() {
					core::Outputs &o = studio_.outputs();
					const core::Outputs::Channel *ch = o.channel(id);
					if (!ch)
						return;
					core::Outputs::Channel next = *ch;
					next.canvas = k == 1 ? "vertical" : "main";
					if (next.canvas == ch->canvas)
						return;
					// 가로 방송 목적지를 세로로 바꾸면 그 키의 방송 전체가 세로가 된다: 쇼츠는 따로 목적지를 추가하도록 묻는다
					if (k == 1 && ch->preset != "ytshorts") {
						QMessageBox box(QMessageBox::Warning, windowTitle(),
								QStringLiteral("Destination %1 (%2) is your landscape stream.\n\n"
									       "Switching it to 9:16 sends ONLY the vertical screen with this stream key, "
									       "so the landscape broadcast becomes vertical.\n\n"
									       "For Shorts, keep this one on 16:9 and add a separate Shorts destination "
									       "with the vertical stream key.")
									.arg(ch->slot + 1)
									.arg(QString::fromStdString(ch->name)),
								QMessageBox::NoButton, this);
						QPushButton *add = box.addButton(QStringLiteral("Add Shorts Destination"), QMessageBox::AcceptRole);
						QPushButton *anyway = box.addButton(QStringLiteral("Switch to 9:16 Anyway"), QMessageBox::DestructiveRole);
						box.addButton(QMessageBox::Cancel);
						box.setDefaultButton(add);
						box.exec();
						if (box.clickedButton() == add)
							QTimer::singleShot(0, this, [this]() { emit addShortsRequested(); });
						if (box.clickedButton() != anyway) {
							destKey_.clear();
							QTimer::singleShot(0, this, [this]() { fillDestinations(); }); // 눌린 단추 되돌리기
							return;
						}
					}
					if (!o.updateChannel(next)) {
						QMessageBox::information(this, windowTitle(), QStringLiteral("This destination is streaming. Stop it first, then change the screen."));
						destKey_.clear();
						fillDestinations();
						return;
					}
					if (k == 1 && !studio_.vertical().enabled())
						toggle_->setChecked(true); // 세로로 보내려면 세로 화면이 켜져 있어야
					destKey_.clear();
					fillDestinations();
					emit destinationsChanged();
				});
			}
			destList_->addWidget(line);
		}
	}
	// 상태 글자만 새로
	for (int i = 0; i < destList_->count(); ++i) {
		QWidget *line = destList_->itemAt(i)->widget();
		if (!line)
			continue;
		for (QLabel *l : line->findChildren<QLabel *>(QStringLiteral("VDestState"))) {
			const std::string id = l->property("channel").toString().toStdString();
			const auto st = out.status(id);
			QString text = QString::fromUtf8(core::Outputs::stateText(st.state));
			if (st.state == core::Outputs::State::Live && st.weak)
				text = QStringLiteral("Weak Signal");
			l->setText(QStringLiteral("  ·  %1").arg(text));
		}
	}
}

void VerticalWindow::refresh()
{
	if (!(studio_.vertical().layout() == shown_))
		load(); // 다른 프로젝트를 열었음
	fillInputs();
	fillDestinations();
	core::Outputs &out = studio_.outputs();
	int verticalLive = 0, verticalAll = 0;
	bool weak = false;
	for (const auto &c : out.channels()) {
		if (c.canvas != "vertical")
			continue;
		++verticalAll;
		const auto st = out.status(c.id);
		if (busy(st.state)) {
			++verticalLive;
			weak = weak || st.weak || st.state == core::Outputs::State::Reconnecting;
		}
	}
	QString tone, text;
	if (verticalLive > 0) {
		tone = weak ? QStringLiteral("weak") : QStringLiteral("live");
		text = QStringLiteral("●  LIVE  %1").arg(verticalLive);
	} else if (studio_.vertical().enabled()) {
		tone = QStringLiteral("on");
		text = verticalAll ? QStringLiteral("READY  ·  %1 vertical destination%2").arg(verticalAll).arg(verticalAll > 1 ? "s" : "")
				   : QStringLiteral("ON  ·  no vertical destination yet");
	} else {
		text = QStringLiteral("OFF");
	}
	if (liveBadge_->text() != text || liveBadge_->property("tone").toString() != tone) {
		liveBadge_->setText(text);
		liveBadge_->setProperty("tone", tone);
		repolish(liveBadge_);
	}
	if (toggle_->isChecked() != studio_.vertical().enabled()) {
		loading_ = true;
		toggle_->setChecked(studio_.vertical().enabled());
		loading_ = false;
	}
	refreshClip();
}

void VerticalWindow::saveClip()
{
	std::string error;
	if (!studio_.outputs().saveClip(error)) {
		QMessageBox::information(this, QStringLiteral("Shorts Clips"), QString::fromStdString(error));
		return;
	}
	refreshClip();
	// 저장은 몇백 ms (먹싱 스레드). 끝나면 글자를 바꾼다
	for (int ms : {300, 800, 1500, 3000})
		QTimer::singleShot(ms, this, &VerticalWindow::refreshClip);
}

void VerticalWindow::refreshClip()
{
	const core::Outputs::ClipStatus st = studio_.outputs().clipStatus();
	if (clipToggle_->isChecked() != st.active) {
		loading_ = true;
		clipToggle_->setChecked(st.active);
		loading_ = false;
	}
	if (st.active && clipLength_->currentData().toInt() != st.seconds) { // 웹 컨트롤 등 다른 곳에서 켰음
		const int at = clipLength_->findData(st.seconds);
		if (at >= 0) {
			const QSignalBlocker block(clipLength_);
			clipLength_->setCurrentIndex(at);
		}
	}
	clipToggle_->setText(st.active ?QStringLiteral("● Clip Buffer ON") : QStringLiteral("Clip Buffer OFF"));
	clipToggle_->setStyleSheet(st.active ? QStringLiteral("QPushButton{background:#1f6f3a;border-color:#2fa85a;}") : QString());
	clipSave_->setEnabled(st.active && !st.saving);
	clipSave_->setText(st.saving ? QStringLiteral("Saving…") : QStringLiteral("✂  Save Clip"));
	QString text;
	if (!st.active) {
		text = QStringLiteral("Off — nothing is kept. Turn it on, then press Save Clip right after a good moment.");
	} else {
		const int have = int((int64_t(os_gettime_ns()) - st.startedNs) / 1000000000);
		text = have < st.seconds ? QStringLiteral("Keeping the 9:16 screen · %1 of %2 s ready").arg(have).arg(st.seconds)
					 : QStringLiteral("Keeping the last %1 s of the 9:16 screen").arg(st.seconds);
	}
	if (!st.lastPath.empty())
		text += QStringLiteral("<br><span style='color:#7fe0a0'>Saved %1 clip%2 · last: %3</span>")
				.arg(st.saved)
				.arg(st.saved > 1 ? "s" : "")
				.arg(QFileInfo(QString::fromStdString(st.lastPath)).fileName().toHtmlEscaped());
	clipState_->setText(text);
	clipSavedSeen_ = st.saved;
}

} // namespace goyo::ui
