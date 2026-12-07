// SPDX-License-Identifier: GPL-2.0-or-later
#include "ui/SlideshowDialog.h"

#include "core/Input.h"
#include "core/Slides.h"

#include <QCheckBox>
#include <QComboBox>
#include <QCoreApplication>
#include <QDoubleSpinBox>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QImage>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QPixmap>
#include <QPointer>
#include <QPushButton>
#include <QSignalBlocker>
#include <QSpinBox>
#include <QThreadPool>
#include <QTimer>
#include <QVBoxLayout>

#include <algorithm>

namespace goyo::ui {

namespace {
constexpr QSize kThumb(160, 90);
}

SlideshowDialog::SlideshowDialog(core::Input *input, QWidget *parent) : QDialog(parent), input_(input)
{
	setWindowTitle(QString::fromStdString(input->name()));
	setObjectName(QStringLiteral("Slideshow"));
	resize(960, 620);
	OBSDataAutoRelease s = input->settings();

	auto *root = new QVBoxLayout(this);
	root->setContentsMargins(12, 12, 12, 12);
	root->setSpacing(10);

	// ---- 설정 (vMix 순서: Transition 초 · Effect · Duration 밀리초 · Add Black Borders) ----
	auto *top = new QHBoxLayout;
	top->setSpacing(6);
	top->addWidget(new QLabel(QStringLiteral("Auto Play Interval"), this));
	interval_ = new QDoubleSpinBox(this);
	interval_->setRange(0.5, 3600.0);
	interval_->setDecimals(1);
	interval_->setValue(double(obs_data_get_int(s, "interval_ms")) / 1000.0);
	interval_->setKeyboardTracking(false);
	interval_->setMinimumWidth(80);
	top->addWidget(interval_);
	top->addWidget(new QLabel(QStringLiteral("seconds"), this));
	top->addSpacing(14);
	top->addWidget(new QLabel(QStringLiteral("Transition"), this));
	effect_ = new QComboBox(this);
	effect_->addItem(QStringLiteral("None (Cut)"), QStringLiteral("cut"));
	effect_->addItem(QStringLiteral("Fade"), QStringLiteral("fade"));
	effect_->addItem(QStringLiteral("Slide"), QStringLiteral("slide"));
	effect_->addItem(QStringLiteral("Wipe"), QStringLiteral("wipe"));
	effect_->setCurrentIndex(std::max(0, effect_->findData(QString::fromUtf8(obs_data_get_string(s, "effect")))));
	effect_->setMinimumWidth(110);
	top->addWidget(effect_);
	top->addSpacing(14);
	top->addWidget(new QLabel(QStringLiteral("Transition Duration"), this));
	duration_ = new QSpinBox(this);
	duration_->setRange(0, 10000);
	duration_->setSingleStep(100);
	duration_->setValue(int(obs_data_get_int(s, "effect_ms")));
	duration_->setKeyboardTracking(false);
	duration_->setMinimumWidth(80);
	top->addWidget(duration_);
	top->addWidget(new QLabel(QStringLiteral("milliseconds"), this));
	top->addStretch(1);
	root->addLayout(top);

	top = new QHBoxLayout;
	top->setSpacing(6);
	// 발표만: 사진은 한 장씩 비율이 달라 늘 원래대로 보여 준다
	if (input->kind() == core::Input::Kind::PowerPoint) {
		top->addWidget(new QLabel(QStringLiteral("Aspect Ratio"), this));
		aspect_ = new QComboBox(this);
		aspect_->setObjectName(QStringLiteral("SlideAspect"));
		aspect_->addItem(QStringLiteral("16:9"), QStringLiteral("16:9"));
		aspect_->addItem(QStringLiteral("4:3"), QStringLiteral("4:3"));
		QString value = QString::fromUtf8(obs_data_get_string(s, "aspect"));
		if (const auto files = input->slideFiles(); value.isEmpty() && !files.empty())
			value = QString::fromStdString(core::slides::naturalAspect(files.front()));
		aspect_->setCurrentIndex(std::max(0, aspect_->findData(value)));
		aspect_->setMinimumWidth(100);
		top->addWidget(aspect_);
		top->addSpacing(14);
		connect(aspect_, &QComboBox::currentIndexChanged, this, [this]() {
			apply([this](obs_data_t *d) {
				obs_data_set_string(d, "aspect", aspect_->currentData().toString().toUtf8().constData());
			});
		});
	}
	borders_ = new QCheckBox(QStringLiteral("Black Borders"), this);
	borders_->setToolTip(QStringLiteral("Fills the remaining area with black. Off = transparent"));
	borders_->setChecked(obs_data_get_bool(s, "black_borders"));
	top->addWidget(borders_);
	top->addSpacing(14);
	loop_ = new QCheckBox(QStringLiteral("Loop"), this);
	loop_->setToolTip(QStringLiteral("Returns to the first slide after the last"));
	loop_->setChecked(input->isLooping());
	top->addWidget(loop_);
	top->addStretch(1);
	root->addLayout(top);

	// ---- 넘김 ----
	auto *nav = new QHBoxLayout;
	nav->setSpacing(8);
	auto button = [this, nav](const QString &text, const QString &tip) {
		auto *b = new QPushButton(text, this);
		b->setToolTip(tip);
		b->setMinimumHeight(32);
		b->setAutoDefault(false); // Enter는 다음 슬라이드
		b->setFocusPolicy(Qt::NoFocus);
		nav->addWidget(b);
		connect(b, &QPushButton::clicked, this, [this]() { setFocus(); }); // 숫자 칸에서 빠져나오기
		return b;
	};
	auto *first = button(QStringLiteral("First"), QStringLiteral("First slide"));
	auto *previous = button(QStringLiteral("◀  Previous"), QStringLiteral("Previous Picture"));
	count_ = new QLabel(this);
	count_->setObjectName(QStringLiteral("SlideCount"));
	count_->setAlignment(Qt::AlignCenter);
	count_->setMinimumWidth(130);
	nav->addWidget(count_);
	auto *next = button(QStringLiteral("Next  ▶"), QStringLiteral("Next slide (Space or Enter)"));
	nav->addSpacing(16);
	auto_ = button(QString(), QStringLiteral("Advances automatically at the interval above"));
	auto_->setObjectName(QStringLiteral("SlideAuto"));
	auto_->setCheckable(true);
	auto_->setMinimumWidth(150);
	nav->addStretch(1);
	auto *hint = new QLabel(QStringLiteral("Space or Enter: next slide"), this);
	hint->setEnabled(false);
	nav->addWidget(hint);
	root->addLayout(nav);

	// ---- 슬라이드 그림 ----
	grid_ = new QListWidget(this);
	grid_->setObjectName(QStringLiteral("SlideGrid"));
	grid_->setViewMode(QListView::IconMode);
	grid_->setIconSize(kThumb);
	grid_->setGridSize(kThumb + QSize(20, 38));
	grid_->setResizeMode(QListView::Adjust);
	grid_->setMovement(QListView::Static);
	grid_->setUniformItemSizes(true);
	grid_->setSelectionMode(QAbstractItemView::SingleSelection);
	grid_->setFocusPolicy(Qt::NoFocus);
	root->addWidget(grid_, 1);

	connect(interval_, &QDoubleSpinBox::valueChanged, this, [this](double v) {
		apply([v](obs_data_t *d) { obs_data_set_int(d, "interval_ms", qRound64(v * 1000.0)); });
	});
	connect(effect_, &QComboBox::currentIndexChanged, this, [this]() {
		apply([this](obs_data_t *d) {
			obs_data_set_string(d, "effect", effect_->currentData().toString().toUtf8().constData());
		});
	});
	connect(duration_, &QSpinBox::valueChanged, this,
		[this](int v) { apply([v](obs_data_t *d) { obs_data_set_int(d, "effect_ms", v); }); });
	connect(borders_, &QCheckBox::toggled, this,
		[this](bool on) { apply([on](obs_data_t *d) { obs_data_set_bool(d, "black_borders", on); }); });
	connect(loop_, &QCheckBox::toggled, this, [this](bool on) {
		input_->setLooping(on);
		emit edited();
	});
	// 숫자를 넣고 Enter를 누르면 칸에서 빠져나와, 다음 Space·Enter부터 슬라이드가 넘어간다
	for (QAbstractSpinBox *box : {static_cast<QAbstractSpinBox *>(interval_), static_cast<QAbstractSpinBox *>(duration_)})
		if (auto *edit = box->findChild<QLineEdit *>())
			connect(edit, &QLineEdit::returnPressed, this, [this]() { setFocus(); }, Qt::QueuedConnection);
	connect(first, &QPushButton::clicked, this, [this]() { input_->goToSlide(0); });
	connect(previous, &QPushButton::clicked, this, [this]() { input_->previousSlide(); });
	connect(next, &QPushButton::clicked, this, [this]() { input_->nextSlide(); });
	connect(auto_, &QPushButton::clicked, this, [this](bool on) {
		input_->setSlideAuto(on);
		emit edited();
	});
	connect(grid_, &QListWidget::itemClicked, this,
		[this](QListWidgetItem *item) {
			input_->goToSlide(grid_->row(item));
			setFocus();
		});

	auto *timer = new QTimer(this);
	connect(timer, &QTimer::timeout, this, &SlideshowDialog::tick);
	timer->start(50);
	tick();
	setFocus(); // 처음부터 숫자 칸에 들어가면 Space·Enter가 먹지 않는다
}

SlideshowDialog::~SlideshowDialog()
{
	if (cancel_)
		cancel_->store(true);
}

void SlideshowDialog::apply(const std::function<void(obs_data_t *)> &change)
{
	OBSDataAutoRelease s = input_->settings();
	change(s);
	input_->updateSettings(s);
	emit edited();
}

void SlideshowDialog::tick()
{
	if (std::vector<std::string> files = input_->slideFiles(); files != files_ || !cancel_) {
		files_ = std::move(files);
		rebuildGrid();
	}
	const int n = int(files_.size()), index = input_->slideIndex();
	count_->setText(n > 0 ? QStringLiteral("%1 / %2").arg(index + 1).arg(n) : QStringLiteral("None"));
	if (index < grid_->count() && grid_->currentRow() != index) {
		grid_->setCurrentRow(index);
		grid_->scrollToItem(grid_->item(index));
	}
	const bool on = input_->isSlideAuto();
	auto_->setChecked(on);
	auto_->setText(on ? QStringLiteral("■  Stop Auto Play") : QStringLiteral("▶  Start Auto Play"));
	const QSignalBlocker block(loop_);
	loop_->setChecked(input_->isLooping()); // 타일의 Loop 단추로도 바뀐다
}

void SlideshowDialog::rebuildGrid()
{
	if (cancel_)
		cancel_->store(true);
	cancel_ = std::make_shared<std::atomic<bool>>(false);
	grid_->clear();
	QPixmap empty(kThumb);
	empty.fill(Qt::black);
	for (size_t i = 0; i < files_.size(); ++i) {
		auto *item = new QListWidgetItem(QIcon(empty), QString::number(i + 1), grid_);
		item->setToolTip(QFileInfo(QString::fromStdString(files_[i])).fileName());
	}
	// 그림은 작업 스레드 하나가 차례로 읽고, 읽은 것부터 채운다
	QThreadPool::globalInstance()->start([files = files_, cancel = cancel_, self = QPointer<SlideshowDialog>(this)]() {
		for (size_t i = 0; i < files.size() && !*cancel; ++i) {
			const QImage image = core::slides::loadImage(files[i], kThumb.width() * 2, kThumb.height() * 2);
			if (image.isNull())
				continue;
			QMetaObject::invokeMethod(qApp, [self, cancel, i, image]() {
				if (*cancel || !self)
					return;
				QPixmap pm = QPixmap::fromImage(image);
				pm.setDevicePixelRatio(2.0);
				// 선택되어도 그림에 색이 덮이지 않게 같은 그림을 쓴다
				QIcon icon(pm);
				icon.addPixmap(pm, QIcon::Selected);
				self->grid_->item(int(i))->setIcon(icon);
			}, Qt::QueuedConnection);
		}
	});
}

} // namespace goyo::ui
