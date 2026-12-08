// SPDX-License-Identifier: GPL-2.0-or-later
#include "ui/TitleDesigner.h"

#include "ui/VmixWidgets.h"

#include <QGroupBox>
#include <QGridLayout>
#include <QElapsedTimer>
#include <QButtonGroup>
#include <QCheckBox>
#include <QComboBox>
#include <QFileDialog>
#include <QFileInfo>
#include <QFontComboBox>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMessageBox>
#include <QMouseEvent>
#include <QPainter>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QShortcut>
#include <QSpinBox>
#include <QStandardPaths>
#include <QTimer>
#include <QVBoxLayout>

#include <algorithm>
#include <array>
#include <cmath>

namespace goyo::ui {

namespace titles = core::titles;
using Object = titles::Object;

namespace {

constexpr double kHandle = 5, kSnap = 8; // 화면 픽셀
constexpr double kMinSize = 4;           // 디자인 픽셀

void drawChecker(QPainter &p, QSize size, int cell)
{
	for (int y = 0; y < size.height(); y += cell)
		for (int x = 0; x < size.width(); x += cell)
			p.fillRect(x, y, cell, cell, ((x + y) / cell) % 2 ? QColor(0x8c8c8c) : QColor(0x767676));
}

QColor toQColor(uint32_t abgr)
{
	return QColor(int(abgr & 0xFF), int((abgr >> 8) & 0xFF), int((abgr >> 16) & 0xFF));
}

// 투명도(위 8비트)는 그대로 두고 색만 바꾼다
uint32_t withColour(uint32_t abgr, const QColor &c)
{
	return (abgr & 0xFF000000u) | (uint32_t(c.blue()) << 16) | (uint32_t(c.green()) << 8) | uint32_t(c.red());
}

} // namespace

QPixmap titlePixmap(const titles::Design &design, QSize size)
{
	QPixmap pm(size);
	QPainter p(&pm);
	drawChecker(p, size, std::max(6, size.width() / 20));
	titles::ImageCache images;
	titles::paint(p, design, size, images);
	return pm;
}

QWidget *titleFieldEdit(bool multiline, const QString &text, std::function<void(const QString &)> edited, QWidget *parent)
{
	if (multiline) {
		auto *e = new QPlainTextEdit(text, parent);
		e->setFixedHeight(54);
		e->setTabChangesFocus(true);
		QObject::connect(e, &QPlainTextEdit::textChanged, e, [e, edited]() { edited(e->toPlainText()); });
		return e;
	}
	auto *e = new QLineEdit(text, parent);
	QObject::connect(e, &QLineEdit::textChanged, e, edited);
	return e;
}

MotionEdit::MotionEdit(titles::Phase phase, bool withDelay, QWidget *parent) : QWidget(parent)
{
	const bool in = phase == titles::Phase::In;
	auto *l = new QHBoxLayout(this);
	l->setContentsMargins(0, 0, 0, 0);
	l->setSpacing(4);
	move_ = new QComboBox(this);
	const QString way = in ? QStringLiteral("From %1") : QStringLiteral("To %1");
	move_->addItems({QStringLiteral("None"), QStringLiteral("Fade"), way.arg(QStringLiteral("Left")), way.arg(QStringLiteral("Right")),
			 way.arg(QStringLiteral("Top")), way.arg(QStringLiteral("Bottom")), QStringLiteral("Wipe"), QStringLiteral("Zoom")});
	const auto spin = [this, withDelay](int lo, const QString &tip) {
		auto *s = new QSpinBox(this);
		s->setRange(lo, 10000);
		s->setSingleStep(100);
		s->setSuffix(QStringLiteral(" ms"));
		s->setFixedWidth(withDelay ? 88 : 104);
		s->setToolTip(tip);
		connect(s, &QSpinBox::valueChanged, this, &MotionEdit::edited);
		return s;
	};
	ms_ = spin(1, QStringLiteral("Duration"));
	l->addWidget(move_, 1);
	l->addWidget(ms_);
	if (withDelay) {
		delay_ = spin(0, QStringLiteral("Delay before it starts"));
		l->addWidget(delay_);
	}
	connect(move_, &QComboBox::currentIndexChanged, this, [this](int i) {
		ms_->setEnabled(i > 0);
		if (delay_)
			delay_->setEnabled(i > 0);
		emit edited();
	});
	setMotion({});
}

void MotionEdit::setMotion(const titles::Motion &m)
{
	const QSignalBlocker a(this);
	move_->setCurrentIndex(int(m.move));
	ms_->setValue(m.ms);
	ms_->setEnabled(m.move != titles::Move::None);
	if (delay_) {
		delay_->setValue(m.delayMs);
		delay_->setEnabled(m.move != titles::Move::None);
	}
}

titles::Motion MotionEdit::motion() const
{
	return {titles::Move(move_->currentIndex()), ms_->value(), delay_ ? delay_->value() : 0};
}

// ---------------------------------------------------------------- 화면

DesignCanvas::DesignCanvas(titles::Design &design, QWidget *parent) : QWidget(parent), design_(design)
{
	setFixedSize(800, 450);
	setFocusPolicy(Qt::StrongFocus);
	setMouseTracking(true);
}

void DesignCanvas::setPlayback(std::optional<titles::Playback> playback)
{
	playback_ = playback;
	update();
}

void DesignCanvas::select(int index)
{
	if (index >= int(design_.objects.size()))
		index = -1;
	const bool same = index == selected_;
	selected_ = index;
	update();
	if (!same)
		emit selectionChanged(index);
}

QRectF DesignCanvas::box(int index) const
{
	const Object &o = design_.objects[size_t(index)];
	return QRectF(o.x * scale(), o.y * scale(), o.w * scale(), o.h * scale());
}

int DesignCanvas::edgeAt(QPointF p) const
{
	if (selected_ < 0)
		return None;
	const QRectF r = box(selected_);
	const double m = kHandle + 2;
	if (!r.adjusted(-m, -m, m, m).contains(p))
		return None;
	// 작은 물체도 옮길 수 있게, 안쪽은 크기의 1/4까지만 손잡이로 본다
	const double ix = std::min(m, r.width() / 4), iy = std::min(m, r.height() / 4);
	int e = None;
	if (p.x() <= r.left() + ix)
		e |= Left;
	else if (p.x() >= r.right() - ix)
		e |= Right;
	if (p.y() <= r.top() + iy)
		e |= Top;
	else if (p.y() >= r.bottom() - iy)
		e |= Bottom;
	return e;
}

int DesignCanvas::objectAt(QPointF p) const
{
	for (int i = int(design_.objects.size()) - 1; i >= 0; --i)
		if (box(i).adjusted(-2, -2, 2, 2).contains(p))
			return i;
	return -1;
}

void DesignCanvas::paintEvent(QPaintEvent *)
{
	QPainter p(this);
	drawChecker(p, size(), 20);
	titles::paint(p, design_, size(), images_, playback_ ? &*playback_ : nullptr);
	if (playback_)
		return;
	p.setRenderHint(QPainter::Antialiasing, false);
	p.setPen(QPen(QColor(0xff3060), 1));
	if (guideX_)
		p.drawLine(width() / 2, 0, width() / 2, height());
	if (guideY_)
		p.drawLine(0, height() / 2, width(), height() / 2);
	if (selected_ < 0)
		return;
	const QRectF r = box(selected_);
	p.setPen(QPen(QColor(0x0b84ff), 1));
	p.setBrush(Qt::NoBrush);
	p.drawRect(r);
	p.setBrush(Qt::white);
	for (const double x : {r.left(), r.center().x(), r.right()})
		for (const double y : {r.top(), r.center().y(), r.bottom()})
			if (QPointF(x, y) != r.center())
				p.drawRect(QRectF(x - kHandle + 1, y - kHandle + 1, kHandle * 2 - 2, kHandle * 2 - 2));
}

void DesignCanvas::mousePressEvent(QMouseEvent *e)
{
	if (e->button() != Qt::LeftButton)
		return;
	edge_ = edgeAt(e->position());
	if (edge_ == None) {
		// 고른 물체 안을 누르면 위에 다른 것이 있어도 그대로 끈다. 아니면 맨 앞의 물체를 고른다
		const int hit = objectAt(e->position());
		if (selected_ < 0 || hit < 0 || !box(selected_).contains(e->position()))
			select(hit);
	}
	dragging_ = selected_ >= 0;
	moved_ = false;
	from_ = e->position();
	if (dragging_)
		start_ = design_.objects[size_t(selected_)];
}

void DesignCanvas::mouseMoveEvent(QMouseEvent *e)
{
	if (dragging_) {
		if (moved_ || (e->position() - from_).manhattanLength() >= 3) {
			moved_ = true;
			drag(e->position());
		}
		return;
	}
	const int edge = edgeAt(e->position());
	setCursor(edge == (Left | Top) || edge == (Right | Bottom)   ? Qt::SizeFDiagCursor
		  : edge == (Right | Top) || edge == (Left | Bottom) ? Qt::SizeBDiagCursor
		  : edge & (Left | Right)                            ? Qt::SizeHorCursor
		  : edge & (Top | Bottom)                            ? Qt::SizeVerCursor
		  : objectAt(e->position()) >= 0                     ? Qt::SizeAllCursor
								     : Qt::ArrowCursor);
}

void DesignCanvas::drag(QPointF p)
{
	Object &o = design_.objects[size_t(selected_)];
	const double dx = (p.x() - from_.x()) / scale(), dy = (p.y() - from_.y()) / scale(), snap = kSnap / scale();
	guideX_ = guideY_ = false;
	if (edge_ == None) {
		// 가운데와 가장자리에 붙인다
		const auto place = [snap](double v, double size, double full, bool &guide) {
			if (std::abs(v + size / 2 - full / 2) < snap) {
				guide = true;
				return std::round((full - size) / 2);
			}
			if (std::abs(v) < snap)
				return 0.0;
			if (std::abs(v + size - full) < snap)
				return full - size;
			return std::round(v);
		};
		o.x = place(start_.x + dx, o.w, titles::kDesignWidth, guideX_);
		o.y = place(start_.y + dy, o.h, titles::kDesignHeight, guideY_);
	} else {
		if (edge_ & Left) {
			o.x = std::round(std::min(start_.x + dx, start_.x + start_.w - kMinSize));
			o.w = start_.x + start_.w - o.x;
		} else if (edge_ & Right) {
			o.w = std::round(std::max(kMinSize, start_.w + dx));
		}
		if (edge_ & Top) {
			o.y = std::round(std::min(start_.y + dy, start_.y + start_.h - kMinSize));
			o.h = start_.y + start_.h - o.y;
		} else if (edge_ & Bottom) {
			o.h = std::round(std::max(kMinSize, start_.h + dy));
		}
	}
	update();
	emit edited();
}

void DesignCanvas::mouseReleaseEvent(QMouseEvent *e)
{
	if (e->button() != Qt::LeftButton)
		return;
	// 끌지 않고 눌렀다 떼면 그 자리의 맨 앞 물체를 고른다
	if (dragging_ && !moved_ && edge_ == None)
		select(objectAt(e->position()));
	dragging_ = false;
	guideX_ = guideY_ = false;
	update();
}

void DesignCanvas::mouseDoubleClickEvent(QMouseEvent *e)
{
	mousePressEvent(e);
	dragging_ = false;
	if (selected_ >= 0 && design_.objects[size_t(selected_)].type == Object::Type::Text)
		emit textRequested();
}

void DesignCanvas::keyPressEvent(QKeyEvent *e)
{
	if (selected_ < 0) {
		QWidget::keyPressEvent(e);
		return;
	}
	Object &o = design_.objects[size_t(selected_)];
	const double step = e->modifiers() & Qt::ShiftModifier ? 10 : 1;
	switch (e->key()) {
	case Qt::Key_Left: o.x -= step; break;
	case Qt::Key_Right: o.x += step; break;
	case Qt::Key_Up: o.y -= step; break;
	case Qt::Key_Down: o.y += step; break;
	case Qt::Key_Delete:
	case Qt::Key_Backspace: emit removeRequested(); return;
	default: QWidget::keyPressEvent(e); return;
	}
	update();
	emit edited();
}

// ---------------------------------------------------------------- 창

TitleDesigner::TitleDesigner(const titles::Design &design, Mode mode, QWidget *parent) : QDialog(parent), design_(design), mode_(mode)
{
	setWindowTitle(QStringLiteral("Title Designer"));
	setProperty("light", true);
	history_.push_back(design_);
	const auto button = [this](const QString &text, const QString &tip = {}) {
		auto *b = new QPushButton(text, this);
		b->setAutoDefault(false);
		b->setToolTip(tip);
		return b;
	};
	auto *root = new QHBoxLayout(this);
	root->setContentsMargins(14, 12, 14, 12);
	root->setSpacing(14);

	// ---- 왼쪽: 넣기 단추, 화면 ----
	auto *left = new QVBoxLayout();
	auto *tools = new QHBoxLayout();
	auto *addText = button(QStringLiteral("Add Text"));
	auto *addBox = button(QStringLiteral("Add Rectangle"));
	auto *addImage = button(QStringLiteral("Add Image"));
	undo_ = button(QStringLiteral("Undo"));
	copy_ = button(QStringLiteral("Duplicate"));
	remove_ = button(QStringLiteral("Remove"));
	for (QPushButton *b : {addText, addBox, addImage})
		tools->addWidget(b);
	tools->addStretch(1);
	for (QPushButton *b : {undo_, copy_, remove_})
		tools->addWidget(b);
	left->addLayout(tools);
	canvas_ = new DesignCanvas(design_, this);
	left->addWidget(canvas_);
	auto *hint = new QLabel(QStringLiteral("Drag to move, drag the handles to resize. Double click text to edit it."), this);
	hint->setObjectName(QStringLiteral("VHint"));
	left->addWidget(hint);
	left->addSpacing(6);
	left->addWidget(buildAnimation());
	left->addStretch(1);
	root->addLayout(left);

	// ---- 오른쪽: 이름, 목록, 설정, OK ----
	side_ = new QVBoxLayout();
	auto *nameRow = new QHBoxLayout();
	nameRow->addWidget(new QLabel(QStringLiteral("Name"), this));
	name_ = new QLineEdit(QString::fromStdString(design_.name), this);
	name_->setMaxLength(60);
	nameRow->addWidget(name_, 1);
	side_->addLayout(nameRow);
	auto *listRow = new QHBoxLayout();
	list_ = new QListWidget(this);
	list_->setFixedHeight(120);
	listRow->addWidget(list_, 1);
	auto *order = new QVBoxLayout();
	up_ = button(QStringLiteral("▲"), QStringLiteral("Bring Forward"));
	down_ = button(QStringLiteral("▼"), QStringLiteral("Send Backward"));
	for (QPushButton *b : {up_, down_}) {
		b->setFixedSize(32, 32);
		b->setStyleSheet(QStringLiteral("padding: 0;"));
		order->addWidget(b);
	}
	order->addStretch(1);
	listRow->addLayout(order);
	side_->addLayout(listRow);
	properties_ = new QWidget(this);
	side_->addWidget(properties_);
	side_->addStretch(1);
	auto *buttons = new QHBoxLayout();
	if (mode_ == Mode::Input) {
		auto *save = button(QStringLiteral("Save to My Titles"), QStringLiteral("Keep this design so it can be used for new titles"));
		buttons->addWidget(save);
		connect(save, &QPushButton::clicked, this, [this, save]() {
			if (!checkName())
				return;
			if (titles::saveUserTitle({}, design_).empty()) {
				QMessageBox::warning(this, windowTitle(), QStringLiteral("Unable to save the title."));
				return;
			}
			save->setText(QStringLiteral("Saved"));
			save->setEnabled(false);
		});
	}
	buttons->addStretch(1);
	auto *ok = button(QStringLiteral("OK"));
	auto *cancel = button(QStringLiteral("Cancel"));
	for (QPushButton *b : {ok, cancel}) {
		b->setMinimumWidth(80);
		buttons->addWidget(b);
	}
	side_->addLayout(buttons);
	auto *sideBox = new QWidget(this);
	sideBox->setFixedWidth(330);
	side_->setContentsMargins(0, 0, 0, 0);
	sideBox->setLayout(side_);
	root->addWidget(sideBox);

	connect(ok, &QPushButton::clicked, this, &TitleDesigner::accept);
	connect(cancel, &QPushButton::clicked, this, &QDialog::reject);
	connect(addText, &QPushButton::clicked, this, [this]() { addObject(Object::Type::Text); });
	connect(addBox, &QPushButton::clicked, this, [this]() { addObject(Object::Type::Box); });
	connect(addImage, &QPushButton::clicked, this, [this]() { addObject(Object::Type::Image); });
	connect(undo_, &QPushButton::clicked, this, &TitleDesigner::undo);
	connect(new QShortcut(QKeySequence::Undo, this), &QShortcut::activated, this, &TitleDesigner::undo);
	connect(remove_, &QPushButton::clicked, this, &TitleDesigner::removeSelected);
	connect(canvas_, &DesignCanvas::removeRequested, this, &TitleDesigner::removeSelected, Qt::QueuedConnection);
	connect(copy_, &QPushButton::clicked, this, [this]() {
		const int i = canvas_->selected();
		if (i < 0)
			return;
		Object o = design_.objects[size_t(i)];
		o.key = design_.newKey();
		o.x += 30;
		o.y += 30;
		remember();
		design_.objects.insert(design_.objects.begin() + i + 1, o);
		refreshList();
		canvas_->select(i + 1);
		changed();
		remember();
	});
	connect(up_, &QPushButton::clicked, this, [this]() { moveInOrder(1); });
	connect(down_, &QPushButton::clicked, this, [this]() { moveInOrder(-1); });
	connect(name_, &QLineEdit::textChanged, this, [this](const QString &t) { design_.name = t.trimmed().toStdString(); });
	connect(list_, &QListWidget::currentRowChanged, this, [this](int row) {
		if (!building_)
			canvas_->select(row < 0 ? -1 : int(design_.objects.size()) - 1 - row);
	});
	connect(canvas_, &DesignCanvas::selectionChanged, this, [this](int i) {
		building_ = true;
		list_->setCurrentRow(i < 0 ? -1 : int(design_.objects.size()) - 1 - i);
		building_ = false;
		playAnimation(false);
		syncAnimation();
		buildProperties();
	});
	connect(canvas_, &DesignCanvas::edited, this, [this]() {
		if (syncGeometry_)
			syncGeometry_();
		changed();
	});
	connect(canvas_, &DesignCanvas::textRequested, this, [this]() {
		if (auto *e = qobject_cast<QPlainTextEdit *>(textEdit_)) {
			e->setFocus();
			e->selectAll();
		}
	});
	rememberTimer_ = new QTimer(this);
	rememberTimer_->setSingleShot(true);
	rememberTimer_->setInterval(400);
	connect(rememberTimer_, &QTimer::timeout, this, &TitleDesigner::remember);

	syncAnimation();
	refreshList();
	int first = -1;
	for (int i = 0; i < int(design_.objects.size()); ++i)
		if (design_.objects[size_t(i)].type == Object::Type::Text)
			first = i;
	canvas_->select(first);
	if (first < 0)
		buildProperties();
}

void TitleDesigner::refreshList()
{
	building_ = true;
	list_->clear();
	for (auto it = design_.objects.rbegin(); it != design_.objects.rend(); ++it)
		list_->addItem(QString::fromStdString(it->name));
	const int i = canvas_->selected();
	list_->setCurrentRow(i < 0 || i >= int(design_.objects.size()) ? -1 : int(design_.objects.size()) - 1 - i);
	building_ = false;
}

void TitleDesigner::addObject(Object::Type type)
{
	Object o;
	o.type = type;
	o.key = design_.newKey();
	const auto same = std::count_if(design_.objects.begin(), design_.objects.end(), [type](const Object &e) { return e.type == type; });
	if (type == Object::Type::Text) {
		o.name = "Text";
		o.text = "Text";
		o.w = 800, o.h = 110;
		o.size = 72;
		o.align = Object::Align::Center;
	} else if (type == Object::Type::Box) {
		o.name = "Rectangle";
		o.w = 800, o.h = 130;
		o.color = 0xFFF53D6D;
	} else {
		const QString file = QFileDialog::getOpenFileName(this, QStringLiteral("Add Image"),
								  QStandardPaths::writableLocation(QStandardPaths::PicturesLocation),
								  QStringLiteral("Images (*.png *.jpg *.jpeg *.webp *.bmp *.gif *.tga)"));
		if (file.isEmpty())
			return;
		o.name = "Image";
		o.file = file.toStdString();
		o.w = 400, o.h = 300;
	}
	if (same > 0)
		o.name += " " + std::to_string(same + 1);
	o.x = std::round((titles::kDesignWidth - o.w) / 2);
	o.y = std::round((titles::kDesignHeight - o.h) / 2);
	remember(); // 앞에서 고치던 것과 따로 되돌린다
	design_.objects.push_back(o);
	refreshList();
	canvas_->select(int(design_.objects.size()) - 1);
	changed();
	remember();
}

void TitleDesigner::removeSelected()
{
	const int i = canvas_->selected();
	if (i < 0)
		return;
	remember();
	canvas_->select(-1); // 설정 칸이 지워진 물체를 가리키지 않게 먼저 푼다
	design_.objects.erase(design_.objects.begin() + i);
	refreshList();
	canvas_->select(std::min(i, int(design_.objects.size()) - 1));
	changed();
	remember();
}

void TitleDesigner::moveInOrder(int by)
{
	const int i = canvas_->selected(), to = i + by;
	if (i < 0 || to < 0 || to >= int(design_.objects.size()))
		return;
	remember();
	std::swap(design_.objects[size_t(i)], design_.objects[size_t(to)]);
	canvas_->select(to);
	refreshList();
	changed();
	remember();
}

QWidget *TitleDesigner::buildAnimation()
{
	using titles::Phase;
	auto *box = new QGroupBox(QStringLiteral("Animation"), this);
	auto *grid = new QGridLayout(box);
	grid->setHorizontalSpacing(12);
	grid->addWidget(new QLabel(QStringLiteral("In"), box), 0, 1);
	grid->addWidget(new QLabel(QStringLiteral("Out"), box), 0, 2);
	grid->addWidget(new QLabel(QStringLiteral("Whole Title"), box), 1, 0);
	grid->addWidget(new QLabel(QStringLiteral("Selected Object"), box), 2, 0);
	titleIn_ = new MotionEdit(Phase::In, false, box);
	titleOut_ = new MotionEdit(Phase::Out, false, box);
	objectIn_ = new MotionEdit(Phase::In, true, box);
	objectOut_ = new MotionEdit(Phase::Out, true, box);
	grid->addWidget(titleIn_, 1, 1);
	grid->addWidget(titleOut_, 1, 2);
	grid->addWidget(objectIn_, 2, 1);
	grid->addWidget(objectOut_, 2, 2);
	grid->setColumnStretch(1, 1);
	grid->setColumnStretch(2, 1);
	play_ = new QPushButton(QStringLiteral("Play"), box);
	play_->setAutoDefault(false);
	play_->setMinimumWidth(70);
	play_->setToolTip(QStringLiteral("Show the animation here. The output is not changed"));
	grid->addWidget(play_, 1, 3, 2, 1, Qt::AlignVCenter);
	const auto title = [this]() {
		design_.in = titleIn_->motion();
		design_.out = titleOut_->motion();
		changed();
	};
	const auto object = [this]() {
		const int i = canvas_->selected();
		if (i < 0)
			return;
		design_.objects[size_t(i)].in = objectIn_->motion();
		design_.objects[size_t(i)].out = objectOut_->motion();
		changed();
	};
	connect(titleIn_, &MotionEdit::edited, this, title);
	connect(titleOut_, &MotionEdit::edited, this, title);
	connect(objectIn_, &MotionEdit::edited, this, object);
	connect(objectOut_, &MotionEdit::edited, this, object);
	playTimer_ = new QTimer(this);
	playTimer_->setTimerType(Qt::PreciseTimer);
	playTimer_->setInterval(16);
	connect(play_, &QPushButton::clicked, this, [this]() { playAnimation(!playTimer_->isActive()); });
	return box;
}

void TitleDesigner::syncAnimation()
{
	titleIn_->setMotion(design_.in);
	titleOut_->setMotion(design_.out);
	const int i = canvas_->selected();
	const bool have = i >= 0 && i < int(design_.objects.size());
	objectIn_->setEnabled(have);
	objectOut_->setEnabled(have);
	objectIn_->setMotion(have ? design_.objects[size_t(i)].in : titles::Motion());
	objectOut_->setMotion(have ? design_.objects[size_t(i)].out : titles::Motion());
}

// 나타나기 → 잠깐 머물기 (흐르는 글자가 있으면 길게) → 사라지기
void TitleDesigner::playAnimation(bool on)
{
	if (on == playTimer_->isActive())
		return;
	playTimer_->disconnect();
	play_->setText(on ? QStringLiteral("Stop") : QStringLiteral("Play"));
	if (!on) {
		playTimer_->stop();
		canvas_->setPlayback(std::nullopt);
		return;
	}
	const bool ticker = std::any_of(design_.objects.begin(), design_.objects.end(),
					[](const Object &o) { return o.type == Object::Type::Text && o.scroll != Object::Scroll::None; });
	const double in = design_.totalMs(titles::Phase::In), hold = in + (ticker ? 12000 : 1200), end = hold + design_.totalMs(titles::Phase::Out);
	QElapsedTimer clock;
	clock.start();
	const auto step = [this, clock, hold, end]() {
		const double ms = double(clock.elapsed());
		if (ms >= end + 300) {
			playAnimation(false);
			return;
		}
		canvas_->setPlayback(ms < hold ? titles::Playback{titles::Phase::In, ms, ms} : titles::Playback{titles::Phase::Out, ms - hold, ms});
	};
	connect(playTimer_, &QTimer::timeout, this, step);
	playTimer_->start();
	step();
}

void TitleDesigner::changed()
{
	playAnimation(false);
	canvas_->update();
	undo_->setEnabled(true);
	rememberTimer_->start(); // 끄는 동안과 글자를 치는 동안은 한 번으로 묶는다
}

void TitleDesigner::remember()
{
	rememberTimer_->stop();
	const titles::Design &last = history_.back();
	if (last.objects != design_.objects || last.in != design_.in || last.out != design_.out)
		history_.push_back(design_);
	if (history_.size() > 100)
		history_.erase(history_.begin());
	undo_->setEnabled(history_.size() > 1);
}

void TitleDesigner::undo()
{
	remember();
	if (history_.size() < 2)
		return;
	history_.pop_back();
	const int keep = canvas_->selected();
	canvas_->select(-1);
	design_.objects = history_.back().objects;
	design_.in = history_.back().in;
	design_.out = history_.back().out;
	refreshList();
	canvas_->select(std::min(keep, int(design_.objects.size()) - 1));
	playAnimation(false);
	syncAnimation();
	canvas_->update();
	undo_->setEnabled(history_.size() > 1);
}

void TitleDesigner::buildProperties()
{
	const int index = canvas_->selected();
	auto *w = new QWidget(this);
	auto *form = new QFormLayout(w);
	form->setContentsMargins(0, 4, 0, 0);
	form->setLabelAlignment(Qt::AlignRight | Qt::AlignVCenter);
	form->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
	syncGeometry_ = nullptr;
	textEdit_ = nullptr;
	copy_->setEnabled(index >= 0);
	remove_->setEnabled(index >= 0);
	up_->setEnabled(index >= 0);
	down_->setEnabled(index >= 0);
	undo_->setEnabled(history_.size() > 1 || rememberTimer_->isActive());

	if (index >= 0) {
		const Object o = design_.objects[size_t(index)];
		const auto edit = [this, index](const std::function<void(Object &)> &f) {
			if (index >= int(design_.objects.size()))
				return;
			f(design_.objects[size_t(index)]);
			changed();
		};
		const auto spin = [w](int lo, int hi, int value) {
			auto *s = new QSpinBox(w);
			s->setRange(lo, hi);
			s->setValue(value);
			return s;
		};
		const auto pair = [w](QWidget *a, QWidget *b) {
			auto *h = new QHBoxLayout();
			h->addWidget(a, 1);
			h->addWidget(b, 1);
			return h;
		};
		auto *name = new QLineEdit(QString::fromStdString(o.name), w);
		connect(name, &QLineEdit::textEdited, w, [this, edit, index](const QString &t) {
			edit([&](Object &x) { x.name = t.toStdString(); });
			if (QListWidgetItem *item = list_->item(int(design_.objects.size()) - 1 - index))
				item->setText(t);
		});
		form->addRow(QStringLiteral("Object"), name);

		if (o.type == Object::Type::Text) {
			textEdit_ = titleFieldEdit(true, QString::fromStdString(o.text),
						   [edit](const QString &t) { edit([&](Object &x) { x.text = t.toStdString(); }); }, w);
			form->addRow(QStringLiteral("Text"), textEdit_);
			auto *font = new QFontComboBox(w);
			font->setEditable(false);
			font->setMinimumContentsLength(10);
			font->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
#ifdef _WIN32
			const QString fallback = QStringLiteral("Malgun Gothic");
#else
			const QString fallback = QStringLiteral("Apple SD Gothic Neo");
#endif
			font->setCurrentFont(QFont(o.font.empty() ? fallback : QString::fromStdString(o.font)));
			connect(font, &QFontComboBox::currentFontChanged, w,
				[edit](const QFont &f) { edit([&](Object &x) { x.font = f.family().toStdString(); }); });
			form->addRow(QStringLiteral("Font"), font);
			auto *size = spin(8, 500, o.size);
			connect(size, &QSpinBox::valueChanged, w, [edit](int v) { edit([&](Object &x) { x.size = v; }); });
			auto *align = new QComboBox(w);
			align->addItems({QStringLiteral("Left"), QStringLiteral("Centre"), QStringLiteral("Right")});
			align->setCurrentIndex(int(o.align));
			connect(align, &QComboBox::currentIndexChanged, w, [edit](int v) { edit([&](Object &x) { x.align = Object::Align(v); }); });
			form->addRow(QStringLiteral("Size / Align"), pair(size, align));
			auto *style = new QHBoxLayout();
			const auto check = [&](const QString &text, bool on, bool Object::*field) {
				auto *c = new QCheckBox(text, w);
				c->setChecked(on);
				connect(c, &QCheckBox::toggled, w, [edit, field](bool b) { edit([&](Object &x) { x.*field = b; }); });
				style->addWidget(c);
			};
			check(QStringLiteral("Bold"), o.bold, &Object::bold);
			check(QStringLiteral("Italic"), o.italic, &Object::italic);
			check(QStringLiteral("Shadow"), o.shadow, &Object::shadow);
			form->addRow(QString(), style);
			auto *scroll = new QComboBox(w);
			scroll->addItems({QStringLiteral("Off"), QStringLiteral("Left"), QStringLiteral("Right"), QStringLiteral("Up"),
					  QStringLiteral("Down")});
			scroll->setCurrentIndex(int(o.scroll));
			scroll->setToolTip(QStringLiteral("Text scrolls through the box in this direction"));
			auto *speed = spin(1, 100, o.speed);
			speed->setPrefix(QStringLiteral("Speed "));
			speed->setEnabled(o.scroll != Object::Scroll::None);
			connect(scroll, &QComboBox::currentIndexChanged, w, [edit, speed](int v) {
				edit([&](Object &x) { x.scroll = Object::Scroll(v); });
				speed->setEnabled(v > 0);
			});
			connect(speed, &QSpinBox::valueChanged, w, [edit](int v) { edit([&](Object &x) { x.speed = v; }); });
			form->addRow(QStringLiteral("Ticker"), pair(scroll, speed));
		} else if (o.type == Object::Type::Image) {
			auto *file = new QPushButton(QFileInfo(QString::fromStdString(o.file)).fileName(), w);
			file->setAutoDefault(false);
			file->setToolTip(QString::fromStdString(o.file));
			connect(file, &QPushButton::clicked, w, [this, edit, file]() {
				const QString f = QFileDialog::getOpenFileName(this, QStringLiteral("Select Image"), file->toolTip(),
									       QStringLiteral("Images (*.png *.jpg *.jpeg *.webp *.bmp *.gif *.tga)"));
				if (f.isEmpty())
					return;
				edit([&](Object &x) { x.file = f.toStdString(); });
				file->setText(QFileInfo(f).fileName());
				file->setToolTip(f);
			});
			form->addRow(QStringLiteral("File"), file);
		}

		auto *opacity = spin(0, 100, int(std::lround(double(o.color >> 24) / 2.55)));
		opacity->setSuffix(QStringLiteral(" %"));
		connect(opacity, &QSpinBox::valueChanged, w, [edit](int v) {
			edit([&](Object &x) { x.color = (x.color & 0xFFFFFFu) | (uint32_t(std::lround(v * 2.55)) << 24); });
		});
		const auto swatch = [&](uint32_t value, uint32_t Object::*field) {
			auto *c = new ColourButton(w);
			c->setColour(toQColor(value));
			connect(c, &ColourButton::edited, w, [edit, field](const QColor &q) { edit([&](Object &x) { x.*field = withColour(x.*field, q); }); });
			return c;
		};
		if (o.type != Object::Type::Image)
			form->addRow(QStringLiteral("Colour"), swatch(o.color, &Object::color));
		form->addRow(QStringLiteral("Opacity"), opacity);
		if (o.type == Object::Type::Text) {
			auto *h = new QHBoxLayout();
			auto *outline = spin(0, 50, o.outline);
			outline->setSuffix(QStringLiteral(" px"));
			connect(outline, &QSpinBox::valueChanged, w, [edit](int v) { edit([&](Object &x) { x.outline = v; }); });
			h->addWidget(outline, 1);
			h->addWidget(swatch(o.outlineColor, &Object::outlineColor));
			form->addRow(QStringLiteral("Outline"), h);
		} else if (o.type == Object::Type::Box) {
			auto *radius = spin(0, 540, o.radius);
			auto *slant = spin(-500, 500, o.slant);
			radius->setEnabled(o.slant == 0); // 기울이면 모서리를 둥글게 할 수 없다
			connect(radius, &QSpinBox::valueChanged, w, [edit](int v) { edit([&](Object &x) { x.radius = v; }); });
			connect(slant, &QSpinBox::valueChanged, w, [edit, radius](int v) {
				edit([&](Object &x) { x.slant = v; });
				radius->setEnabled(v == 0);
			});
			form->addRow(QStringLiteral("Rounded"), radius);
			form->addRow(QStringLiteral("Slant"), slant);
		}

		QSpinBox *geo[] = {spin(-8000, 8000, int(o.x)), spin(-8000, 8000, int(o.y)), spin(4, 8000, int(o.w)), spin(4, 8000, int(o.h))};
		double Object::*fields[] = {&Object::x, &Object::y, &Object::w, &Object::h};
		for (int i = 0; i < 4; ++i)
			connect(geo[i], &QSpinBox::valueChanged, w,
				[edit, f = fields[i]](int v) { edit([&](Object &x) { x.*f = v; }); });
		form->addRow(QStringLiteral("X / Y"), pair(geo[0], geo[1]));
		form->addRow(QStringLiteral("Width / Height"), pair(geo[2], geo[3]));
		syncGeometry_ = [this, index, a = std::array{geo[0], geo[1], geo[2], geo[3]}]() {
			const Object &x = design_.objects[size_t(index)];
			const double v[] = {x.x, x.y, x.w, x.h};
			for (size_t i = 0; i < 4; ++i) {
				const QSignalBlocker block(a[i]);
				a[i]->setValue(int(std::lround(v[i])));
			}
		};
	} else {
		auto *none = new QLabel(QStringLiteral("Add an object, or click one to change it."), w);
		none->setObjectName(QStringLiteral("VHint"));
		form->addRow(none);
	}
	side_->replaceWidget(properties_, w);
	properties_->hide();
	properties_->deleteLater(); // 이 창 안의 신호에서 불릴 수 있으므로 바로 지우지 않는다
	properties_ = w;
}

bool TitleDesigner::checkName()
{
	if (!design_.name.empty())
		return true;
	QMessageBox::information(this, windowTitle(), QStringLiteral("Please enter a name for the title."));
	name_->setFocus();
	return false;
}

void TitleDesigner::accept()
{
	if (mode_ == Mode::Library && !checkName())
		return;
	if (design_.objects.empty()) {
		QMessageBox::information(this, windowTitle(), QStringLiteral("Please add text, a rectangle or an image."));
		return;
	}
	QDialog::accept();
}

} // namespace goyo::ui
