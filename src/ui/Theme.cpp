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
	return QStringLiteral(R"(
QWidget {
	color: #eceff2;
	font-size: 12px;
}
QMainWindow, QWidget#Central {
	background-color: #1e2328;
}
QToolTip {
	color: #e8e8e8;
	background-color: #293038;
	border: 1px solid #4a5663;
}

/* ---------- 공통 버튼 (vMix: 납작한 회색, 모서리 거의 없음) ---------- */
QPushButton, QToolButton {
	background-color: #293038;
	border: 1px solid #3e4854;
	border-radius: 2px;
	padding: 3px 10px;
	color: #eceff2;
}
QPushButton:hover, QToolButton:hover {
	background-color: #343d47;
	border-color: #607081;
}
QPushButton:pressed, QToolButton:pressed {
	background-color: #1a1f24;
}
QPushButton:checked {
	background-color: #006400;
	border-color: #2c8a2c;
	color: #ffffff;
}
QPushButton:disabled, QToolButton:disabled {
	color: #66707b;
	border-color: #323b44;
	background-color: #22282e;
}

/* ---------- 상단 바 ---------- */
QWidget#TopBar {
	background-color: #0a0f14;
	border-bottom: 1px solid #293038;
}
QLabel#LogoGoyo {
	font-size: 12px;
	font-weight: 800;
	color: #f0f0f0;
	letter-spacing: 1px;
}
QToolButton#ProjectSelector {
	background: transparent;
	border: none;
	font-size: 12px;
	font-weight: 600;
	color: #bdbdbd;
	padding: 2px 4px;
}
QToolButton#ProjectSelector::menu-indicator { image: none; }
QPushButton[role="file"], QToolButton[role="topMenu"] {
	background-color: #293038;
	border: 1px solid #3e4854;
	border-radius: 0;
	padding: 0 12px;
	color: #f0f3f6;
	font-weight: 600;
}
QPushButton[role="file"]:hover, QToolButton[role="topMenu"]:hover {
	background-color: #343d47;
	border-color: #3e4854;
}
QToolButton[role="topMenu"]::menu-indicator { image: none; width: 0; }
QToolButton[role="topMenu"][split="true"] { padding-right: 26px; }
QToolButton[role="topMenu"][split="true"]::menu-button { subcontrol-origin: padding; subcontrol-position: right center; border: none; border-left: 1px solid #3e4854; width: 16px; }
QToolButton[role="topMenu"][split="true"]::menu-arrow { image: url(:/icons/chevron-down-light.svg); width: 9px; height: 9px; }
QPushButton[role="corner"] { background-color: #293038; border: 1px solid #3e4854; border-radius: 0; font-size: 12px; font-weight: 600; padding: 2px 8px; }
QPushButton[role="corner"]:hover { background-color: #343d47; }
QPushButton[role="corner"]:checked { background-color: #b3261e; }
QToolButton#TileClose { border: none; border-radius: 0; background-color: rgba(30, 35, 40, 0.28); color: #ffffff; font-size: 10px; padding: 0; }
QToolButton#TileClose:hover { background-color: #b3261e; }
QLabel#OutputAlert { background-color: #c62828; color: #ffffff; font-size: 11px; font-weight: 800; padding: 0 8px; }
QPushButton[role="window"] {
	background: transparent;
	border: none;
	padding: 4px;
}

/* ---------- PREVIEW / OUTPUT 모니터 ---------- */
QFrame#Monitor {
	background-color: #000000;
	border: 1px solid #323b44;
}
QWidget#MonitorHeader[kind="preview"] { background-color: #ff8c00; }
QWidget#MonitorHeader[kind="program"] { background-color: #006400; }
QLabel#MonitorNumber {
	color: #ffffff;
	font-size: 12px;
	font-weight: 700;
	background-color: rgba(30, 35, 40, 0.28);
}
QLabel#MonitorLabel { color: rgba(255, 255, 255, 0.75); font-size: 10px; font-weight: 700; letter-spacing: 1px; }
QLabel#MonitorTitle {
	color: #ffffff;
	font-size: 12px;
	font-weight: 600;
}
QWidget#MonitorFooter {
	background-color: #1e2328;
	border-top: 1px solid #293038;
}
QLabel#Timecode {
	font-family: "Menlo", "Consolas", monospace;
	font-size: 11px;
	color: #cfcfcf;
}
QLabel#Timecode[slides="true"] { font-size: 16px; font-weight: 700; color: #ffffff; padding: 0 8px; }
QToolButton[role="icon"] {
	background: transparent;
	border: none;
	padding: 2px;
}
QToolButton[role="icon"]:hover {
	background-color: rgba(255, 255, 255, 0.14);
}
QToolButton[role="icon"]:checked {
	background-color: rgba(255, 255, 255, 0.26);
}
QToolButton[role="icon"]:disabled {
	background: transparent;
}

/* ---------- 볼륨·위치 슬라이더 ---------- */
QSlider#Volume::groove:horizontal, QSlider#Position::groove:horizontal {
	height: 3px;
	background: #343d47;
}
QSlider#Volume::sub-page:horizontal { background: #d8d8d8; }
QSlider#Position::sub-page:horizontal { background: #3d8bfd; }
QSlider#Volume::handle:horizontal, QSlider#Position::handle:horizontal {
	background: #e8e8e8;
	width: 8px;
	margin: -5px 0;
	border-radius: 1px;
}
QSlider#Position::groove:horizontal:disabled { background: #293038; }
QSlider#Position::handle:horizontal:disabled { background: #3e4854; }

