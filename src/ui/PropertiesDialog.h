// SPDX-License-Identifier: GPL-2.0-or-later
// 입력 설정 창. 내용 소스의 obs_properties를 읽어 편집 위젯을 자동으로 만든다
// (OBS Studio의 속성 보기와 같은 방식: 값을 바꾸면 바로 소스에 반영, 취소하면 원래 설정으로 되돌림).
#pragma once

#include <obs.hpp>

#include <QDialog>

class QFormLayout;
class QLineEdit;
class QScrollArea;
class QWidget;

namespace goyo::core {
class Input;
class Studio;
} // namespace goyo::core

namespace goyo::ui {

class PropertiesDialog : public QDialog {
	Q_OBJECT

public:
	PropertiesDialog(core::Studio &studio, core::Input *input, QWidget *parent = nullptr);
	~PropertiesDialog() override;

	void accept() override;
	void reject() override;

private:
	void rebuild();
	void addProperties(obs_properties_t *props, QFormLayout *form);
	QWidget *createEditor(obs_property_t *p);
	// 값이 바뀐 뒤: 소스에 반영하고, 속성 목록이 바뀌면 다시 그린다
	void changed(obs_property_t *p);
	void scheduleRebuild();
	// 화면에 보일 이름 (우리 말로 바꾼 것 포함), 숨길 속성인지 (D-050)
	QString labelOf(obs_property_t *p) const;
	bool hidden(obs_property_t *p) const;

	core::Studio &studio_;
	core::Input *input_;
	const char *sourceId_ = nullptr; // 내용 소스 종류 (예: browser_source)
	OBSDataAutoRelease settings_; // 소스의 실제 설정 객체 (직접 편집)
	OBSDataAutoRelease original_; // 취소용 복사본
	obs_properties_t *props_ = nullptr;
	QLineEdit *name_ = nullptr;
	QScrollArea *scroll_ = nullptr;
	bool rebuildPending_ = false;
};

} // namespace goyo::ui
