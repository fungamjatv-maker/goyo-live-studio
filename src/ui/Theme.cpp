// SPDX-License-Identifier: GPL-2.0-or-later
#include "ui/Theme.h"

#include <QFile>
#include <QGuiApplication>
#include <QHash>
#include <QPainter>
#include <QPixmap>
#include <QSvgRenderer>

namespace goyo::ui::theme {

QString styleSheet()
{
	return QStringLiteral(R"(
QWidget {
	color: #e8eaf0;
	font-size: 13px;
}
QMainWindow, QWidget#Central {
	background-color: #12131a;
}
QToolTip {
	color: #e8eaf0;
	background-color: #262935;
	border: 1px solid #3a3e4c;
}

/* ---------- 공통 버튼 ---------- */
QPushButton, QToolButton {
	background-color: qlineargradient(x1:0, y1:0, x2:0, y2:1, stop:0 #2f333f, stop:1 #252832);
	border: 1px solid #454b5a;
	border-radius: 4px;
	padding: 4px 12px;
	font-weight: 600;
}
QPushButton:hover, QToolButton:hover {
	background-color: qlineargradient(x1:0, y1:0, x2:0, y2:1, stop:0 #3a3f4d, stop:1 #2d313c);
	border-color: #5a6172;
}
QPushButton:pressed, QToolButton:pressed {
	background-color: #1f222b;
}
QPushButton:checked {
	background-color: #8b5cf6;
	border-color: #a07dff;
	color: #ffffff;
}
QPushButton:disabled, QToolButton:disabled {
	color: #646a78;
	border-color: #343844;
	background-color: #1f2129;
}

/* ---------- 상단 메뉴 바 ---------- */
QWidget#TopBar {
	background-color: #14151c;
	border-bottom: 1px solid #2a2d38;
}
QLabel#LogoGoyo {
	font-size: 21px;
	font-weight: 800;
	color: #ffffff;
}
QLabel#LogoStudio {
	font-size: 21px;
	font-weight: 800;
	font-style: italic;
	color: #a585ff;
}
QLabel#TopSeparator {
	color: #4a4f5c;
	font-size: 18px;
}
QToolButton#ProjectSelector {
	background: transparent;
	border: none;
	font-size: 15px;
	font-weight: 600;
	padding: 2px 6px;
}
QToolButton#ProjectSelector::menu-indicator {
	image: none;
}
QPushButton[role="file"] {
	padding: 4px 12px;
	font-weight: 500;
}
QPushButton#Rehearsal {
	background: transparent;
	border: 1.5px solid #8b5cf6;
	border-radius: 13px;
	padding: 3px 14px;
}
QPushButton#Rehearsal:checked {
	background-color: #3b2a6b;
	color: #ffffff;
}
QPushButton[role="tab"] {
	min-width: 72px;
	font-size: 14px;
	padding: 4px 14px;
}
QPushButton[role="window"] {
	background: transparent;
	border: none;
	padding: 4px;
}

/* ---------- PREVIEW / PROGRAM 모니터 ---------- */
QFrame#Monitor {
	background-color: #0e0f14;
	border-radius: 6px;
}
QFrame#Monitor[kind="preview"] {
	border: 1px solid #f07d0a;
}
QFrame#Monitor[kind="program"] {
	border: 1px solid #2ea03c;
}
QWidget#MonitorHeader[kind="preview"] {
	background-color: #f07d0a;
	border-top-left-radius: 5px;
	border-top-right-radius: 5px;
}
QWidget#MonitorHeader[kind="program"] {
	background-color: #2ea03c;
	border-top-left-radius: 5px;
	border-top-right-radius: 5px;
}
QLabel#MonitorTitle {
	color: #ffffff;
	font-size: 16px;
	font-weight: 700;
}
QWidget#MonitorFooter {
	background-color: #1a1c24;
	border-bottom-left-radius: 5px;
	border-bottom-right-radius: 5px;
}
QLabel#Timecode {
	font-family: "Menlo", "Consolas", monospace;
	font-size: 13px;
	font-weight: 600;
}
QToolButton[role="icon"] {
	background: transparent;
	border: none;
	padding: 2px;
}
QToolButton[role="icon"]:hover {
	background-color: rgba(255, 255, 255, 0.12);
	border-radius: 4px;
}
QToolButton[role="icon"]:checked {
	background-color: rgba(255, 255, 255, 0.22);
	border-radius: 4px;
}
QToolButton[role="boxed"] {
	padding: 2px 6px;
}