/* ---------- 전환 버튼 열 (vMix: 푸른 회색 버튼을 세로로) ---------- */
QPushButton[role="transition"], QToolButton[role="transition"] {
	font-size: 12px;
	font-weight: 700;
	border-radius: 0;
	padding: 1px 6px;
	background-color: #404b56;
	border: 1px solid #607081;
	color: #eef2f7;
}
QPushButton[role="transition"]:hover, QToolButton[role="transition"]:hover {
	background-color: #4d5a67;
}
QPushButton[role="transition"]:disabled, QToolButton[role="transition"]:disabled {
	background-color: #293038;
	border-color: #3e4854;
	color: #6e7883;
}
QToolButton[role="transition"] { padding-right: 20px; }
QToolButton[role="transition"]::menu-button {
	subcontrol-origin: padding;
	subcontrol-position: right center;
	width: 18px;
	border: none;
	border-left: 1px solid #607081;
}
QToolButton[role="transition"]::menu-arrow {
	image: url(:/icons/chevron-down-light.svg);
	width: 9px;
	height: 9px;
}
QPushButton#FTB[active="true"] {
	background-color: #b3261e;
	border-color: #d9463d;
}
QPushButton[role="number"] {
	min-width: 24px;
	max-width: 30px;
	min-height: 22px;
	padding: 0;
	font-size: 12px;
	font-weight: 700;
	border-radius: 0;
	background-color: #404b56;
	border-color: #607081;
}
QPushButton[role="number"]:hover { background-color: #4d5a67; }
QPushButton[role="number"][state="preview"] { background-color: #ff8c00; border-color: #ffb04d; color: #ffffff; }
QPushButton[role="number"][state="program"] { background-color: #006400; border-color: #2c8a2c; color: #ffffff; }
QComboBox {
	background-color: #293038;
	min-height: 18px;
	border: 1px solid #3e4854;
	border-radius: 2px;
	padding: 2px 7px;
	font-size: 12px;
}
QComboBox:disabled { background-color: #242a30; border-color: #323b44; color: #6e7883; }
QComboBox::drop-down { border: none; width: 18px; }
QComboBox::down-arrow {
	image: url(:/icons/chevron-down-light.svg);
	width: 10px;
	height: 10px;
}
QComboBox QAbstractItemView {
	background-color: #293038;
	selection-background-color: #0b63ce;
	border: 1px solid #3e4854;
}
QMenu {
	background-color: #293038;
	border: 1px solid #3e4854;
	padding: 3px;
}
QMenu::item {
	padding: 4px 18px;
}
QMenu::item:selected { background-color: #0b63ce; }
QMenu::item:disabled { color: #6e7883; }
QMenu::separator { height: 1px; background: #3e4854; margin: 3px 6px; }
QMenu::indicator { width: 10px; height: 10px; }

/* T-bar: 가로 트랙 + 세로 손잡이 (vMix처럼 파란 줄) */
QSlider#TBar::groove:horizontal {
	height: 4px;
	background: #0a0f14;
	border: 1px solid #8d9aa8;
}
QSlider#TBar::handle:horizontal {
	width: 18px;
	margin: -18px 0;
	border-radius: 2px;
	border: 1px solid #6e6e6e;
	background: qlineargradient(x1:0, y1:0, x2:0, y2:1,
		stop:0 #d6d6d6, stop:0.44 #a9a9a9, stop:0.45 #3d8bfd, stop:0.55 #3d8bfd, stop:0.56 #a9a9a9, stop:1 #8a8a8a);
}

/* 현재 시간 · ON AIR 상자 (D-053): 빨간 테두리 + 빨간 둥근 이름표 + 빨간 큰 숫자 */
QFrame[clockBox="true"] {
	background-color: #0a0f14;
	border: 1px solid #8c1f1f;
	border-radius: 5px;
}
QFrame[clockBox="true"] QLabel#ClockPill {
	background-color: #ff4540;
	color: #ffffff;
	border-radius: 8px;
	font-size: 10px;
	font-weight: 800;
	letter-spacing: 1px;
}
QFrame[clockBox="true"] QLabel#ClockTime {
	color: #ff4540;
	font-size: 22px;
	font-weight: 700;
	background: transparent;
	letter-spacing: 1px;
}
/* 송출 전: 회색 */
QFrame#OnAirBox[live="false"] { border-color: #3e4854; }
QFrame#OnAirBox[live="false"] QLabel#ClockPill { background-color: #3e4854; color: #a8b1ba; }
QFrame#OnAirBox[live="false"] QLabel#ClockTime { color: #5d6771; }

/* ---------- 입력 영역 ---------- */
QLineEdit {
	background-color: #12171c;
	border: 1px solid #3e4854;
	border-radius: 2px;
	padding: 3px 6px;
	selection-background-color: #0b63ce;
	selection-color: #ffffff;
}
QLineEdit:focus { border-color: #3d8bfd; }
QScrollArea#InputScroll {
	background-color: #1e2328;
	border: 1px solid #293038;
}
QWidget#InputGrid { background: transparent; }
QLabel#InputEmptyHint {
	color: #66707b;
	font-size: 12px;
}
QFrame#InputTile {
	background-color: #1e2328;
	border: 1px solid #323b44;
}
QFrame#InputTile[state="preview"] { border: 1px solid #ff8c00; }
QFrame#InputTile[state="program"] { border: 1px solid #006400; }
QWidget#TileHeader { background-color: #343d47; }
QWidget#TileHeader[state="preview"] { background-color: #ff8c00; }
QWidget#TileHeader[state="program"] { background-color: #006400; }
QLabel#TileNumber {
	color: #ffffff;
	font-size: 11px;
	font-weight: 700;
	padding: 0 4px;
	background-color: rgba(30, 35, 40, 0.28);
}
QLabel#TileTitle {
	font-size: 11px;
	color: #ffffff;
}
QWidget#TileRow, QWidget#TileFooter { background-color: #1e2328; }
QWidget#MixSide { background-color: #1e2328; }
QLabel#MixHead { color: #ffffff; padding-left: 4px; }
QPushButton[role="tileAction"], QPushButton[role="tileAudio"], QPushButton[role="overlay"] {
	min-height: 17px;
	max-height: 18px;
	padding: 0 2px;
	font-size: 10px;
	border-radius: 1px;
	background-color: #293038;
	border: 1px solid #3e4854;
}
QPushButton[role="tileAction"]:hover, QPushButton[role="tileAudio"]:hover, QPushButton[role="overlay"]:hover {
	background-color: #343d47;
}
QPushButton[role="tileAction"]:disabled, QPushButton[role="tileAudio"]:disabled, QPushButton[role="overlay"]:disabled {
	background-color: #22282e;
	border-color: #323b44;
	color: #5d6771;
}
QPushButton[role="overlay"] { min-width: 16px; padding: 0; }
QPushButton[role="overlay"][on="true"] { background-color: #006400; border-color: #2c8a2c; color: #ffffff; }
QPushButton[role="tileAudio"]:checked { background-color: #006400; border-color: #2c8a2c; color: #ffffff; }
QPushButton[role="tileAction"]:checked { background-color: #006400; border-color: #2c8a2c; color: #ffffff; }
QToolButton#TileMore, QToolButton#TileGear {
	min-height: 17px;
	max-height: 18px;
	min-width: 18px;
	max-width: 20px;
	padding: 0;
	font-size: 10px;
	border-radius: 1px;
	background-color: #293038;
	border: 1px solid #3e4854;
}
QToolButton#TileMore:hover, QToolButton#TileGear:hover { background-color: #343d47; }
QToolButton#TileGear[tag="red"] { background-color: #8b0000; border-color: #b83030; }
QToolButton#TileGear[tag="green"] { background-color: #006400; border-color: #2c8a2c; }
QToolButton#TileGear[tag="orange"] { background-color: #ff8c00; border-color: #ffb04d; }
QToolButton#TileGear[tag="purple"] { background-color: #800080; border-color: #b040b0; }
QToolButton#TileGear[tag="aqua"] { background-color: #0087ff; border-color: #5cb3ff; }
QToolButton#TileGear[tag="blue"] { background-color: #191970; border-color: #4a4ab0; }
QWidget#CategoryBar { background: transparent; }
QToolButton#CategoryTab {
	min-width: 20px;
	max-width: 20px;
	min-height: 16px;
	max-height: 16px;
	padding: 0;
	color: #ffffff;
	font-size: 10px;
	font-weight: 700;
	border: 1px solid rgba(0, 0, 0, 0.6);
	border-radius: 0;
}
QToolButton#CategoryTab[named="true"] { max-width: 140px; padding: 0 6px; }
QToolButton#CategoryTab:checked { border: 2px solid #ffffff; }
QToolButton#CategoryTab[dropTarget="true"] { border: 2px dashed #ffffff; }
QToolButton#CategoryTab[tag="all"] { background-color: #4a5663; }
QToolButton#CategoryTab[tag="red"] { background-color: #8b0000; }
QToolButton#CategoryTab[tag="green"] { background-color: #006400; }
QToolButton#CategoryTab[tag="orange"] { background-color: #ff8c00; }
QToolButton#CategoryTab[tag="purple"] { background-color: #800080; }
QToolButton#CategoryTab[tag="aqua"] { background-color: #0087ff; }
QToolButton#CategoryTab[tag="blue"] { background-color: #191970; }
QToolButton#CategoryTab[tag="search"] { background-color: #293038; border-color: #3e4854; }
QToolButton#CategoryTab[tag="search"]:checked { border: 2px solid #ffffff; }

/* ---------- 오른쪽 패널: 오디오 믹서 (vMix) ---------- */
QFrame#RightPanel {
	background-color: #1e2328;
	border: 1px solid #293038;
}
QWidget#PanelTabBar {
	background-color: #1e2328;
	border-bottom: 2px solid #006400;
}
QPushButton[role="panelTab"] {
	min-height: 20px;
	padding: 1px 10px;
	font-size: 11px;
	font-weight: 700;
	border: none;
	border-radius: 0;
	background-color: #293038;
	color: #a8b1ba;
}
QPushButton[role="panelTab"]:hover { background-color: #343d47; }
QPushButton[role="panelTab"]:checked { background-color: #006400; color: #ffffff; }
QToolButton[role="topMenu"][update="true"] { color: #5fe07c; }
QTextBrowser#UpdateNotes {
	background-color: #1e2328;
	color: #e6e6e6;
	border: 1px solid #3e4854;
	font-size: 12px;
	padding: 4px;
}
QToolButton#PanelPin {
	min-width: 20px; max-width: 20px;
	min-height: 20px; max-height: 20px;
	padding: 0;
	border: none;
	background-color: #293038;
}
QToolButton#PanelPin:hover { background-color: #343d47; }
QToolButton#PanelPin:checked { background-color: #006400; }
QWidget#DetachedWindow { background-color: #0a0f14; }
QWidget#MixerPage { background: transparent; }
QScrollArea#MixerScroll, QWidget#MixerStrips { background: transparent; }
QFrame#MixerStrip {
	background-color: #1e2328;
	border: 1px solid #323b44;
}
QLabel#StripName {
	font-size: 11px;
	color: #e8e8e8;
	background-color: #0a0f14;
	border-bottom: 1px solid #323b44;
}
QFrame#MixerStrip[live="true"] QLabel#StripName { color: #5fe07c; }
QLabel#ChannelTag { color: #c8c8c8; font-size: 10px; font-weight: 700; background: #293038; border-radius: 2px; }
QLabel#StripName[master="true"] { background-color: #006400; color: #ffffff; font-weight: 700; }
QSlider#Pan::groove:horizontal {
	height: 2px;
	background: #0a0f14;
	border: 1px solid #323b44;
}
QSlider#Pan::handle:horizontal {
	background: qlineargradient(x1:0, y1:0, x2:0, y2:1, stop:0 #d8d8d8, stop:1 #9a9a9a);
	border: 1px solid #607081;
	width: 6px;
	margin: -5px 0;
	border-radius: 1px;
}
QSlider#Fader::groove:vertical {
	width: 3px;
	background: #0a0f14;
	border: 1px solid #323b44;
}
QSlider#Fader::handle:vertical {
	background: qlineargradient(x1:0, y1:0, x2:0, y2:1, stop:0 #e6e6e6, stop:0.45 #c4c4c4, stop:0.5 #242a30, stop:0.55 #c4c4c4, stop:1 #a6a6a6);
	border: 1px solid #6e6e6e;
	height: 12px;
	width: 20px;
	margin: 0 -9px;
	border-radius: 1px;
}
QSlider#Fader::handle:vertical:disabled { background: #343d47; border-color: #3e4854; }
QToolButton[role="stripTool"], QToolButton[role="stripSolo"], QToolButton[role="stripAfv"], QToolButton[role="stripAudio"] {
	padding: 0;
	font-size: 11px;
	font-weight: 700;
	border-radius: 1px;
	background-color: #293038;
	border: 1px solid #3e4854;
}
QToolButton[role="stripTool"]:hover, QToolButton[role="stripSolo"]:hover, QToolButton[role="stripAfv"]:hover,
QToolButton[role="stripAudio"]:hover { background-color: #343d47; }
QToolButton[role="stripTool"]::menu-indicator { image: none; width: 0; }
QToolButton[role="stripSolo"]:checked { background-color: #d4a514; border-color: #f0c53a; color: #1a1a1a; }
QToolButton[role="stripAfv"] { color: #e09a2c; }
QToolButton[role="stripAfv"]:checked { background-color: #006400; border-color: #2c8a2c; color: #ffb648; }
QToolButton[role="stripAudio"] { background-color: #7a2020; border-color: #a33030; }
QToolButton[role="stripAudio"]:checked { background-color: #006400; border-color: #2c8a2c; }
QFrame#AudioInfoPopup { background-color: #242a30; border: 1px solid #3e4854; }
QToolButton#AudioInfo { font-family: "Georgia", serif; font-style: italic; font-size: 12px; }
QToolButton#BusDevice[on="true"], QToolButton#Headphones[on="true"] { background-color: #006400; border-color: #2c8a2c; }
QPushButton[role="stripBus"] {
	min-height: 19px;
	max-height: 20px;
	padding: 0;
	font-size: 11px;
	font-weight: 700;
	border-radius: 1px;
	background-color: #293038;
	border: 1px solid #3e4854;
}
QPushButton[role="stripBus"]:checked { background-color: #006400; border-color: #2c8a2c; color: #ffffff; }

/* ---------- 송출 채널 목록 (D-025) ---------- */
QFrame#ChannelList {
	background-color: #1e2328;
	border: none;
}
QScrollArea#ChannelScroll, QWidget#ChannelBody { background: transparent; }
QFrame#ChannelRow { background: transparent; border-bottom: 1px solid #293038; }
QFrame#ChannelRow[full="true"] {
	background-color: #242a30;
	border: 1px solid #323b44;
}
QLabel#ChannelName { font-size: 12px; font-weight: 600; }
QLabel#ChannelState { font-size: 11px; font-weight: 700; color: #4fd06a; }
QLabel#ChannelState[tone="live"] { color: #ff4d4f; }
QLabel#ChannelState[tone="warn"] { color: #f5a524; }
QLabel#ChannelState[tone="off"] { color: #7a8590; }
QLabel#ChannelDetail { color: #b4b4b4; font-size: 11px; }
QLabel#ChannelDetail[sub="true"] { color: #8a949e; font-size: 11px; padding-left: 52px; }
QLabel#ChannelError { color: #ff8a8a; font-size: 11px; padding-left: 26px; }
QToolButton[role="channelGear"] { background: transparent; border: none; padding: 2px 4px; }
QToolButton[role="channelGear"]:hover { background-color: #343d47; }
QPushButton[role="channelToggle"] {
	background-color: #1f4a2a;
	border: 1px solid #006400;
	color: #d6f5dc;
	font-weight: 700;
	padding: 2px 10px;
}
QPushButton[role="channelToggle"][live="true"] {
	background-color: #4a1d1d;
	border-color: #d9463d;
	color: #ffd9da;
}
QPushButton[role="channelAdd"] {
	background-color: #0b63ce;
	border: 1px solid #3d8bfd;
	color: #ffffff;
	font-weight: 700;
	padding: 3px 10px;
}
QPushButton[role="channelAdd"]:hover { background-color: #3a7fd2; }

/* ---------- 상태바 (vMix 맨 아래 한 줄) ---------- */
QWidget#BottomToolbar { background-color: #0a0f14; }
QFrame#StatusBar { background-color: #0a0f14; border-top: 1px solid #293038; }
QLabel#StatusItem { color: #e4e8ec; font-size: 11px; }
QToolButton#StatusFormat { color: #00ff00; font-size: 11px; font-weight: 700; background: transparent; border: none; border-radius: 2px; padding: 1px 4px; }
QToolButton#StatusFormat:hover, QToolButton#StatusFormat:open { background-color: #323b44; }
QToolButton#StatusFormat::menu-indicator { image: none; width: 0; }
QLabel#StatusDot { color: #00d000; font-size: 10px; }
QLabel#StatusSep { color: #3e4854; }
QLabel#StatusItem[tone="warn"], QToolButton#StatusFormat[tone="warn"], QLabel#StatusDot[tone="warn"] { color: #f5a524; }
QLabel#StatusItem[tone="bad"], QToolButton#StatusFormat[tone="bad"], QLabel#StatusDot[tone="bad"] { color: #ff4d4f; }

/* 자막 편집 창: 템플릿 목록 */
QListWidget#TitleList, QListWidget#PresetList {
	background-color: #1e2328; color: #eceff2;
	border: 1px solid #323b44; outline: none;
}
QListWidget#TitleList::item, QListWidget#PresetList::item { padding: 6px 8px; border-bottom: 1px solid #293038; color: #c8c8c8; }
QListWidget#TitleList::item:hover, QListWidget#PresetList::item:hover { background-color: #293038; }
QListWidget#TitleList::item:selected, QListWidget#PresetList::item:selected { background-color: #0b63ce; color: #ffffff; }
QListWidget#PresetList::item { padding: 4px 8px; }

/* 플레이리스트 창 (9단계) · 매크로 창 (10단계) */
QTableWidget#PlaylistTable {
	background-color: #1e2328; color: #eceff2; border: 1px solid #323b44; gridline-color: #293038;
	selection-background-color: #0b63ce; selection-color: #ffffff;
}
QLabel#PlaylistStatus { color: #c8c8c8; }
QListWidget#MacroList { background-color: #1e2328; border: 1px solid #323b44; color: #c8c8c8; }
QListWidget#MacroList::item { padding: 6px 8px; border-bottom: 1px solid #293038; }
QListWidget#MacroList::item:hover { background-color: #293038; }
QListWidget#MacroList::item:selected { background-color: #0b63ce; color: #ffffff; }
QLabel#MacroNote { color: #8a949e; }
QLabel#MacroNote[tone="warn"] { color: #f0b44c; }
QPushButton#PlaylistStart[tone="live"] { background-color: #006400; border-color: #2c8a2c; color: #ffffff; font-weight: 700; }

/* ---------- 하단 툴바 (vMix: 톱니 + 버튼) ---------- */
QToolButton#AddInput {
	background-color: #293038;
	border: 1px solid #3e4854;
	font-size: 12px;
	font-weight: 700;
	padding: 2px 10px;
}
QToolButton#AddInput:hover { background-color: #343d47; }
QToolButton#AddInput::menu-button { border: none; border-left: 1px solid #3e4854; width: 16px; }
QToolButton#AddInput::menu-arrow { image: url(:/icons/chevron-down-light.svg); width: 9px; height: 9px; }
QToolButton#AddInput::menu-indicator {
	image: url(:/icons/chevron-down-light.svg);
	subcontrol-position: right center;
	subcontrol-origin: padding;
	width: 10px;
	right: 4px;
}
QWidget#ToolGroup {
	background-color: #293038;
	border: 1px solid #3e4854;
}
QPushButton[role="tool"] {
	background: transparent;
	border: none;
	border-radius: 0;
	font-size: 12px;
	font-weight: 600;
	text-align: center;
	padding: 2px 8px;
}
QPushButton[role="tool"]:hover { background-color: #343d47; }
QPushButton[role="tool"]:disabled { background: transparent; color: #5d6771; }
QToolButton[role="toolGear"] {
	background: transparent;
	border: none;
	border-right: 1px solid #3e4854;
	border-radius: 0;
	padding: 2px 6px;
}
QToolButton[role="toolGear"]:hover { background-color: #343d47; }
QToolButton[role="toolGear"]:disabled { background: transparent; }
QToolButton[role="toolDrop"] {
	background: transparent;
	border: none;
	border-left: 1px solid #3e4854;
	border-radius: 0;
	padding: 2px 5px;
}
QToolButton[role="toolDrop"]::menu-indicator { image: none; width: 0; }
QPushButton#StreamButton { color: #eceff2; }
QPushButton#RecordButton[tone="live"], QPushButton#IsoButton[tone="live"] { background-color: #b3261e; color: #ffffff; font-weight: 700; }
QPushButton#StreamButton[tone="live"] { background-color: #b3261e; color: #ffffff; font-weight: 700; }
QPushButton#ExternalButton[tone="live"], QPushButton#PlaylistButton[tone="live"], QPushButton#MacroButton[tone="live"] {
	background-color: #006400; color: #ffffff; font-weight: 700;
}
QPushButton#RecordButton[tone="warn"], QPushButton#StreamButton[tone="warn"], QPushButton#IsoButton[tone="warn"] {
	background-color: #8a5a0c; color: #ffffff; font-weight: 700;
}
QScrollArea#PropsScroll, QWidget#PropsPage { background: transparent; }
QScrollArea#IsoScroll { background-color: #1e2328; border: 1px solid #3e4854; border-radius: 3px; }
QWidget#IsoInputs { background-color: #1e2328; }
QWidget#IsoInputs QCheckBox { color: #eceff2; spacing: 8px; padding: 2px 0; }
QWidget#IsoInputs QCheckBox::indicator { width: 14px; height: 14px; border: 1px solid #8a8a8a; border-radius: 3px; background-color: #293038; }
QWidget#IsoInputs QCheckBox::indicator:checked { background-color: #b3261e; border-color: #e0574f; image: url(:/icons/check.svg); }
QWidget#IsoInputs QCheckBox::indicator:hover { border-color: #c8c8c8; }
QFrame#CategoryLine { background-color: #4a5663; border: none; }
QFrame#CategoryLine[tag="red"] { background-color: #8b0000; }
QFrame#CategoryLine[tag="green"] { background-color: #006400; }
QFrame#CategoryLine[tag="orange"] { background-color: #ff8c00; }
QFrame#CategoryLine[tag="purple"] { background-color: #800080; }
QFrame#CategoryLine[tag="aqua"] { background-color: #0087ff; }
QFrame#CategoryLine[tag="blue"] { background-color: #191970; }
QFrame#CategoryLine[tag="search"] { background-color: #cfcfcf; }
QLabel#CategoryFilter { color: #9aa4ae; font-size: 11px; }
QFrame#InputTile[dropTarget="true"] { border: 2px dashed #3d8bfd; }
QScrollArea#InputScroll[dropActive="true"] {
	border: 2px dashed #3d8bfd;
	background-color: rgba(61, 139, 253, 0.07);
}
QFrame#Monitor[dropActive="true"] { border: 2px dashed #3d8bfd; }
QScrollBar:vertical { background: transparent; width: 8px; }
QScrollBar::handle:vertical { background: #3e4854; min-height: 30px; }
QScrollBar::add-line:vertical, QScrollBar::sub-line:vertical { height: 0; }
QScrollBar:horizontal { background: transparent; height: 8px; }
QScrollBar::handle:horizontal { background: #3e4854; min-width: 30px; }
QScrollBar::add-line:horizontal, QScrollBar::sub-line:horizontal { width: 0; }

/* ---------- 대화 상자 ---------- */
QDialog, QMessageBox { background-color: #1e2328; }
/* 확인 단추: 모든 창에서 OK, Cancel 순서 · 같은 크기 (vMix) */
QDialogButtonBox, QMessageBox { button-layout: 0; }
QDialogButtonBox QPushButton { min-width: 66px; min-height: 18px; padding: 3px 12px; font-weight: 600; }
QLabel#DialogHelp { color: #9aa4ae; font-size: 11px; }
QCheckBox, QRadioButton { spacing: 7px; min-height: 18px; background: transparent; }
QCheckBox::indicator { width: 13px; height: 13px; border: 1px solid #607081; border-radius: 2px; background: #12171c; }
QCheckBox::indicator:hover { border-color: #8d9aa8; }
QCheckBox::indicator:checked { border-color: #0b63ce; background: #0b63ce; image: url(:/icons/check.svg); }
QCheckBox::indicator:disabled { border-color: #323b44; background: #22282e; }
QRadioButton::indicator { width: 12px; height: 12px; border: 1px solid #607081; border-radius: 7px; background: #12171c; }
QRadioButton::indicator:checked { border: 4px solid #0b63ce; background: #ffffff; width: 6px; height: 6px; }
QToolButton::menu-indicator { image: none; width: 0; }
QPushButton::menu-indicator { image: url(:/icons/chevron-down-light.svg); subcontrol-origin: padding; subcontrol-position: right center; width: 9px; height: 9px; right: 7px; }
QHeaderView { background-color: #0a0f14; border: none; }
QHeaderView::section { background-color: #0a0f14; color: #c9d0d7; border: none; border-right: 1px solid #293038; border-bottom: 1px solid #293038; padding: 4px 6px; font-weight: 600; }

/* ---------- 입력 선택 창 (vMix Input Select, D-061) ---------- */
QListWidget#InputSelectList { background: #0a0f14; border: none; font-size: 13px; outline: none; }
QListWidget#InputSelectList::item { padding: 7px 12px; color: #d8d8d8; }
QListWidget#InputSelectList::item:hover { background: #293038; }
QListWidget#InputSelectList::item:selected { background: #006400; color: #ffffff; font-weight: 700; }
QWidget[light="true"] QLabel#InputSelectHeader { background: #000000; color: #ffffff; padding: 10px 12px; }
QWidget#InputSelectBar { background: #0a0f14; }
QWidget#InputSelectBar QPushButton { min-height: 22px; font-weight: 700; }
QListWidget#SlideGrid { background: #0a0f14; border: 1px solid #323b44; color: #d0d0d0; outline: none; }
QListWidget#SlideGrid::item { border: 3px solid transparent; padding: 3px; }
QListWidget#SlideGrid::item:hover { background: #293038; }
QListWidget#SlideGrid::item:selected { border: 3px solid #2c8a2c; background: #12301a; color: #ffffff; }
QLabel#SlideCount { font-size: 22px; font-weight: 800; color: #ffffff; }
QPushButton#SlideAuto:checked { background-color: #006400; border-color: #2c8a2c; color: #ffffff; }
QLabel#TileSlidePos { color: #ffffff; font-size: 11px; font-weight: 700; }

/* ---------- 방송 송출 버튼 옆 목적지 단추 (D-057) ---------- */
QPushButton#StreamDestMini { font-size: 11px; font-weight: 800; padding: 0; border-radius: 3px; background: #343d47; border: 1px solid #3e4854; color: #d0d0d0; }
QPushButton#StreamDestMini:hover { border-color: #8a8a8a; }
QPushButton#StreamDestMini[tone="live"] { background: #c62828; border-color: #e53935; color: #ffffff; }
QPushButton#StreamDestMini[tone="warn"] { background: #b45309; border-color: #f59e0b; color: #ffffff; }
QPushButton#StreamDestMini[tone="error"] { background: #5a1f1f; border-color: #aa3333; color: #ffaaaa; }

/* ---------- 송출 창 (D-056) ---------- */
QLabel#StreamField { font-weight: 700; color: #cfcfcf; padding-right: 4px; }
QPushButton#StreamDest { font-weight: 800; font-size: 13px; background: #293038; border: 1px solid #3e4854; border-radius: 4px; padding: 0; }
QPushButton#StreamDest:checked { background: #006400; border: 1px solid #2c8a2c; color: #ffffff; }
QPushButton#StreamDest[state="live"] { background: #c62828; border-color: #e53935; color: #ffffff; }
QPushButton#StreamDest[state="live"]:checked { border: 2px solid #2c8a2c; }
QPushButton#StreamDest[state="retry"] { background: #b45309; border-color: #f59e0b; color: #ffffff; }
QPushButton#StreamDest[state="error"] { background: #5a1f1f; border-color: #aa3333; color: #ffffff; }
QPushButton#StreamDest[state="empty"] { color: #7a8590; }
QPlainTextEdit#StreamStatusText { background: #0a0f14; color: #d8d8d8; border: 1px solid #323b44; font-family: Menlo, monospace; font-size: 12px; }
QPushButton#StreamDest[state="empty"]:checked { color: #ffffff; }
QPushButton#StreamDest:disabled { color: #5d6771; background: #1e2328; border-color: #323b44; }
QPushButton#StreamStartAll[live="true"], QPushButton#StreamStartOne[live="true"] { background: #c62828; border-color: #e53935; color: #ffffff; font-weight: 700; }
QPushButton#StreamStartAll { background: #006400; border-color: #2c8a2c; color: #ffffff; font-weight: 700; }
QPushButton#StreamStartAll:disabled { background: #233a28; color: #6a8a70; }
QTableWidget#StreamStatus { background: #1e2328; border: 1px solid #323b44; }
QTableWidget#StreamStatus::item { padding: 4px 6px; border-bottom: 1px solid #293038; }

/* ---------- 오디오 설정 창 (D-055, D-072) ---------- */
QDialog#AudioSettings { background: #1e2328; }
QListWidget#AudioTabs { background: #0a0f14; border: none; font-size: 12px; outline: none; }
QListWidget#AudioTabs::item { padding: 0 8px; height: 30px; color: #ffffff; border: none; }
QListWidget#AudioTabs::item:selected { background: #006400; color: #ffffff; }
QLabel#MeterHead { font-size: 11px; font-weight: 800; color: #ffffff; background: #00008b; }
QLabel#MeterNum { font-size: 11px; font-weight: 700; color: #ffffff; background: #0a0f14; }
QLabel#AudioField { font-size: 12px; font-weight: 700; color: #ffffff; }
QLabel#AudioFormat { background: #000000; border: 1px solid #5a6268; padding: 2px 4px; color: #ffffff; font-size: 12px; }
QLabel#AudioValue { font-size: 12px; color: #ffffff; }
QLabel#AudioSmall { font-size: 12px; color: #ffffff; }
QLabel#AudioHint { font-size: 11px; color: #9aa2a8; }
QLabel#AudioTag { background: #000000; font-size: 12px; font-weight: 800; padding: 0 8px; }
QSlider#AudioSlider { background: transparent; }
QSlider#AudioSlider::groove:horizontal { height: 3px; background: #3e4854; border: none; }
QSlider#AudioSlider::groove:vertical { width: 3px; background: #3e4854; border: none; }
QSlider#AudioSlider::sub-page, QSlider#AudioSlider::add-page { background: transparent; }
QSlider#AudioSlider::handle:horizontal { width: 8px; height: 18px; margin: -9px 0; border: 1px solid #ffffff; border-radius: 0; background: #293038; }
QSlider#AudioSlider::handle:vertical { height: 8px; width: 18px; margin: 0 -9px; border: 1px solid #ffffff; border-radius: 0; background: #293038; }
QSlider#AudioSlider::handle:hover { background: #5a6570; }
QListWidget#PluginList { background: #ffffff; color: #000000; border: 1px solid #8a9298; font-size: 12px; outline: none; }
QListWidget#PluginList::item { height: 18px; color: #000000; border: none; }
QListWidget#PluginList::item:selected { background: #0078d7; color: #ffffff; }
QListWidget#PluginList::indicator { width: 11px; height: 11px; border: 1px solid #333333; background: #ffffff; }
QListWidget#PluginList::indicator:checked { image: url(:/icons/check-dark.svg); }
QPushButton#PluginAdd { font-size: 20px; font-weight: 700; padding: 0; background: #3c454e; border: 1px solid #5a6570; }
QToolButton#PluginOrder { background: #3c454e; border: 1px solid #5a6570; }
QPushButton#PluginAdd:disabled, QToolButton#PluginOrder:disabled { background: #262c31; border-color: #3a424a; color: #6a7278; }
QWidget#AudioFoot { background: #0a0f14; }
QDialog#Categories, QWidget#CategoriesBody, QDialog#Categories QScrollArea { background: #1e2328; }
QLabel#CategoriesHead { font-weight: 700; padding: 6px 0 4px 0; }
QWidget#CategoriesBody QLineEdit { background: #ffffff; color: #101010; border: 1px solid #ffffff; border-radius: 0; padding: 2px 4px; min-height: 18px; }
QWidget#CategoriesBody QLineEdit:focus { border-color: #0078d7; }
QWidget#CategoriesBody QCheckBox::indicator { width: 13px; height: 13px; border: 1px solid #333333; background: #ffffff; }
QWidget#CategoriesBody QCheckBox::indicator:checked { image: url(:/icons/check-dark.svg); }
QDialog#BusManager { background: #1e2328; }
QDialog[vmixDark="true"] { background: #1e2328; }
QDialog[vmixDark="true"] QLabel, QDialog[vmixDark="true"] QCheckBox { font-weight: 700; }
QDialog[vmixDark="true"] QWidget#DarkHead { background: #0a0f14; }
QDialog[vmixDark="true"] QPushButton { font-weight: 700; }
QDialog[vmixDark="true"] QPushButton:checked { background: #006400; border-color: #2c8a2c; color: #ffffff; }
QDialog[vmixDark="true"] QTableWidget::indicator { width: 13px; height: 13px; border: 1px solid #333333; background: #ffffff; }
QDialog[vmixDark="true"] QTableWidget::indicator:checked { image: url(:/icons/check-dark.svg); }
QDialog[vmixDark="true"] QCheckBox::indicator { width: 13px; height: 13px; border: 1px solid #333333; background: #ffffff; }
QDialog[vmixDark="true"] QCheckBox::indicator:checked { image: url(:/icons/check-dark.svg); }
QDialog[vmixDark="true"] QListWidget, QDialog[vmixDark="true"] QTableWidget { background: #ffffff; color: #101010; border: 1px solid #8a9298; border-radius: 0; outline: none; }
QDialog[vmixDark="true"] QListWidget::item, QDialog[vmixDark="true"] QTableWidget::item { background: transparent; color: #101010; border: none; padding: 2px 4px; }
QDialog[vmixDark="true"] QListWidget::item:selected, QDialog[vmixDark="true"] QTableWidget::item:selected { background: #0078d7; color: #ffffff; }
QDialog[vmixDark="true"] QHeaderView::section { background: #ffffff; color: #101010; border: none; border-right: 1px solid #e0e0e0; border-bottom: 1px solid #e0e0e0; padding: 4px 9px; }
QDialog[vmixDark="true"] QLabel#DialogHelp { font-weight: 400; }
QLabel#BusHead { font-weight: 700; }
QTableWidget#BusTable { background: #1e2328; color: #ffffff; border: none; }
QTableWidget#BusTable::item { background: #1e2328; color: #ffffff; border: none; }
QToolButton#BusCell { background: #1e2328; border: 1px solid #8a9298; border-radius: 0; }
QToolButton#BusCell:hover { background: #343d46; }
QToolButton#BusCell:checked { background: #008000; }
QToolButton#BusGear { background: #293038; border: 1px solid #3e4854; border-radius: 0; }
QToolButton#BusGear:hover { background: #3a424c; }
QPushButton#SettingsSide { padding: 0; background: #293038; border: 1px solid #3e4854; border-radius: 0; font-size: 11px; font-weight: 700; }
QPushButton#SettingsSide:hover { background: #343d46; }
QPushButton#AudioClose { padding: 4px 12px; min-width: 72px; background: #293038; border: 1px solid #3e4854; font-weight: 700; }
QPushButton#AudioClose:hover { background: #3a424c; }
QToolButton#AudioHp { border: none; background: transparent; }
QDialog#AudioSettings QCheckBox, QDialog#Slideshow QCheckBox { spacing: 7px; }
QDialog#AudioSettings QCheckBox::indicator, QDialog#Slideshow QCheckBox::indicator { width: 13px; height: 13px; border: 1px solid #6a6a6a; border-radius: 3px; background: #1e2328; }
QDialog#AudioSettings QCheckBox::indicator:checked, QDialog#Slideshow QCheckBox::indicator:checked { border-color: #2c8a2c; background: #2c8a2c; }
QAbstractSpinBox, QPlainTextEdit {
	background-color: #12171c;
	border: 1px solid #3e4854;
	border-radius: 2px;
	padding: 3px;
	selection-background-color: #0b63ce;
	selection-color: #ffffff;
}
QAbstractSpinBox { padding: 3px 20px 3px 6px; }
QAbstractSpinBox:focus, QPlainTextEdit:focus { border-color: #3d8bfd; }
QAbstractSpinBox:disabled, QPlainTextEdit:disabled, QLineEdit:disabled { color: #6e7883; border-color: #323b44; }
QAbstractSpinBox::up-button { subcontrol-origin: padding; subcontrol-position: top right; width: 17px; border: none; border-left: 1px solid #3e4854; background: #293038; }
QAbstractSpinBox::down-button { subcontrol-origin: padding; subcontrol-position: bottom right; width: 17px; border: none; border-left: 1px solid #3e4854; background: #293038; }
QAbstractSpinBox::up-button:hover, QAbstractSpinBox::down-button:hover { background: #404b56; }
QAbstractSpinBox::up-arrow { image: url(:/icons/spin-up-light.svg); width: 8px; height: 8px; }
QAbstractSpinBox::down-arrow { image: url(:/icons/spin-down-light.svg); width: 8px; height: 8px; }
QGroupBox {
	border: 1px solid #3e4854;
	margin-top: 14px;
	padding-top: 8px;
}
QGroupBox::title { subcontrol-origin: margin; left: 8px; }

/* ---------- vMix 설정 창 (검은 탭 + 흰 페이지, D-064) ---------- */
QWidget#VTabsSide { background: #0a0f14; }
QListWidget#VTabs { background: #0a0f14; border: none; font-size: 12px; outline: none; color: #f0f0f0; }
QListWidget#VTabs::item { padding: 6px 10px; color: #f0f0f0; }
QListWidget#VTabs::item:hover { background: #1b2227; }
QListWidget#VTabs::item:selected { background: #006400; color: #ffffff; }
QWidget#VBar, QWidget#VBottomBar { background: #0a0f14; }
QWidget#VPage[light="false"] { background: #1e2328; }
QWidget[light="true"] { background: #ffffff; }
QWidget[light="true"] QLabel, QWidget[light="true"] QCheckBox, QWidget[light="true"] QRadioButton { color: #101010; background: transparent; }
QWidget[light="true"] QLabel:disabled, QWidget[light="true"] QCheckBox:disabled, QWidget[light="true"] QRadioButton:disabled { color: #a0a0a0; }
QWidget[light="true"] QLabel#VHead { background: #0a0f14; color: #ffffff; padding: 8px 10px; font-weight: 700; }
QWidget[light="true"] QLabel#VBold { font-weight: 700; }
QWidget[light="true"] QLabel#VHint, QWidget[light="true"] QLabel#DialogHelp { color: #6a6a6a; font-size: 11px; }
QDialog[light="true"] QLabel, QDialog[light="true"] QCheckBox, QDialog[light="true"] QPushButton { font-weight: 400; }
QWidget[light="true"] QLabel#VWarn { color: #b00000; }
QWidget[light="true"] QLineEdit, QWidget[light="true"] QTimeEdit, QWidget[light="true"] QSpinBox, QWidget[light="true"] QDoubleSpinBox,
QWidget[light="true"] QPlainTextEdit, QWidget[light="true"] QComboBox {
	background: #ffffff; color: #101010; border: 1px solid #c4c4c4; border-radius: 0; padding: 2px 5px;
	selection-background-color: #0b63ce; selection-color: #ffffff;
}
QWidget[light="true"] QLineEdit:disabled, QWidget[light="true"] QTimeEdit:disabled, QWidget[light="true"] QSpinBox:disabled, QWidget[light="true"] QDoubleSpinBox:disabled,
QWidget[light="true"] QComboBox:disabled, QWidget[light="true"] QPlainTextEdit:disabled { background: #f2f2f2; color: #a0a0a0; }
QWidget[light="true"] QLineEdit:read-only { background: #f2f2f2; }
QWidget[light="true"] QComboBox { padding: 2px 7px; }
QWidget[light="true"] QComboBox::down-arrow { image: url(:/icons/chevron-down.svg); }
QWidget[light="true"] QComboBox QAbstractItemView { background: #ffffff; color: #101010; border: 1px solid #a0a0a0; selection-background-color: #0b63ce; selection-color: #ffffff; }
QWidget[light="true"] QPushButton, QWidget[light="true"] QToolButton {
	background: #fdfdfd; color: #101010; border: 1px solid #c8c8c8; border-radius: 3px; padding: 4px 12px;
}
QWidget[light="true"] QPushButton:hover, QWidget[light="true"] QToolButton:hover { background: #e8f1fb; border-color: #7ab0e6; }
QWidget[light="true"] QPushButton:pressed, QWidget[light="true"] QToolButton:pressed { background: #d4e6f8; }
QWidget[light="true"] QPushButton:checked, QWidget[light="true"] QToolButton:checked { background: #006400; border-color: #006400; color: #ffffff; }
QWidget[light="true"] QPushButton:disabled, QWidget[light="true"] QToolButton:disabled { background: #f4f4f4; color: #a8a8a8; border-color: #dcdcdc; }
QWidget[light="true"] QListWidget, QWidget[light="true"] QTreeWidget, QWidget[light="true"] QTableWidget {
	background: #ffffff; color: #101010; border: 1px solid #c4c4c4; outline: none; gridline-color: #ececec;
	selection-background-color: #0b63ce; selection-color: #ffffff; alternate-background-color: #f7f7f7;
}
QWidget[light="true"] QListWidget::item { color: #101010; padding: 4px 6px; border: none; }
QWidget[light="true"] QListWidget::item:hover { background: #e8f1fb; }
QWidget[light="true"] QListWidget::item:selected { background: #0b63ce; color: #ffffff; }
QWidget[light="true"] QHeaderView::section { background: #ffffff; color: #101010; border: none; border-right: 1px solid #e4e4e4; border-bottom: 1px solid #d8d8d8; padding: 4px 6px; font-weight: 600; }
QWidget[light="true"] QPushButton::menu-indicator { image: url(:/icons/chevron-down.svg); }
QWidget[light="true"] QPushButton[iconOnly="true"]::menu-indicator { image: none; width: 0; }
QWidget[light="true"] QScrollBar::handle { background: #c0c0c0; }
QWidget[light="true"] QScrollArea, QWidget[light="true"] QWidget#VScrollBody { background: #ffffff; border: none; }
QWidget[light="true"] QCheckBox, QWidget[light="true"] QRadioButton { spacing: 7px; min-height: 18px; }
QWidget[light="true"] QAbstractSpinBox::up-button { subcontrol-origin: padding; subcontrol-position: top right; width: 17px; border: none; border-left: 1px solid #c8c8c8; background: #f4f4f4; }
QWidget[light="true"] QAbstractSpinBox::down-button { subcontrol-origin: padding; subcontrol-position: bottom right; width: 17px; border: none; border-left: 1px solid #c8c8c8; background: #f4f4f4; }
QWidget[light="true"] QAbstractSpinBox::up-arrow { image: url(:/icons/spin-up.svg); width: 9px; height: 9px; }
QWidget[light="true"] QAbstractSpinBox::down-arrow { image: url(:/icons/spin-down.svg); width: 9px; height: 9px; }
QWidget[light="true"] QGroupBox { color: #101010; border: 1px solid #c8c8c8; border-radius: 3px; margin-top: 9px; padding-top: 8px; background: transparent; }
QWidget[light="true"] QGroupBox::title { subcontrol-origin: margin; left: 10px; padding: 0 4px; color: #101010; }
QWidget[light="true"] QGroupBox:disabled { color: #a0a0a0; }
QWidget[light="true"] QTableWidget::indicator { width: 13px; height: 13px; border: 1px solid #8a8a8a; border-radius: 2px; background: #ffffff; }
QWidget[light="true"] QTableWidget::indicator:checked { border-color: #0b63ce; background: #0b63ce; image: url(:/icons/check.svg); }
QWidget[light="true"] QCheckBox::indicator { width: 13px; height: 13px; border: 1px solid #8a8a8a; border-radius: 2px; background: #ffffff; }
QWidget[light="true"] QCheckBox::indicator:checked { border-color: #0b63ce; background: #0b63ce; image: url(:/icons/check.svg); }
QWidget[light="true"] QCheckBox::indicator:disabled { background: #eeeeee; border-color: #c8c8c8; }
QWidget[light="true"] QRadioButton::indicator { width: 12px; height: 12px; border: 1px solid #8a8a8a; border-radius: 7px; background: #ffffff; }
QWidget[light="true"] QRadioButton::indicator:checked { border: 4px solid #0b63ce; background: #ffffff; width: 6px; height: 6px; }
QSlider#VSlider::groove:horizontal { height: 4px; background: #c4c8cc; }
QSlider#VSlider::handle:horizontal { width: 9px; height: 18px; margin: -7px 0; background: #0b63ce; border-radius: 1px; }
QSlider#VSlider::handle:horizontal:disabled { background: #b0b0b0; }
QSlider#VSlider::groove:vertical { width: 4px; background: #5a6168; }
QSlider#VSlider::handle:vertical { height: 9px; width: 18px; margin: 0 -7px; background: #0b63ce; border-radius: 1px; }
QPushButton[role="vdark"], QToolButton[role="vdark"] { background: #293038; border: 1px solid #3e4854; border-radius: 0; color: #ffffff; font-weight: 600; padding: 5px 14px; }
QPushButton[role="vdark"]:hover, QToolButton[role="vdark"]:hover { background: #343d46; }
QPushButton[role="vdark"]:checked, QToolButton[role="vdark"]:checked { background: #006400; border-color: #0a7d0a; }
QPushButton[role="vdark"]:disabled { color: #68707a; background: #1c2126; }

/* ---------- 이후 단계 영역 ---------- */
QFrame[role="placeholder"] { background-color: #181818; border: 1px dashed #2c2c2c; }
QLabel[role="placeholder"] { color: #4d4d4d; font-size: 12px; }
)");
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
