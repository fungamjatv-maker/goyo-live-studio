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

/* ---------- 입력 영역 ---------- */
QLineEdit {
	background-color: #1a1c24;
	border: 1px solid #3a3e4c;
	border-radius: 4px;
	padding: 4px 6px;
	selection-background-color: #8b5cf6;
}
QLineEdit:focus {
	border-color: #8b5cf6;
}
QScrollArea#InputScroll {
	background-color: #15161d;
	border: 1px solid #262935;
	border-radius: 6px;
}
QWidget#InputGrid {
	background: transparent;
}
QLabel#InputEmptyHint {
	color: #5d6372;
	font-size: 14px;
}
QFrame#InputTile {
	background-color: #14151b;
	border: 1px solid #2e3240;
	border-radius: 5px;
}
QFrame#InputTile[state="preview"] {
	border: 2px solid #f07d0a;
}
QFrame#InputTile[state="program"] {
	border: 2px solid #2ea03c;
}
QWidget#TileHeader {
	background-color: #1c2b4a;
	border-top-left-radius: 4px;
	border-top-right-radius: 4px;
}
QWidget#TileHeader[state="preview"] {
	background-color: #e07a0c;
}
QWidget#TileHeader[state="program"] {
	background-color: #2a9a3a;
}
QLabel#TileNumber {
	background-color: rgba(0, 0, 0, 0.35);
	color: #ffffff;
	font-size: 13px;
	font-weight: 800;
	padding: 0 5px;
	border-top-left-radius: 4px;
}
QLabel#TileTitle {
	font-size: 13px;
	font-weight: 600;
	color: #ffffff;
}
QToolButton#TileClose {
	background: transparent;
	border: none;
	padding: 2px;
	border-radius: 3px;
}
QToolButton#TileClose:hover {
	background-color: rgba(255, 255, 255, 0.18);
}
QWidget#TileFooter {
	background-color: #1a1c24;
	border-bottom-left-radius: 4px;
	border-bottom-right-radius: 4px;
}
QPushButton[role="overlay"] {
	min-width: 18px;
	max-width: 20px;
	min-height: 18px;
	max-height: 20px;
	padding: 0;
	font-size: 12px;
	border-radius: 3px;
}
QPushButton[role="overlay"][on="true"] {
	background-color: #8b5cf6;
	border-color: #b79cff;
	color: #ffffff;
}
QWidget#TileRow {
	background-color: #1a1c24;
}
QPushButton[role="tileAction"] {
	min-height: 18px;
	max-height: 20px;
	padding: 0 4px;
	font-size: 11px;
	font-weight: 700;
	border-radius: 3px;
}
QPushButton[role="tileAudio"] {
	min-height: 18px;
	max-height: 20px;
	padding: 0 4px;
	font-size: 11px;
	font-weight: 700;
	border-radius: 3px;
}
QPushButton[role="tileAudio"]:checked {
	background-color: #2a9a3a;
	border-color: #4ade80;
	color: #ffffff;
}
QToolButton#TileGear {
	min-height: 18px;
	max-height: 20px;
	min-width: 22px;
	background-color: #2a2d38;
	border: 1px solid #3a3e4c;
	border-radius: 3px;
}
QToolButton#TileGear:hover {
	border-color: #6b7080;
}
QToolButton#TileGear[tag="red"] { background-color: #d93a3a; border-color: #ef7070; }
QToolButton#TileGear[tag="green"] { background-color: #2ea03c; border-color: #5fd06d; }
QToolButton#TileGear[tag="orange"] { background-color: #f08a10; border-color: #ffb050; }
QToolButton#TileGear[tag="purple"] { background-color: #9b59d6; border-color: #c08cf0; }
QToolButton#TileGear[tag="aqua"] { background-color: #1fb8c0; border-color: #6ee0e6; }
QToolButton#TileGear[tag="blue"] { background-color: #2f6fd6; border-color: #6a9cf0; }
QWidget#CategoryBar {
	background: transparent;
}
QToolButton#CategoryTab {
	min-width: 22px;
	max-width: 22px;
	min-height: 18px;
	max-height: 18px;
	padding: 0;
	color: #ffffff;
	font-size: 11px;
	font-weight: 700;
	border: 1px solid rgba(0, 0, 0, 0.5);
	border-radius: 2px;
}
QToolButton#CategoryTab[named="true"] {
	max-width: 140px;
	padding: 0 8px;
}
QToolButton#CategoryTab:checked {
	border: 2px solid #ffffff;
}
QToolButton#CategoryTab[dropTarget="true"] {
	border: 2px dashed #ffffff;
}
QToolButton#CategoryTab[tag="all"] { background-color: #8a8f9c; }
QToolButton#CategoryTab[tag="red"] { background-color: #d93a3a; }
QToolButton#CategoryTab[tag="green"] { background-color: #2ea03c; }
QToolButton#CategoryTab[tag="orange"] { background-color: #f08a10; }
QToolButton#CategoryTab[tag="purple"] { background-color: #9b59d6; }
QToolButton#CategoryTab[tag="aqua"] { background-color: #1fb8c0; }
QToolButton#CategoryTab[tag="blue"] { background-color: #2f6fd6; }
QToolButton#CategoryTab[tag="search"] { background-color: #2a2d38; border-color: #464b5a; }
QToolButton#CategoryTab[tag="search"]:checked { border: 2px solid #ffffff; }
QFrame#RightPanel {
	background-color: #15161d;
	border: 1px solid #262935;
	border-radius: 6px;
}
QPushButton[role="panelTab"] {
	min-height: 26px;
	font-size: 13px;
	font-weight: 600;
	border-radius: 4px;
}
QPushButton[role="panelTab"]:checked {
	background-color: #8b5cf6;
	border-color: #a585ff;
	color: #ffffff;
}
QScrollArea#MixerScroll, QWidget#MixerStrips {
	background: transparent;
}
QFrame#MixerStrip {
	background-color: #1a1c24;
	border: 1px solid #2a2d38;
	border-radius: 5px;
}
QFrame#MixerStrip[bus="true"] {
	background-color: #1d1b2a;
	border-color: #3a3456;
}
QLabel#StripName {
	font-size: 12px;
	font-weight: 700;
	color: #e8eaf0;
	padding: 2px 0;
	border-radius: 3px;
}
QFrame#MixerStrip[live="true"] QLabel#StripName {
	background-color: #2a9a3a;
	color: #ffffff;
}
QLabel#StripDb {
	font-size: 11px;
	color: #c9ccd6;
}
QLabel#StripTrack {
	font-size: 10px;
	color: #7d8394;
}
QSlider#Fader::groove:vertical {
	width: 4px;
	background: #0d0e12;
	border-radius: 2px;
}
QSlider#Fader::handle:vertical {
	background: #d0d4de;
	border: 1px solid #8a90a0;
	height: 12px;
	width: 22px;
	margin: 0 -9px;
	border-radius: 2px;
}
QSlider#Fader::handle:vertical:disabled {
	background: #4a4e5c;
}
QPushButton[role="stripAfv"], QPushButton[role="stripMute"], QPushButton[role="stripSolo"], QPushButton[role="stripBus"] {
	min-height: 20px;
	max-height: 22px;
	padding: 0;
	font-size: 11px;
	font-weight: 700;
	border-radius: 3px;
}
QPushButton[role="stripAfv"]:checked, QPushButton[role="stripBus"]:checked {
	background-color: #8b5cf6;
	border-color: #a585ff;
	color: #ffffff;
}
QPushButton[role="stripMute"]:checked {
	background-color: #d93a3a;
	border-color: #ef7070;
	color: #ffffff;
}
QPushButton[role="stripSolo"]:checked {
	background-color: #e6c02e;
	border-color: #f5d860;
	color: #1a1c24;
}
QLabel#RoutingLabel {
	font-size: 12px;
	color: #a8adbb;
}
QPushButton[role="busSelect"] {
	min-height: 22px;
	padding: 0 8px;
	font-size: 11px;
	font-weight: 700;
	border-radius: 3px;
}
QPushButton[role="busSelect"]:checked {
	background-color: #8b5cf6;
	border-color: #a585ff;
	color: #ffffff;
}
QToolButton#Headphones {
	min-height: 22px;
	padding: 0 6px;
	font-size: 11px;
	border: 1px solid #3a3e4c;
	border-radius: 3px;
	background-color: #22252f;
}
QToolButton#Headphones[on="true"] {
	border-color: #4ade80;
	color: #4ade80;
}
QToolButton#Headphones::menu-indicator {
	image: none;
	width: 0;
}
/* ---------- 송출 채널 목록 (D-025) ---------- */
QFrame#ChannelList {
	background-color: #14151c;
	border: 1px solid #2b2e3a;
	border-radius: 5px;
}
QScrollArea#ChannelScroll, QWidget#ChannelBody { background: transparent; }
QFrame#ChannelRow { background: transparent; border-bottom: 1px solid #23262f; }
QFrame#ChannelRow[full="true"] {
	background-color: #1d1f27;
	border: 1px solid #2f3340;
	border-radius: 5px;
}
QLabel#ChannelName { font-size: 13px; font-weight: 600; }
QLabel#ChannelState { font-size: 12px; font-weight: 700; color: #3fcf5a; }
QLabel#ChannelState[tone="live"] { color: #ff4d4f; }
QLabel#ChannelState[tone="warn"] { color: #f5a524; }
QLabel#ChannelState[tone="off"] { color: #6b7180; }
QLabel#ChannelDetail { color: #b8bdca; font-size: 12px; }
QLabel#ChannelDetail[sub="true"] { color: #8a90a0; font-size: 11px; padding-left: 52px; }
QLabel#ChannelError { color: #ff8a8a; font-size: 11px; padding-left: 26px; }
QToolButton[role="channelGear"] { background: transparent; border: none; padding: 2px 4px; }
QToolButton[role="channelGear"]:hover { background-color: #2a2d38; border-radius: 3px; }
QPushButton[role="channelToggle"] {
	background-color: #26402c;
	border: 1px solid #2ea03c;
	border-radius: 4px;
	color: #d6f5dc;
	font-weight: 700;
	padding: 3px 12px;
}
QPushButton[role="channelToggle"][live="true"] {
	background-color: #4a1d22;
	border-color: #e5484d;
	color: #ffd9da;
}
QPushButton[role="channelAdd"] {
	background-color: #7a4dff;
	border: 1px solid #9a78ff;
	border-radius: 4px;
	color: #ffffff;
	font-weight: 700;
	padding: 4px 12px;
}
QPushButton[role="channelAdd"]:hover { background-color: #8d63ff; }

/* ---------- 상태바 (6단계) ---------- */
QFrame#StatusBar { background-color: #0e0f14; border-top: 1px solid #23262f; }
QLabel#StatusItem, QLabel#StatusFormat { color: #c9cdd8; font-size: 13px; }
QLabel#StatusFormat { color: #3fcf5a; font-weight: 700; }
QLabel#StatusDot { color: #3fcf5a; font-size: 12px; }
QLabel#StatusSep { color: #3a3e4c; }
QLabel#StatusItem[tone="warn"], QLabel#StatusFormat[tone="warn"], QLabel#StatusDot[tone="warn"] { color: #f5a524; }
QLabel#StatusItem[tone="bad"], QLabel#StatusFormat[tone="bad"], QLabel#StatusDot[tone="bad"] { color: #ff4d4f; }

/* 자막 편집 창: 템플릿 목록 */
QListWidget#TitleList {
	background-color: #15161c; color: #e6e8ee;
	border: 1px solid #2c2f3a; border-radius: 6px; outline: none;
}
QListWidget#TitleList::item { padding: 6px 8px; border-bottom: 1px solid #22242c; color: #c9ccd6; }
QListWidget#TitleList::item:hover { background-color: #1f2029; }
QListWidget#TitleList::item:selected { background-color: #5b2bd6; color: #ffffff; }

/* 플레이리스트 창 (9단계) */
QTableWidget#PlaylistTable {
	background-color: #15161c; color: #e6e8ee; border: 1px solid #2a2d38; gridline-color: #22242c;
	selection-background-color: #3a2a6e; selection-color: #ffffff;
}
QLabel#PlaylistStatus { color: #c9ccd6; }
/* 매크로 창 (10단계) */
QListWidget#MacroList { background-color: #15161c; border: 1px solid #2a2d38; color: #c9ccd6; }
QListWidget#MacroList::item { padding: 7px 8px; border-bottom: 1px solid #22242c; }
QListWidget#MacroList::item:hover { background-color: #1f2029; }
QListWidget#MacroList::item:selected { background-color: #5b2bd6; color: #ffffff; }
QLabel#MacroNote { color: #7d8290; }
QLabel#MacroNote[tone="warn"] { color: #f0b44c; }
QPushButton#PlaylistStart[tone="live"] { background-color: #1f6f4a; color: #ffffff; font-weight: 700; }