/* ---------- 볼륨 슬라이더 ---------- */
QSlider#Volume::groove:horizontal {
	height: 4px;
	background: #4a4f5c;
	border-radius: 2px;
}
QSlider#Volume::sub-page:horizontal {
	background: #e8eaf0;
	border-radius: 2px;
}
QSlider#Volume::handle:horizontal {
	background: #ffffff;
	width: 14px;
	height: 14px;
	margin: -5px 0;
	border-radius: 7px;
}

/* ---------- 전환 패널 ---------- */
QPushButton[role="transition"], QToolButton[role="transition"] {
	min-height: 26px;
	font-size: 14px;
	font-weight: 600;
	padding: 2px 6px;
}
QToolButton[role="transition"] {
	padding-right: 22px;
}
QToolButton[role="transition"]::menu-button {
	width: 20px;
	border-left: 1px solid #454b5a;
}
QToolButton[role="transition"]::menu-arrow {
	image: url(:/icons/chevron-down-light.svg);
	width: 10px;
	height: 10px;
}
QPushButton#FTB[active="true"] {
	background-color: #c0392b;
	border-color: #e05a4b;
}
QPushButton[role="number"] {
	min-width: 26px;
	max-width: 30px;
	min-height: 26px;
	padding: 0;
	font-size: 15px;
}
QPushButton[role="number"][state="preview"] {
	border: 2px solid #f07d0a;
}
QPushButton[role="number"][state="program"] {
	border: 2px solid #2ea03c;
}
QComboBox {
	background-color: #1f222b;
	border: 1px solid #454b5a;
	border-radius: 4px;
	padding: 3px 8px;
	font-size: 13px;
}
QComboBox::drop-down {
	border: none;
	width: 20px;
}
QComboBox::down-arrow {
	image: url(:/icons/chevron-down-light.svg);
	width: 12px;
	height: 12px;
}
QComboBox QAbstractItemView {
	background-color: #1f222b;
	selection-background-color: #8b5cf6;
	border: 1px solid #454b5a;
}
QMenu {
	background-color: #1f222b;
	border: 1px solid #454b5a;
	padding: 4px;
}
QMenu::item {
	padding: 5px 18px;
	border-radius: 3px;
}
QMenu::item:selected {
	background-color: #8b5cf6;
}
QMenu::indicator {
	width: 10px;
	height: 10px;
}

/* T-bar: 가로 트랙 + 세로 손잡이(파란 띠) */
QSlider#TBar::groove:horizontal {
	height: 6px;
	background: #3a3e4a;
	border: 1px solid #4d5262;
	border-radius: 3px;
}
QSlider#TBar::handle:horizontal {
	width: 20px;
	margin: -24px 0;
	border-radius: 4px;
	border: 1px solid #8a909e;
	background: qlineargradient(x1:0, y1:0, x2:0, y2:1,
		stop:0 #d9dce3, stop:0.44 #b8bcc6, stop:0.45 #2f9be0, stop:0.55 #2f9be0, stop:0.56 #b8bcc6, stop:1 #9ca1ad);
}

/* ---------- 이후 단계 영역 ---------- */
QFrame[role="placeholder"] {
	background-color: #171920;
	border: 1px dashed #2c2f3b;
	border-radius: 6px;
}
QLabel[role="placeholder"] {
	color: #4d5260;
	font-size: 13px;
}
)");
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
