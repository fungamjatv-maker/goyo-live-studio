// SPDX-License-Identifier: GPL-2.0-or-later
#include "ui/Theme.h"

#include <QApplication>
#include <QFile>
#include <QGuiApplication>
#include <QHash>
#include <QHeaderView>
#include <QPainter>
#include <QPixmap>
#include <QProxyStyle>
#include <QStyleOption>
#include <QSvgRenderer>

namespace goyo::ui::theme {

QString styleSheet()
{
	// 스타일시트는 리소스 파일에 둔다 (MSVC는 16KB가 넘는 문자열 상수를 받지 못한다)
	static const QString sheet = [] {
		QFile file(QStringLiteral(":/theme.qss"));
		return file.open(QIODevice::ReadOnly) ? QString::fromUtf8(file.readAll()) : QString();
	}();
	return sheet;
}

namespace {

// macOS 기본 스타일은 자체 그림자만큼 위젯을 밀어 배치한다 (체크박스가 입력 칸보다 2px 왼쪽 등).
// 모양은 모두 스타일시트로 그리므로 밀지 않고 격자에 똑바로 맞춘다. 표 제목은 내용과 같은 왼쪽 정렬
class AlignedStyle : public QProxyStyle {
public:
	QRect subElementRect(SubElement element, const QStyleOption *option, const QWidget *widget) const override
	{
		switch (element) {
		case SE_CheckBoxLayoutItem:
		case SE_ComboBoxLayoutItem:
		case SE_DateTimeEditLayoutItem:
		case SE_LabelLayoutItem:
		case SE_PushButtonLayoutItem:
		case SE_RadioButtonLayoutItem:
		case SE_SliderLayoutItem:
		case SE_SpinBoxLayoutItem:
		case SE_ToolButtonLayoutItem:
		case SE_FrameLayoutItem:
		case SE_GroupBoxLayoutItem:
			return option->rect;
		default:
			return QProxyStyle::subElementRect(element, option, widget);
		}
	}
	using QProxyStyle::polish;
	void polish(QWidget *widget) override
	{
		QProxyStyle::polish(widget);
		if (auto *header = qobject_cast<QHeaderView *>(widget))
			header->setDefaultAlignment(Qt::AlignLeft | Qt::AlignVCenter);
	}
};

} // namespace

void install()
{
	QApplication::setStyle(new AlignedStyle()); // QApplication이 소유
	qApp->setStyleSheet(styleSheet());
}

QIcon icon(const QString &name, const QColor &color)
{
	static QHash<QString, QIcon> cache;
	const QString key = name + color.name(QColor::HexArgb);
	if (auto it = cache.constFind(key); it != cache.constEnd())
		return *it;

	QFile file(QStringLiteral(":/icons/%1.svg").arg(name));
	if (!file.open(QIODevice::ReadOnly))
		return {};
	QByteArray svg = file.readAll();
	svg.replace("currentColor", color.name(QColor::HexRgb).toUtf8());

	QSvgRenderer renderer(svg);
	QIcon result;
	for (int size : {16, 20, 24, 32, 40, 48, 64}) {
		QPixmap pixmap(size, size);
		pixmap.fill(Qt::transparent);
		QPainter painter(&pixmap);
		renderer.render(&painter);
		painter.end();
		result.addPixmap(pixmap);
	}
	cache.insert(key, result);
	return result;
}

} // namespace goyo::ui::theme