/* 툴바: 녹화 / 방송 송출 상태 */
QPushButton#StreamButton { color: #e6dcff; }
QPushButton#RecordButton[tone="live"] { background-color: #8e1f24; color: #ffffff; font-weight: 700; }
QPushButton#StreamButton[tone="live"] { background-color: #5b2bd6; color: #ffffff; font-weight: 700; }
QPushButton#ExternalButton[tone="live"] { background-color: #1f6f4a; color: #ffffff; font-weight: 700; }
QPushButton#PlaylistButton[tone="live"], QPushButton#MacroButton[tone="live"] {
	background-color: #1f6f4a; color: #ffffff; font-weight: 700;
}
QPushButton#RecordButton[tone="warn"], QPushButton#StreamButton[tone="warn"] {
	background-color: #6b4a10; color: #ffffff; font-weight: 700;
}
QToolButton[role="toolDrop"] {
	background: transparent;
	border: none;
	border-left: 1px solid #343844;
	padding: 4px 6px;
}
QToolButton[role="toolDrop"]::menu-indicator { image: none; width: 0; }
QFrame#CategoryLine { background-color: #8a8f9c; border: none; }
QFrame#CategoryLine[tag="red"] { background-color: #d93a3a; }
QFrame#CategoryLine[tag="green"] { background-color: #2ea03c; }
QFrame#CategoryLine[tag="orange"] { background-color: #f08a10; }
QFrame#CategoryLine[tag="purple"] { background-color: #9b59d6; }
QFrame#CategoryLine[tag="aqua"] { background-color: #1fb8c0; }
QFrame#CategoryLine[tag="blue"] { background-color: #2f6fd6; }
QFrame#CategoryLine[tag="search"] { background-color: #d0d4de; }
QLabel#CategoryFilter {
	color: #a8adbb;
	font-size: 12px;
}
QPushButton[role="tileAction"]:checked {
	background-color: #2f6fd6;
	border-color: #5b93ee;
	color: #ffffff;
}
QFrame#InputTile[dropTarget="true"] {
	border: 2px dashed #a585ff;
}
QScrollArea#InputScroll[dropActive="true"] {
	border: 2px dashed #a585ff;
	border-radius: 6px;
	background-color: rgba(139, 92, 246, 0.08);
}
QFrame#Monitor[dropActive="true"] {
	border: 3px dashed #a585ff;
}
QScrollBar:vertical {
	background: transparent;
	width: 8px;
}
QScrollBar::handle:vertical {
	background: #3a3e4c;
	border-radius: 4px;
	min-height: 30px;
}
QScrollBar::add-line:vertical, QScrollBar::sub-line:vertical {
	height: 0;
}

