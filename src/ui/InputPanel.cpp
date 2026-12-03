// SPDX-License-Identifier: GPL-2.0-or-later
#include "ui/InputPanel.h"

#include "core/Input.h"
#include "core/Studio.h"
#include "ui/InputTile.h"

#include <QContextMenuEvent>
#include <QDragEnterEvent>
#include <QFileInfo>
#include <QGridLayout>
#include <QLabel>
#include <QMimeData>
#include <QMouseEvent>
#include <QScrollArea>
#include <QStyle>
#include <QUrl>
#include <QVBoxLayout>

#include <algorithm>

namespace goyo::ui {

namespace {

constexpr int kColumns = 4;
constexpr int kVisibleRows = 2;
constexpr int kGap = 8;
constexpr int kTileChrome = 24 + 6 + 24 + 24 + 2; // 헤더 + 미디어 막대 + 버튼 2줄 + 테두리

} // namespace

InputPanel::InputPanel(core::Studio &studio, QWidget *parent) : QWidget(parent), studio_(studio)
{
	auto *root = new QVBoxLayout(this);
	root->setContentsMargins(0, 0, 0, 0);
	root->setSpacing(0);

	scroll_ = new QScrollArea(this);
	scroll_->setObjectName(QStringLiteral("InputScroll"));
	scroll_->setFrameShape(QFrame::NoFrame);
	scroll_->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
	scroll_->setWidgetResizable(true);
	grid_ = new QWidget();
	grid_->setObjectName(QStringLiteral("InputGrid"));
	gridLayout_ = new QGridLayout(grid_);
	gridLayout_->setContentsMargins(6, 6, 6, 6);
	gridLayout_->setSpacing(kGap);
	gridLayout_->setAlignment(Qt::AlignTop | Qt::AlignLeft);
	scroll_->setWidget(grid_);
	root->addWidget(scroll_, 1);

	// 빈 곳(타일 밖) 조작: 두 번 누르기·오른쪽 클릭 = 입력 추가 메뉴
	scroll_->viewport()->installEventFilter(this);
	grid_->installEventFilter(this);
	grid_->setToolTip(QStringLiteral("빈 곳을 두 번 누르거나 오른쪽 클릭: 입력 추가 · 파일을 끌어다 놓기: 입력 생성"));

	emptyHint_ = new QLabel(QStringLiteral("빈 곳을 두 번 누르거나 오른쪽 클릭해 입력을 추가하세요\n"
					       "Finder에서 영상·이미지 파일을 여기로 끌어다 놓아도 됩니다"),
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
		connect(tile, &InputTile::renameRequested, this, &InputPanel::renameRequested);
		// 타일 자신의 메뉴·버튼 처리 중에 타일이 지워지지 않도록 다음 이벤트 루프에서 처리
		connect(tile, &InputTile::removeRequested, this, &InputPanel::removeRequested, Qt::QueuedConnection);
		tiles_[in.get()] = tile;
	}
	refreshStates();
	relayout();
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

void InputPanel::relayout()
{
	while (gridLayout_->count() > 0)
		delete gridLayout_->takeAt(0);

	// 번호 순서로 배치 (studio_.inputs()는 번호 = 위치 순)
	int index = 0;
	for (const auto &in : studio_.inputs()) {
		auto it = tiles_.find(in.get());
		if (it == tiles_.end())
			continue;
		gridLayout_->addWidget(it->second, index / kColumns, index % kColumns);
		it->second->show();
		++index;
	}
	emptyHint_->setVisible(index == 0);
	resizeTiles();
}

void InputPanel::resizeTiles()
{
	// 4열, 높이는 2줄이 영역에 딱 맞게. 영상 비율은 화면 위젯이 맞춘다(레터박스)
	const QSize area = scroll_->viewport()->size();
	const int inner = area.width() - 12; // 격자 여백
	const int w = std::max(120, (inner - kGap * (kColumns - 1)) / kColumns);
	const int ideal = kTileChrome + w * 9 / 16;
	const int fit = (area.height() - 12 - kGap * (kVisibleRows - 1)) / kVisibleRows;
	const int h = std::max(110, std::min(ideal, fit));
	for (auto &[input, tile] : tiles_)
		tile->setFixedSize(w, h);
	emptyHint_->setGeometry(QRect(QPoint(0, 0), area));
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

void InputPanel::setDropTarget(InputTile *tile, bool panel)
{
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
		// 입력 순서 변경: 놓을 자리의 타일 표시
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
	setDropTarget(nullptr, false);

	const QMimeData *mime = event->mimeData();
	if (mime->hasFormat(QString::fromLatin1(kInputMimeType))) {
		const int number = mime->data(QString::fromLatin1(kInputMimeType)).toInt();
		core::Input *input = studio_.inputByNumber(number);
		if (!input)
			return;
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
