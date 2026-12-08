// SPDX-License-Identifier: GPL-2.0-or-later
// 자막을 직접 만드는 창 (D-075, vMix GT Designer에 해당)
// - 왼쪽: 화면. 누르면 고르고, 끌면 옮기고, 모서리를 끌면 크기가 바뀐다 (가운데·가장자리에 붙음). 화살표 키 1 px, Shift 10 px, Delete
// - 오른쪽: 물체 목록(위 = 앞)과 고른 물체의 설정
// - 여기서 고치는 동안 방송 화면은 바뀌지 않는다. OK를 눌러야 부른 쪽이 적용한다
#pragma once

#include "core/TitleDesign.h"

#include <QDialog>
#include <QIcon>
#include <QWidget>

#include <functional>
#include <optional>
#include <string>
#include <vector>

class QComboBox;
class QLineEdit;
class QListWidget;
class QPushButton;
class QSpinBox;
class QTimer;
class QVBoxLayout;

namespace goyo::ui {

// 체크무늬 위에 디자인을 그린 그림 (목록 그림, 미리보기)
QPixmap titlePixmap(const core::titles::Design &design, QSize size);
// 자막 글자 칸: 직접 만든 자막은 여러 줄, 기본 템플릿은 한 줄
QWidget *titleFieldEdit(bool multiline, const QString &text, std::function<void(const QString &)> edited, QWidget *parent);

// 나타나는 · 사라지는 움직임 고르기: 효과 | 시간 | (늦추기)
class MotionEdit : public QWidget {
	Q_OBJECT

public:
	MotionEdit(core::titles::Phase phase, bool withDelay, QWidget *parent = nullptr);
	void setMotion(const core::titles::Motion &motion);
	core::titles::Motion motion() const;

signals:
	void edited();

private:
	QComboBox *move_ = nullptr;
	QSpinBox *ms_ = nullptr, *delay_ = nullptr;
};

class DesignCanvas : public QWidget {
	Q_OBJECT

public:
	explicit DesignCanvas(core::titles::Design &design, QWidget *parent = nullptr);
	void select(int index);
	int selected() const { return selected_; }
	void setPlayback(std::optional<core::titles::Playback> playback); // 움직임 보기. 없으면 편집 화면

signals:
	void selectionChanged(int index);
	void edited();          // 자리·크기가 바뀜
	void removeRequested(); // Delete 키
	void textRequested();   // 글자를 두 번 누름

protected:
	void paintEvent(QPaintEvent *) override;
	void mousePressEvent(QMouseEvent *e) override;
	void mouseMoveEvent(QMouseEvent *e) override;
	void mouseReleaseEvent(QMouseEvent *e) override;
	void mouseDoubleClickEvent(QMouseEvent *e) override;
	void keyPressEvent(QKeyEvent *e) override;

private:
	enum Edge { None = 0, Left = 1, Right = 2, Top = 4, Bottom = 8 };
	double scale() const { return double(width()) / core::titles::kDesignWidth; }
	QRectF box(int index) const; // 화면 좌표
	int edgeAt(QPointF p) const;
	int objectAt(QPointF p) const;
	void drag(QPointF p);

	core::titles::Design &design_;
	core::titles::ImageCache images_;
	std::optional<core::titles::Playback> playback_;
	int selected_ = -1;
	bool dragging_ = false, moved_ = false;
	int edge_ = None;
	QPointF from_;
	core::titles::Object start_;
	bool guideX_ = false, guideY_ = false;
};

class TitleDesigner : public QDialog {
	Q_OBJECT

public:
	// Library: My Titles에 저장할 디자인 (이름이 있어야 OK) / Input: 입력 하나의 디자인 (Save to My Titles 단추가 따로 있음)
	enum class Mode { Library, Input };
	TitleDesigner(const core::titles::Design &design, Mode mode, QWidget *parent = nullptr);
	core::titles::Design design() const { return design_; }
	void accept() override;

	void addObject(core::titles::Object::Type type);
	void removeSelected();
	void undo();

private:
	void refreshList();
	void buildProperties();
	void changed();
	void remember();
	void moveInOrder(int by);
	bool checkName();
	QWidget *buildAnimation();
	void syncAnimation();
	void playAnimation(bool on);

	core::titles::Design design_;
	Mode mode_;
	DesignCanvas *canvas_ = nullptr;
	QLineEdit *name_ = nullptr;
	QListWidget *list_ = nullptr;
	QWidget *properties_ = nullptr;
	QVBoxLayout *side_ = nullptr;
	QPushButton *undo_ = nullptr, *copy_ = nullptr, *remove_ = nullptr, *up_ = nullptr, *down_ = nullptr;
	std::function<void()> syncGeometry_; // 화면에서 끌 때 X·Y·W·H 칸을 맞춘다
	QWidget *textEdit_ = nullptr;
	QTimer *rememberTimer_ = nullptr;
	MotionEdit *titleIn_ = nullptr, *titleOut_ = nullptr, *objectIn_ = nullptr, *objectOut_ = nullptr;
	QPushButton *play_ = nullptr;
	QTimer *playTimer_ = nullptr;
	std::vector<core::titles::Design> history_; // 마지막 = 지금
	bool building_ = false;
};

} // namespace goyo::ui
