// SPDX-License-Identifier: GPL-2.0-or-later
#include "ui/InputPanel.h"

#include "core/Input.h"
#include "core/Studio.h"
#include "ui/CategoriesDialog.h"
#include "ui/InputTile.h"
#include "ui/Prefs.h"
#include "ui/Theme.h"

#include <QButtonGroup>
#include <QContextMenuEvent>
#include <QHBoxLayout>
#include <QInputDialog>
#include <QDragEnterEvent>
#include <QFileInfo>
#include <QSignalBlocker>
#include <QLabel>
#include <QMimeData>
#include <QMouseEvent>
#include <QScrollArea>
#include <QStyle>
#include <QToolButton>
#include <QUrl>
#include <QVBoxLayout>

#include <algorithm>

namespace goyo::ui {

namespace {

// vMix처럼 타일 폭은 창 크기와 상관없이 고정, 왼쪽부터 채우고 남는 폭은 비워 둔다 (D-042)
constexpr int kGap = 8;
constexpr int kTileChrome = 22 + 6 + 21 + 21 + 1; // 헤더 + 미디어 막대 + 버튼 2줄 + 테두리
constexpr int kNormalWidth = 260;
constexpr int kCollapsedWidth = 26;
// vMix처럼 타일 크기는 창 크기와 상관없이 고정. 크기는 Settings > Display > Input Size. 영상 칸은 16:9
int tileWidth()
{
	return std::clamp(prefs::value("display/inputSize", kNormalWidth).toInt(), 210, 420);
}
int tileHeight(int width)
{
	return kTileChrome + width * 9 / 16;
}
constexpr int kGridMargin = 6;

} // namespace

InputPanel::InputPanel(core::Studio &studio, QWidget *parent) : QWidget(parent), studio_(studio)
{
	auto *root = new QVBoxLayout(this);
	root->setContentsMargins(0, 0, 0, 0);
	root->setSpacing(0);

	// ---- 색 탭 (vMix Categories) ----
	auto *bar = new QWidget(this);
	bar_ = bar;
	bar->setObjectName(QStringLiteral("CategoryBar"));
	auto *bl = new QHBoxLayout(bar);
	bl->setContentsMargins(2, 0, 2, 0);
	bl->setSpacing(3);
	// 왼쪽 끝 핀 = 입력 창을 따로 떼어 낸 창으로 (오디오 믹서와 같은 방식, D-043)
	pin_ = new QToolButton(bar);
	pin_->setObjectName(QStringLiteral("PanelPin"));
	pin_->setIcon(theme::icon(QStringLiteral("pin"), QColor(0xe8, 0xe8, 0xe8)));
	pin_->setIconSize(QSize(13, 13));
	pin_->setFocusPolicy(Qt::NoFocus);
	pin_->setCheckable(true);
	pin_->setToolTip(QStringLiteral("Pop out the inputs"));
	// 클릭·접근성 토글 모두 받도록 toggled (setDetached는 신호를 막고 표시만 바꿈)
	connect(pin_, &QToolButton::toggled, this, [this](bool on) { emit detachRequested(on); });
	bl->addWidget(pin_);
	bl->addSpacing(3);
	tabGroup_ = new QButtonGroup(this);
	tabGroup_->setExclusive(true);
	for (int i = 0; i <= kSearchTab; ++i) {
		auto *b = new QToolButton(bar);
		b->setObjectName(QStringLiteral("CategoryTab"));
		b->setCheckable(true);
		b->setFocusPolicy(Qt::NoFocus);
		b->setCursor(Qt::PointingHandCursor);
		if (i == kSearchTab) {
			b->setProperty("tag", QStringLiteral("search"));
			b->setIcon(theme::icon(QStringLiteral("search"), QColor(0xd0d4de)));
			b->setIconSize(QSize(12, 12));
			b->setToolTip(QStringLiteral("Search: show only inputs containing the text"));
		} else if (i == 0) {
			b->setProperty("tag", QStringLiteral("all"));
			// 회색 전체 탭은 기본으로 "전체" 글자를 보인다
			b->setText(QStringLiteral("All"));
			b->setProperty("named", true);
			b->setToolTip(QStringLiteral("Show all inputs (drop an input here to clear its category)"));
		} else {
			const auto tag = core::Input::ColorTag(i);
			b->setProperty("tag", QString::fromStdString(core::Input::colorTagKey(tag)));
		}
		// vMix: 분류 버튼을 오른쪽 클릭하면 입력 분류(이름 붙이기) 창.
		// 버튼 이벤트 처리 중에 대화 상자를 띄우지 않도록 다음 이벤트 루프에서 연다
		b->setContextMenuPolicy(Qt::CustomContextMenu);
		connect(b, &QToolButton::customContextMenuRequested, this, [this, i]() {
			QMetaObject::invokeMethod(this, [this, i]() { editCategories(i); }, Qt::QueuedConnection);
		});
		tabGroup_->addButton(b, i);
		bl->addWidget(b);
		tabs_[i] = b;
	}
	tabs_[0]->setChecked(true);
	// 검색 탭은 누를 때마다 검색어를 묻는다 (이미 선택돼 있어도)
	// 처음 켜질 때는 toggled(접근성·키보드로 눌러도 옴), 이미 켜진 상태에서 다시 누르면 clicked로 묻는다
	connect(tabs_[kSearchTab], &QToolButton::clicked, this, [this]() {
		if (!searchPending_)
			askSearch();
	});
	connect(tabGroup_, &QButtonGroup::idToggled, this, [this](int id, bool on) {
		if (!on)
			return;
		if (id != kSearchTab) {
			selectTab(id);
			return;
		}
		// 버튼 처리 중에 대화 상자를 띄우지 않도록 다음 이벤트 루프에서 묻는다
		searchPending_ = true;
		QMetaObject::invokeMethod(
			this,
			[this]() {
				searchPending_ = false;
				askSearch();
			},
			Qt::QueuedConnection);
	});
	filterLabel_ = new QLabel(bar);
	filterLabel_->setObjectName(QStringLiteral("CategoryFilter"));
	bl->addSpacing(6);
	bl->addWidget(filterLabel_);
	bl->addStretch(1);
	root->addWidget(bar);
	root->addSpacing(4);
	// vMix: 선택한 분류는 탭과 입력 목록 사이의 같은 색 구분선으로 표시
	line_ = new QFrame(this);
	line_->setObjectName(QStringLiteral("CategoryLine"));
	line_->setFixedHeight(3);
	line_->setProperty("tag", QStringLiteral("all"));
	root->addWidget(line_);
	refreshTabs();

	scroll_ = new QScrollArea(this);
	scroll_->setObjectName(QStringLiteral("InputScroll"));
	scroll_->setFrameShape(QFrame::NoFrame);
	scroll_->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
	scroll_->setWidgetResizable(true);
	grid_ = new QWidget();
	grid_->setObjectName(QStringLiteral("InputGrid"));
	scroll_->setWidget(grid_);
	root->addWidget(scroll_, 1);

	// 빈 곳(타일 밖) 조작: 두 번 누르기·오른쪽 클릭 = 입력 선택 창
	scroll_->viewport()->installEventFilter(this);
	grid_->installEventFilter(this);
	grid_->setToolTip(QStringLiteral("Double click or right click an empty area to add an input. Drop files here to create inputs"));

	emptyHint_ = new QLabel(QStringLiteral("Double click or right click here to add an input\n"
					       "or drop video and image files here"),
				scroll_->viewport());
	emptyHint_->setObjectName(QStringLiteral("InputEmptyHint"));
	emptyHint_->setAlignment(Qt::AlignCenter);
	emptyHint_->setAttribute(Qt::WA_TransparentForMouseEvents);

	setAcceptDrops(true);
	syncInputs();
}

void InputPanel::syncInputs()
{
	const auto &inputs = studio_.inputs();
	// 사라진 입력의 타일 정리
	for (auto it = tiles_.begin(); it != tiles_.end();) {
		const bool alive = std::any_of(inputs.begin(), inputs.end(),
					       [&](const std::unique_ptr<core::Input> &in) { return in.get() == it->first; });
		if (!alive) {
			if (dropTile_ == it->second)
				dropTile_ = nullptr;
			delete it->second;
			it = tiles_.erase(it);
		} else {
			++it;
		}
	}
	// 새 입력의 타일 만들기
	for (const auto &in : inputs) {
		if (tiles_.count(in.get()))
			continue;
		auto *tile = new InputTile(studio_, in.get(), grid_);
		connect(tile, &InputTile::settingsRequested, this, &InputPanel::settingsRequested);
		connect(tile, &InputTile::changeRequested, this, &InputPanel::changeRequested);
		connect(tile, &InputTile::renameRequested, this, &InputPanel::renameRequested);
		connect(tile, &InputTile::reloadSlidesRequested, this, &InputPanel::reloadSlidesRequested);
		connect(tile, &InputTile::collapseChanged, this, [this]() {
			resizeTiles();
			if (studio_.onInputEdited)
				studio_.onInputEdited();
		});
		// 타일 자신의 메뉴·버튼 처리 중에 타일이 지워지지 않도록 다음 이벤트 루프에서 처리
		connect(tile, &InputTile::removeRequested, this, &InputPanel::removeRequested, Qt::QueuedConnection);
		tiles_[in.get()] = tile;
	}
	refreshStates();
	refreshTabs();
	relayout();
}

void InputPanel::refreshTabs()
{
	// 이름을 붙인 분류는 색 위에 이름을 보인다 (vMix Input Categories 라벨). 사용자 분류는 켠 것만
	for (int i = 0; i < kSearchTab; ++i) {
		const auto tag = core::Input::ColorTag(i);
		const core::Studio::Category &c = studio_.categories()[size_t(i)];
		QString label = QString::fromStdString(c.label);
		if (i == 0 && label.isEmpty())
			label = QStringLiteral("All");
		QToolButton *b = tabs_[i];
		b->setText(label);
		const bool named = !label.isEmpty();
		if (b->property("named").toBool() != named) {
			b->setProperty("named", named);
			b->style()->unpolish(b);
			b->style()->polish(b);
		}
		if (i >= core::Input::kBuiltInTags) {
			const QString style = QStringLiteral("background-color: %1;").arg(colorTagColor(studio_, tag).name());
			if (b->styleSheet() != style)
				b->setStyleSheet(style);
			b->setVisible(c.on);
		}
		if (i > 0)
			b->setToolTip(QStringLiteral("Show %1 inputs only\nDrop an input here to set its category. Right click to rename the category")
					      .arg(categoryName(studio_, tag)));
	}
	if (tab_ != kSearchTab && !studio_.categoryUsed(core::Input::ColorTag(tab_)))
		selectTab(0);
	else
		colourLine();
}

// 탭과 입력 사이의 선: 고른 분류의 색
void InputPanel::colourLine()
{
	const QString style = tab_ >= core::Input::kBuiltInTags && tab_ != kSearchTab
				      ? QStringLiteral("background-color: %1;").arg(colorTagColor(studio_, core::Input::ColorTag(tab_)).name())
				      : QString();
	if (line_->styleSheet() != style)
		line_->setStyleSheet(style);
}

void InputPanel::editCategories(int tab)
{
	CategoriesDialog dialog(studio_.categories(), tab >= 0 && tab < kSearchTab ? tab : 1, this);
	if (dialog.exec() == QDialog::Accepted)
		studio_.setCategories(dialog.categories());
}

void InputPanel::dropInput(core::Input *input)
{
	auto it = tiles_.find(input);
	if (it == tiles_.end())
		return;
	if (dropTile_ == it->second)
		dropTile_ = nullptr;
	delete it->second;
	tiles_.erase(it);
}

void InputPanel::refreshStates()
{
	for (auto &[input, tile] : tiles_)
		tile->refresh();
}

void InputPanel::tick()
{
	for (auto &[input, tile] : tiles_)
		tile->tick();
}

// ---------------------------------------------------------------- 색 탭·검색

bool InputPanel::matchesFilter(const core::Input *input) const
{
	if (tab_ == kSearchTab)
		return query_.isEmpty() || QString::fromStdString(input->name()).contains(query_, Qt::CaseInsensitive);
	if (tab_ == 0)
		return true;
	return int(input->colorTag()) == tab_;
}

void InputPanel::selectTab(int tab)
{
	tab_ = tab;
	if (tab != kSearchTab)
		query_.clear();
	if (!tabs_[tab]->isChecked()) {
		const QSignalBlocker block(tabGroup_);
		tabs_[tab]->setChecked(true);
	}
	const QString lineTag = tabs_[tab]->property("tag").toString();
	if (line_->property("tag").toString() != lineTag) {
		line_->setProperty("tag", lineTag);
		line_->style()->unpolish(line_);
		line_->style()->polish(line_);
	}
	colourLine();
	filterLabel_->setText(tab == kSearchTab ? QStringLiteral("Search: \"%1\"").arg(query_) : QString());
	tabs_[kSearchTab]->setToolTip(tab == kSearchTab
					      ? QStringLiteral("Search: \"%1\" (click to change)").arg(query_)
					      : QStringLiteral("Search: show only inputs containing the text"));
	relayout();
	emit filterChanged();
}

void InputPanel::askSearch()
{
	// vMix: 검색 탭을 누르면 검색어를 묻고, 이름이 맞는 입력만 보인다
	QInputDialog dialog(this);
	dialog.setWindowTitle(QStringLiteral("Search Inputs"));
	dialog.setLabelText(QStringLiteral("Input name contains:"));
	dialog.setTextValue(query_);
	dialog.setOkButtonText(QStringLiteral("Search"));
	dialog.setCancelButtonText(QStringLiteral("Cancel"));
	const bool ok = dialog.exec() == QDialog::Accepted;
	const QString text = dialog.textValue().trimmed();
	if (!ok || text.isEmpty()) {
		// 취소하거나 비우면 이전 탭으로 (검색 중이었으면 전체)
		selectTab(tab_ == kSearchTab ? 0 : tab_);
		return;
	}
	query_ = text;
	selectTab(kSearchTab);
}

int InputPanel::tabAt(const QPoint &panelPos) const
{
	for (int i = 0; i <= kSearchTab; ++i) {
		QToolButton *b = tabs_[i];
		if (b->isVisible() && QRect(b->mapTo(this, QPoint(0, 0)), b->size()).contains(panelPos))
			return i;
	}
	return -1;
}

void InputPanel::setDetached(bool detached)
{
	detached_ = detached;
	const QSignalBlocker block(pin_);
	pin_->setChecked(detached);
	pin_->setToolTip(detached ? QStringLiteral("Return the inputs to the main window")
				  : QStringLiteral("Pop out the inputs"));
}

void InputPanel::relayout()
{
	// 번호 순서로 배치 (studio_.inputs()는 번호 = 위치 순). 선택된 탭에 맞는 입력만 보인다
	int index = 0;
	for (const auto &in : studio_.inputs()) {
		auto it = tiles_.find(in.get());
		if (it == tiles_.end())
			continue;
		if (!matchesFilter(in.get())) {
			it->second->hide();
			continue;
		}
		it->second->show();
		++index;
	}
	if (studio_.inputs().empty())
		emptyHint_->setText(QStringLiteral("Double click or right click here to add an input\n"
						   "or drop video and image files here"));
	else if (tab_ == kSearchTab)
		emptyHint_->setText(QStringLiteral("No inputs containing \"%1\"\nClick the first tab to show all inputs")
					    .arg(query_));
	else
		emptyHint_->setText(QStringLiteral("No inputs in category %1\n"
						   "Drop an input on this colour tab, or click the first tab to show all inputs")
					    .arg(categoryName(studio_, core::Input::ColorTag(tab_))));
	emptyHint_->setVisible(index == 0);
	resizeTiles();
}

void InputPanel::resizeTiles()
{
	// 왼쪽부터 채우고 폭이 모자라면 다음 줄. 접은 입력은 좁은 칸
	const QSize area = scroll_->viewport()->size();
	const int full = tileWidth(), h = tileHeight(full);
	int x = kGridMargin, y = kGridMargin;
	bool any = false;
	for (const auto &in : studio_.inputs()) {
		auto it = tiles_.find(in.get());
		if (it == tiles_.end() || !matchesFilter(in.get()))
			continue;
		const int w = in->isCollapsed() ? kCollapsedWidth : full + it->second->sideWidth();
		if (x > kGridMargin && x + w > area.width() - kGridMargin) {
			x = kGridMargin;
			y += h + kGap;
		}
		it->second->setGeometry(x, y, w, h);
		x += w + kGap;
		any = true;
	}
	grid_->setMinimumHeight(any ? y + h + kGridMargin : 0);
	emptyHint_->setGeometry(QRect(QPoint(0, 0), area));
}

int InputPanel::heightForRows(int rows) const
{
	// 색 탭 줄 + 간격 + 분류 색 줄 + 격자 여백 + 타일 rows줄
	rows = std::max(1, rows);
	return bar_->sizeHint().height() + 4 + 3 + kGridMargin * 2 + rows * tileHeight(tileWidth()) + (rows - 1) * kGap;
}

int InputPanel::mixerHeight() const
{
	return bar_->sizeHint().height() + 4 + 3 + kGridMargin * 2 + tileHeight(kNormalWidth);
}

int InputPanel::rowStep()
{
	return tileHeight(tileWidth()) + kGap;
}

// ---------------------------------------------------------------- 끌어다 놓기

QStringList InputPanel::droppableFiles(const QMimeData *mime)
{
	QStringList files;
	if (!mime || !mime->hasUrls())
		return files;
	for (const QUrl &url : mime->urls()) {
		if (!url.isLocalFile())
			continue;
		const QFileInfo info(url.toLocalFile());
		if (info.isFile())
			files << info.absoluteFilePath();
	}
	return files;
}

InputTile *InputPanel::tileAt(const QPoint &panelPos) const
{
	QWidget *w = grid_->childAt(grid_->mapFrom(this, panelPos));
	while (w && w != grid_) {
		if (auto *tile = qobject_cast<InputTile *>(w))
			return tile;
		w = w->parentWidget();
	}
	return nullptr;
}

void InputPanel::setDropTarget(InputTile *tile, bool panel, int tab)
{
	if (dropTab_ != tab) {
		if (dropTab_ >= 0) {
			tabs_[dropTab_]->setProperty("dropTarget", false);
			tabs_[dropTab_]->style()->unpolish(tabs_[dropTab_]);
			tabs_[dropTab_]->style()->polish(tabs_[dropTab_]);
		}
		dropTab_ = tab;
		if (dropTab_ >= 0) {
			tabs_[dropTab_]->setProperty("dropTarget", true);
			tabs_[dropTab_]->style()->unpolish(tabs_[dropTab_]);
			tabs_[dropTab_]->style()->polish(tabs_[dropTab_]);
		}
	}
	if (dropTile_ != tile) {
		if (dropTile_)
			dropTile_->setDropHighlight(false);
		dropTile_ = tile;
		if (dropTile_)
			dropTile_->setDropHighlight(true);
	}
	if (scroll_->property("dropActive").toBool() != panel) {
		scroll_->setProperty("dropActive", panel);
		scroll_->style()->unpolish(scroll_);
		scroll_->style()->polish(scroll_);
	}
}

void InputPanel::dragEnterEvent(QDragEnterEvent *event)
{
	if (event->mimeData()->hasFormat(QString::fromLatin1(kInputMimeType))) {
		event->setDropAction(Qt::MoveAction);
		event->accept();
	} else if (!droppableFiles(event->mimeData()).isEmpty()) {
		event->setDropAction(Qt::CopyAction);
		event->accept();
		setDropTarget(nullptr, true);
	} else {
		event->ignore();
	}
}

void InputPanel::dragMoveEvent(QDragMoveEvent *event)
{
	if (event->mimeData()->hasFormat(QString::fromLatin1(kInputMimeType))) {
		// 색 탭 위 = 분류 지정, 타일 위 = 순서 변경
		const int tab = tabAt(event->position().toPoint());
		if (tab >= 0 && tab != kSearchTab)
			setDropTarget(nullptr, false, tab);
		else
			setDropTarget(tileAt(event->position().toPoint()), false);
		event->setDropAction(Qt::MoveAction);
		event->accept();
		return;
	}
	event->setDropAction(Qt::CopyAction);
	event->accept();
}

void InputPanel::dragLeaveEvent(QDragLeaveEvent *)
{
	setDropTarget(nullptr, false);
}

void InputPanel::dropEvent(QDropEvent *event)
{
	InputTile *target = tileAt(event->position().toPoint());
	const int tab = tabAt(event->position().toPoint());
	setDropTarget(nullptr, false);

	const QMimeData *mime = event->mimeData();
	if (mime->hasFormat(QString::fromLatin1(kInputMimeType))) {
		const int number = mime->data(QString::fromLatin1(kInputMimeType)).toInt();
		core::Input *input = studio_.inputByNumber(number);
		if (!input)
			return;
		if (tab >= 0 && tab != kSearchTab) {
			// vMix: 타일을 색 탭에 끌어다 놓으면 그 색으로 분류 (회색 = 분류 해제)
			event->setDropAction(Qt::MoveAction);
			event->accept();
			studio_.setColorTag(input, core::Input::ColorTag(tab));
			return;
		}
		// 다른 타일 위에 놓으면 그 자리로, 빈 곳에 놓으면 맨 끝으로
		const int index = target ? target->input()->number() - 1 : int(studio_.inputs().size()) - 1;
		event->setDropAction(Qt::MoveAction);
		event->accept();
		studio_.moveInput(input, index);
		return;
	}

	const QStringList files = droppableFiles(mime);
	if (files.isEmpty())
		return;
	event->setDropAction(Qt::CopyAction);
	event->accept();
	// 놓기 처리 중에 대화 상자 등을 띄우지 않도록 다음 이벤트 루프에서 입력을 만든다
	QMetaObject::invokeMethod(this, [this, files]() { emit filesDropped(files); }, Qt::QueuedConnection);
}

bool InputPanel::eventFilter(QObject *watched, QEvent *event)
{
	if (watched == scroll_->viewport() && event->type() == QEvent::Resize)
		resizeTiles();

	// 빈 곳(격자 배경·뷰포트)에서만 동작. 타일 위 조작은 타일이 처리한다
	if (watched == grid_ || watched == scroll_->viewport()) {
		if (event->type() == QEvent::MouseButtonDblClick &&
		    static_cast<QMouseEvent *>(event)->button() == Qt::LeftButton) {
			emit addRequested(static_cast<QMouseEvent *>(event)->globalPosition().toPoint());
			return true;
		}
		if (event->type() == QEvent::ContextMenu) {
			emit addRequested(static_cast<QContextMenuEvent *>(event)->globalPos());
			return true;
		}
	}
	return QWidget::eventFilter(watched, event);
}

} // namespace goyo::ui
