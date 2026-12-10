// SPDX-License-Identifier: GPL-2.0-or-later
// 유튜브 채팅 오버레이 디자인 고르기 (PRISM처럼 견본 그림을 보고 고른다, D-108).
// 견본은 오버레이 페이지(core/ChatOverlay.cpp)의 각 디자인 CSS를 흉내 내어 그린 그림
#pragma once

#include <QButtonGroup>
#include <QDialog>
#include <QEvent>
#include <QHBoxLayout>
#include <QLabel>
#include <QPushButton>
#include <QVBoxLayout>
#include <QGridLayout>
#include <QPainter>
#include <QPainterPath>
#include <QToolButton>
#include <QWidget>

#include <functional>

namespace goyo::ui {

struct ChatDesign {
	const char *key;
	const char *name;
};

inline const std::vector<ChatDesign> &chatDesigns()
{
	static const std::vector<ChatDesign> list = {
		{"original", "Original"}, {"bubble", "Bubble"}, {"card", "Card"}, {"neon", "Neon"}, {"glass", "Glass"},
		{"tag", "Name Tag"},   {"line", "Line"}, {"pop", "Pop"},   {"plain", "Plain Text"},
	};
	return list;
}

// 디자인 견본 그림 (말풍선 3개)
inline QPixmap chatDesignSample(const QString &key, QSize size)
{
	QPixmap pm(size * 2);
	pm.setDevicePixelRatio(2);
	pm.fill(Qt::transparent);
	QPainter p(&pm);
	p.setRenderHint(QPainter::Antialiasing);
	const QRectF all(0, 0, size.width(), size.height());
	// 방송 화면 느낌의 배경
	QLinearGradient bg(all.topLeft(), all.bottomRight());
	bg.setColorAt(0, QColor(0x3b5a74));
	bg.setColorAt(1, QColor(0x6b4a63));
	p.fillRect(all, bg);
	if (key == QLatin1String("original")) { // 꾸미지 않은 유튜브 채팅 창 모양
		const QRectF panel = all.adjusted(8, size.height() * 0.3, -size.width() * 0.25, -6);
		p.setPen(Qt::NoPen);
		p.setBrush(Qt::white);
		p.drawRoundedRect(panel, 3, 3);
		QFont f = p.font();
		f.setPixelSize(int(size.height() / 11.0));
		p.setFont(f);
		const char *lines[][2] = {{"Viewer 1", "Welcome!"}, {"Viewer 2", "Hello 👋"}, {"Viewer 3", "Nice stream"}};
		const double rowH = panel.height() / 3.4;
		for (int i = 0; i < 3; ++i) {
			const double y = panel.top() + rowH * 0.3 + i * rowH;
			p.setPen(Qt::NoPen);
			p.setBrush(QColor(0xc4c7cc));
			p.drawEllipse(QRectF(panel.left() + 5, y + rowH * 0.15, rowH * 0.6, rowH * 0.6));
			const QRectF r(panel.left() + 5 + rowH * 0.85, y, panel.width(), rowH);
			p.setPen(QColor(0x606060));
			p.drawText(r, Qt::AlignLeft | Qt::AlignVCenter, QString::fromUtf8(lines[i][0]));
			p.setPen(QColor(0x0f0f0f));
			p.drawText(r.adjusted(p.fontMetrics().horizontalAdvance(QString::fromUtf8(lines[i][0])) + 6, 0, 0, 0), Qt::AlignLeft | Qt::AlignVCenter,
				   QString::fromUtf8(lines[i][1]));
		}
		return pm;
	}
	const QColor names[] = {QColor(0xffcc33), QColor(0x4dabf7), QColor(0xf783ac)};
	const char *texts[] = {"Welcome!", "Hello 👋", "Nice stream"};
	const double h = size.height() / 4.6, gap = h * 0.28, x0 = 8;
	QFont nameFont = p.font();
	nameFont.setPixelSize(int(h * 0.28));
	nameFont.setBold(true);
	QFont textFont = p.font();
	textFont.setPixelSize(int(h * 0.36));
	for (int i = 0; i < 3; ++i) {
		const double y = size.height() - 8 - (3 - i) * (h + gap) + gap;
		const double w = (size.width() - 2 * x0) * (0.62 + 0.12 * (i % 2));
		const QRectF box(x0 + h * 0.75, y, w - h * 0.75, h);
		const QColor c = names[i];
		// 프로필 (사진이 없으면 이름 색 동그라미 + 흰 테두리)
		if (key != QLatin1String("plain") && key != QLatin1String("line")) {
			p.setPen(QPen(QColor(255, 255, 255, 230), 1.2));
			p.setBrush(c);
			p.drawEllipse(QRectF(x0, y + 1, h * 0.6, h * 0.6));
		}
		QRectF inner = box.adjusted(h * 0.18, 0, -h * 0.1, 0);
		QColor textColor = Qt::white, nameColor = c;
		bool outline = false;
		p.setPen(Qt::NoPen);
		if (key == QLatin1String("bubble")) {
			p.setBrush(QColor(18, 20, 28, 200));
			p.drawRoundedRect(box, h * 0.3, h * 0.3);
		} else if (key == QLatin1String("card")) {
			p.setBrush(QColor(255, 255, 255, 240));
			p.drawRoundedRect(box, h * 0.12, h * 0.12);
			p.setBrush(c);
			p.drawRect(QRectF(box.left(), box.top(), h * 0.09, box.height()));
			textColor = QColor(0x1b1d24);
		} else if (key == QLatin1String("neon")) {
			for (int g = 4; g >= 1; --g) {
				p.setPen(QPen(QColor(c.red(), c.green(), c.blue(), 40), g * 2));
				p.setBrush(Qt::NoBrush);
				p.drawRoundedRect(box, h * 0.2, h * 0.2);
			}
			p.setPen(QPen(c, 1.5));
			p.setBrush(QColor(10, 8, 30, 210));
			p.drawRoundedRect(box, h * 0.2, h * 0.2);
		} else if (key == QLatin1String("glass")) {
			p.setPen(QPen(QColor(255, 255, 255, 110), 1));
			p.setBrush(QColor(255, 255, 255, 60));
			p.drawRoundedRect(box, h * 0.3, h * 0.3);
		} else if (key == QLatin1String("tag")) {
			p.setBrush(QColor(0, 0, 0, 160));
			p.drawRoundedRect(box, h * 0.1, h * 0.1);
			const QRectF pill(box.left() + 3, box.top() + h * 0.2, box.width() * 0.32, h * 0.6);
			p.setBrush(c);
			p.drawRoundedRect(pill, h * 0.08, h * 0.08);
			p.setFont(nameFont);
			p.setPen(QColor(0x111111));
			p.drawText(pill, Qt::AlignCenter, QStringLiteral("Viewer"));
			p.setFont(textFont);
			p.setPen(Qt::white);
			p.drawText(box.adjusted(box.width() * 0.32 + 8, 0, 0, 0), Qt::AlignVCenter | Qt::AlignLeft, QString::fromUtf8(texts[i]));
			continue;
		} else if (key == QLatin1String("line")) {
			QLinearGradient fade(box.left(), 0, box.right(), 0);
			fade.setColorAt(0, QColor(0, 0, 0, 150));
			fade.setColorAt(1, QColor(0, 0, 0, 0));
			p.setBrush(fade);
			p.drawRect(QRectF(x0, box.top(), box.width() + h * 0.75, box.height()));
			p.setBrush(c);
			p.drawRect(QRectF(x0, box.top(), h * 0.08, box.height()));
			inner = QRectF(x0 + h * 0.25, box.top(), box.width(), box.height());
			outline = true;
		} else if (key == QLatin1String("pop")) {
			p.setBrush(QColor(0, 0, 0, 60));
			p.drawRoundedRect(box.translated(0, 2.5), h * 0.45, h * 0.45);
			p.setBrush(c);
			p.drawRoundedRect(box, h * 0.45, h * 0.45);
			textColor = QColor(0x111111);
			nameColor = QColor(0x333333);
		} else { // plain
			inner = QRectF(x0, box.top(), box.width() + h, box.height());
			outline = true;
		}
		const QRectF nameRect(inner.left(), inner.top() + h * 0.08, inner.width(), h * 0.38);
		const QRectF textRect(inner.left(), inner.top() + h * 0.42, inner.width(), h * 0.5);
		const auto draw = [&](const QRectF &r, const QFont &f, const QColor &col, const QString &s) {
			p.setFont(f);
			if (outline) {
				p.setPen(QColor(0, 0, 0, 200));
				for (const QPointF d : {QPointF(1, 1), QPointF(-1, 1), QPointF(1, -1), QPointF(-1, -1)})
					p.drawText(r.translated(d), Qt::AlignLeft | Qt::AlignVCenter, s);
			}
			p.setPen(col);
			p.drawText(r, Qt::AlignLeft | Qt::AlignVCenter, s);
		};
		draw(nameRect, nameFont, nameColor, QStringLiteral("Viewer %1").arg(i + 1));
		draw(textRect, textFont, textColor, QString::fromUtf8(texts[i]));
	}
	return pm;
}

// 견본 타일 3개씩 3줄 (누르면 고름)
class ChatDesignPicker : public QWidget {
public:
	explicit ChatDesignPicker(QWidget *parent) : QWidget(parent)
	{
		auto *g = new QGridLayout(this);
		g->setContentsMargins(0, 0, 0, 0);
		g->setSpacing(6);
		group_ = new QButtonGroup(this);
		const auto &list = chatDesigns();
		for (int i = 0; i < int(list.size()); ++i) {
			auto *b = new QToolButton(this);
			b->setCheckable(true);
			b->setToolButtonStyle(Qt::ToolButtonTextUnderIcon);
			b->setIcon(QIcon(chatDesignSample(QString::fromLatin1(list[i].key), QSize(150, 84))));
			b->setIconSize(QSize(150, 84));
			b->setText(QString::fromLatin1(list[i].name));
			b->setProperty("design", QString::fromLatin1(list[i].key));
			b->setFocusPolicy(Qt::NoFocus);
			b->setStyleSheet(QStringLiteral("QToolButton{border:2px solid transparent;border-radius:6px;padding:3px}"
							// 밝은 창(입력 설정)과 어두운 창(입력 추가) 모두에서 읽히게 진한 파랑 + 흰 글자
							"QToolButton:checked{border-color:#4dabf7;background:#2b77c4;color:#ffffff;font-weight:700}"));
			b->setToolTip(QStringLiteral("Click to choose, double-click to see it large"));
			b->installEventFilter(this);
			group_->addButton(b, i);
			g->addWidget(b, i / 3, i % 3);
		}
		group_->button(0)->setChecked(true);
		connect(group_, &QButtonGroup::idClicked, this, [this]() {
			if (onChanged)
				onChanged(current());
		});
	}
	std::function<void(const QString &)> onChanged;
	QString current() const
	{
		QAbstractButton *b = group_->checkedButton();
		return b ? b->property("design").toString() : QStringLiteral("bubble");
	}
	// 모르는 값 · 빈 값이면 Bubble (오버레이 페이지의 기본 디자인과 같게)
	void setCurrent(const QString &key)
	{
		const QString want = key.isEmpty() ? QStringLiteral("bubble") : key;
		for (const QString &k : {want, QStringLiteral("bubble")})
			for (QAbstractButton *b : group_->buttons())
				if (b->property("design").toString() == k) {
					b->setChecked(true);
					return;
				}
	}

protected:
	// 더블클릭: 견본을 크게 보여 준다
	bool eventFilter(QObject *watched, QEvent *e) override
	{
		if (e->type() == QEvent::MouseButtonDblClick)
			if (auto *b = qobject_cast<QToolButton *>(watched)) {
				showLarge(b->property("design").toString(), b->text());
				return true;
			}
		return QWidget::eventFilter(watched, e);
	}
	void showLarge(const QString &key, const QString &name)
	{
		auto *d = new QDialog(window());
		d->setAttribute(Qt::WA_DeleteOnClose);
		d->setWindowTitle(QStringLiteral("Design: %1").arg(name));
		auto *l = new QVBoxLayout(d);
		auto *img = new QLabel(d);
		img->setPixmap(chatDesignSample(key, QSize(800, 450)));
		l->addWidget(img);
		auto *buttons = new QHBoxLayout();
		buttons->addStretch(1);
		auto *use = new QPushButton(QStringLiteral("Use This Design"), d);
		auto *close = new QPushButton(QStringLiteral("Close"), d);
		buttons->addWidget(use);
		buttons->addWidget(close);
		l->addLayout(buttons);
		connect(use, &QPushButton::clicked, d, [this, d, key]() {
			setCurrent(key);
			if (onChanged)
				onChanged(key);
			d->accept();
		});
		connect(close, &QPushButton::clicked, d, &QDialog::reject);
		d->show();
	}

private:
	QButtonGroup *group_;
};

} // namespace goyo::ui
