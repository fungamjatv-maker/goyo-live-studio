// SPDX-License-Identifier: GPL-2.0-or-later
#include "ui/InputPanel.h"

#include "core/Input.h"
#include "core/Studio.h"
#include "ui/InputTile.h"
#include "ui/Theme.h"

#include <QAction>
#include <QButtonGroup>
#include <QEvent>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPainter>
#include <QPushButton>
#include <QScrollArea>
#include <QVBoxLayout>

#include <algorithm>

namespace goyo::ui {

namespace {

constexpr int kColumns = 4;
constexpr int kVisibleRows = 2;
constexpr int kGap = 8;
constexpr int kTileChrome = 28 + 28 + 2; // 헤더 + 하단 + 테두리

QIcon dotIcon(const QColor &color)
{
	QPixmap pm(24, 24);
	pm.fill(Qt::transparent);
	QPainter p(&pm);
	p.setRenderHint(QPainter::Antialiasing);
	p.setPen(Qt::NoPen);
	p.setBrush(color);
	p.drawRoundedRect(QRectF(5, 5, 14, 14), 3, 3);
	return QIcon(pm);
}

} // namespace

InputPanel::InputPanel(core::Studio &studio, QWidget *parent) : QWidget(parent), studio_(studio)
{
	auto *root = new QVBoxLayout(this);
	root->setContentsMargins(0, 0, 0, 0);
	root->setSpacing(8);

	// ---- 필터 탭 + 검색 ----
	auto *bar = new QHBoxLayout();
	bar->setSpacing(6);
	filters_ = new QButtonGroup(this);
	filters_->setExclusive(true);
	struct Tab {
		QString text;
		QIcon icon;
		Filter filter;
	};
	const Tab tabs[] = {
		{QStringLiteral("전체"), dotIcon(QColor(0xc4b5fd)), Filter::All},
		{QStringLiteral("카메라"), dotIcon(QColor(0x22c55e)), Filter::Camera},
		{QStringLiteral("모바일"), dotIcon(QColor(0x3b82f6)), Filter::Mobile},
		{QStringLiteral("미디어"), dotIcon(QColor(0xec4899)), Filter::Media},
		{QStringLiteral("타이틀"), dotIcon(QColor(0xeab308)), Filter::Title},
		{QStringLiteral("즐겨찾기"), theme::icon(QStringLiteral("star"), QColor(0xfacc15)), Filter::Favorite},
	};
	for (const Tab &t : tabs) {
		auto *b = new QPushButton(t.icon, t.text, this);
		b->setProperty("role", "filter");
		b->setCheckable(true);
		b->setIconSize(QSize(14, 14));
		b->setFocusPolicy(Qt::NoFocus);
		filters_->addButton(b, int(t.filter));
		bar->addWidget(b);
	}
	filters_->button(int(Filter::All))->setChecked(true);
	// 클릭뿐 아니라 키보드·접근성 조작으로 선택이 바뀌어도 반영되도록 toggled를 쓴다
	connect(filters_, &QButtonGroup::idToggled, this, [this](int id, bool checked) {
		if (!checked)
			return;
		filter_ = Filter(id);
		relayout();
	});

	bar->addSpacing(8);
	search_ = new QLineEdit(this);
	search_->setObjectName(QStringLiteral("InputSearch"));
	search_->setPlaceholderText(QStringLiteral("입력 검색 (이름, 번호)"));
	search_->addAction(theme::icon(QStringLiteral("search"), QColor(0x9aa0ad)), QLineEdit::LeadingPosition);
	search_->setClearButtonEnabled(true);
	search_->setFixedWidth(236);
	connect(search_, &QLineEdit::textChanged, this, [this]() { relayout(); });
	bar->addWidget(search_);
	bar->addStretch(1);
	root->addLayout(bar);

	// ---- 썸네일 격자 ----
	scroll_ = new QScrollArea(this);
	scroll_->setObjectName(QStringLiteral("InputScroll"));
	scroll_->setFrameShape(QFrame::NoFrame);
	scroll_->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
	scroll_->setWidgetResizable(true);
	grid_ = new QWidget();
	grid_->setObjectName(QStringLiteral("InputGrid"));
	gridLayout_ = new QGridLayout(grid_);
	gridLayout_->setContentsMargins(0, 0, 0, 0);
	gridLayout_->setSpacing(kGap);
	gridLayout_->setAlignment(Qt::AlignTop | Qt::AlignLeft);
	scroll_->setWidget(grid_);
	scroll_->viewport()->installEventFilter(this);
	root->addWidget(scroll_, 1);

	syncInputs();
}

bool InputPanel::matches(const core::Input *input) const
{
	using C = core::Input::Category;
	switch (filter_) {
	case Filter::All:
		break;
	case Filter::Camera:
		if (input->category() != C::Camera)
			return false;
		break;
	case Filter::Mobile:
		if (input->category() != C::Mobile)
			return false;
		break;
	case Filter::Media:
		if (input->category() != C::Media)
			return false;
		break;
	case Filter::Title:
		if (input->category() != C::Title)
			return false;
		break;
	case Filter::Favorite:
		if (!input->isFavorite())
			return false;
		break;
	}

	const QString q = search_->text().trimmed();
	if (q.isEmpty())
		return true;
	bool isNumber = false;
	const int n = q.toInt(&isNumber);
	if (isNumber && n == input->number())
		return true;
	return QString::fromStdString(input->name()).contains(q, Qt::CaseInsensitive);
}

void InputPanel::syncInputs()
{
	const auto &inputs = studio_.inputs();
	// 사라진 입력의 타일 정리
	for (auto it = tiles_.begin(); it != tiles_.end();) {
		const bool alive = std::any_of(inputs.begin(), inputs.end(),
					       [&](const std::unique_ptr<core::Input> &in) { return in.get() == it->first; });
		if (!alive) {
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
		if (tile->isVisible())
			tile->tick();
}

void InputPanel::relayout()
{
	while (gridLayout_->count() > 0)
		delete gridLayout_->takeAt(0);

	int index = 0;
	// 번호 순서로 배치 (studio_.inputs()는 번호 순으로 정렬되어 있음)
	for (const auto &in : studio_.inputs()) {
		auto it = tiles_.find(in.get());
		if (it == tiles_.end())
			continue;
		InputTile *tile = it->second;
		if (matches(in.get())) {
			gridLayout_->addWidget(tile, index / kColumns, index % kColumns);
			tile->show();
			++index;
		} else {
			tile->hide();
		}
	}
	resizeTiles();
}

void InputPanel::resizeTiles()
{
	// 4열, 높이는 2줄이 영역에 딱 맞게. 영상 비율은 화면 위젯이 맞춘다(레터박스)
	const QSize area = scroll_->viewport()->size();
	const int w = std::max(120, (area.width() - kGap * (kColumns - 1)) / kColumns);
	const int ideal = kTileChrome + w * 9 / 16;
	const int fit = (area.height() - kGap * (kVisibleRows - 1)) / kVisibleRows;
	const int h = std::max(110, std::min(ideal, fit));
	for (auto &[input, tile] : tiles_)
		tile->setFixedSize(w, h);
}

bool InputPanel::eventFilter(QObject *watched, QEvent *event)
{
	if (watched == scroll_->viewport() && event->type() == QEvent::Resize)
		resizeTiles();
	return QWidget::eventFilter(watched, event);
}

} // namespace goyo::ui
