// SPDX-License-Identifier: GPL-2.0-or-later
// PowerPoint 발표 파일을 작업 스레드에서 슬라이드 그림으로 바꾼다 (D-061).
// 방송 중에도 조작할 수 있게 진행 창은 모달이 아니다. 여러 파일은 한 번에 하나씩 차례로.
#pragma once

#include "core/Slides.h"

#include <QObject>
#include <QString>

#include <atomic>
#include <deque>
#include <functional>
#include <thread>

class QProgressDialog;
class QWidget;

namespace goyo::ui {

class SlideImporter : public QObject {
	Q_OBJECT

public:
	explicit SlideImporter(QWidget *window);
	~SlideImporter() override; // 진행 중인 작업을 멈추고 기다린다

	// 끝나면 메인 스레드에서 done. 취소하거나 실패하면 부르지 않는다 (실패는 여기서 알린다)
	using Done = std::function<void(const core::slides::ExportResult &)>;
	void start(const QString &presentation, Done done);

private:
	struct Job {
		QString path;
		Done done;
	};
	void next();
	void finished(const core::slides::ExportResult &result);

	QWidget *window_;
	QProgressDialog *progress_ = nullptr;
	std::deque<Job> jobs_; // 맨 앞이 진행 중인 작업
	std::thread thread_;
	std::atomic<bool> cancel_{false};
	bool running_ = false;
};

} // namespace goyo::ui
