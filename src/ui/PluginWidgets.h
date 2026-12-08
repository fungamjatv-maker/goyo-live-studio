// SPDX-License-Identifier: GPL-2.0-or-later
// 오디오 설정 창의 Plugins 탭 (vMix와 같은 배치, D-073): 목록 · 순서 단추 · 더하기 · 빼기 · Show Editor
#pragma once

#include "core/AudioPlugins.h"

#include <QDialog>

#include <functional>

class QComboBox;
class QLabel;
class QListWidget;
class QPushButton;
class QToolButton;

namespace goyo::ui {

class PluginPage : public QWidget {
	Q_OBJECT
public:
	// title: 편집 창 제목에 붙는 입력·버스 이름. changed: 목록이나 설정이 바뀔 때
	PluginPage(core::PluginChain *chain, QString title, std::function<void()> changed, QWidget *parent);
	void refresh();

private:
	void updateButtons();
	void addPlugin();
	void showEditor();

	core::PluginChain *chain_;
	QString title_;
	std::function<void()> changed_;
	bool filling_ = false;
	QListWidget *list_;
	QToolButton *up_, *down_;
	QPushButton *remove_, *editor_;
};

// Add Plugin: Driver · Plugin
class AddPluginDialog : public QDialog {
	Q_OBJECT
public:
	explicit AddPluginDialog(QWidget *parent);
	core::PluginInfo plugin() const;

private:
	void loadEffects();

	QComboBox *driver_, *plugin_;
	QLabel *message_;
	QPushButton *ok_;
	std::vector<core::PluginInfo> effects_;
};

// 플러그인의 편집 화면을 담는 창 (플러그인마다 하나)
class PluginEditor : public QWidget {
	Q_OBJECT
public:
	static bool open(const core::PluginChain::ItemPtr &item, const QString &title, std::function<void()> changed, QWidget *parent);
	~PluginEditor() override;

protected:
	void resizeEvent(QResizeEvent *event) override;
	void closeEvent(QCloseEvent *event) override;

private:
	PluginEditor(core::PluginChain::ItemPtr item, std::function<void()> changed, QWidget *parent);
	bool attach();

	core::PluginChain::ItemPtr item_;
	std::function<void()> changed_;
	QWidget *host_;
	bool resizing_ = false;
};

} // namespace goyo::ui
