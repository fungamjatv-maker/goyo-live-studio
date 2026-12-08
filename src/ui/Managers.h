// SPDX-License-Identifier: GPL-2.0-or-later
// 하단 ☰ 메뉴와 오른쪽 단추의 창들 (vMix 29, D-067): Triggers Manager · Audio Bus Manager · Statistics · Snapshot
#pragma once

#include <QDialog>
#include <QImage>

#include <memory>

class QComboBox;
class QTableWidget;

namespace goyo::core {
class Input;
class Performance;
class Studio;
} // namespace goyo::core

namespace goyo::ui {

// 모든 입력의 트리거를 한 표로
class TriggersManager : public QDialog {
	Q_OBJECT
public:
	TriggersManager(core::Studio &studio, QWidget *parent = nullptr);
signals:
	void inputRequested(core::Input *input);
};

// 입력마다 어느 버스로 보내는지 한 표로. 칸을 누르면 바뀐다
class AudioBusManager : public QDialog {
	Q_OBJECT
public:
	AudioBusManager(core::Studio &studio, QWidget *parent = nullptr);
	void refresh();
signals:
	void audioRequested(core::Input *input);

private:
	core::Studio &studio_;
	QComboBox *filter_;
	QTableWidget *table_;
	QString shape_;
};

class StatisticsDialog : public QDialog {
	Q_OBJECT
public:
	StatisticsDialog(core::Studio &studio, QWidget *parent = nullptr);
	~StatisticsDialog() override;

private:
	void refresh();
	core::Studio &studio_;
	std::unique_ptr<core::Performance> perf_;
	QTableWidget *outputs_, *inputs_;
};

// 출력 화면 (오버레이 포함) / 입력 하나를 원래 크기 그림으로. 실패하면 빈 그림
QImage grabOutput();
QImage grabInput(core::Input *input);
// 저장할 곳을 묻고 PNG · JPEG · BMP로 저장
void saveSnapshot(const QImage &image, const QString &name, QWidget *parent);

} // namespace goyo::ui