/* ---------- 하단 툴바 ---------- */
QToolButton#AddInput {
	background-color: #7c4dff;
	border: 1px solid #9a78ff;
	border-radius: 5px;
	color: #ffffff;
	font-size: 15px;
	font-weight: 700;
	padding: 4px 14px;
}
QToolButton#AddInput:hover {
	background-color: #8d63ff;
}
QToolButton#AddInput::menu-indicator {
	image: url(:/icons/chevron-down-light.svg);
	subcontrol-position: right center;
	subcontrol-origin: padding;
	width: 12px;
	right: 6px;
}
QWidget#ToolGroup {
	background-color: #1d1f27;
	border: 1px solid #343844;
	border-radius: 5px;
}
QPushButton[role="tool"] {
	background: transparent;
	border: none;
	font-size: 14px;
	text-align: left;
	padding: 4px 12px;
}
QPushButton[role="tool"]:disabled {
	background: transparent;
	color: #8a90a0;
}
QToolButton[role="toolGear"] {
	background: transparent;
	border: none;
	border-left: 1px solid #343844;
	padding: 4px 8px;
}
QToolButton[role="toolGear"]:disabled {
	background: transparent;
}
QLabel#ExtensionTag {
	background-color: #5b3fc4;
	color: #e6dcff;
	font-size: 11px;
	font-weight: 700;
	padding: 1px 6px;
	border-radius: 3px;
}

/* ---------- 대화 상자 ---------- */
QDialog {
	background-color: #1a1c24;
}
QSpinBox, QDoubleSpinBox, QPlainTextEdit {
	background-color: #12131a;
	border: 1px solid #3a3e4c;
	border-radius: 4px;
	padding: 3px;
}
QGroupBox {
	border: 1px solid #343844;
	border-radius: 5px;
	margin-top: 14px;
	padding-top: 8px;
}
QGroupBox::title {
	subcontrol-origin: margin;
	left: 8px;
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
