// SPDX-License-Identifier: GPL-2.0-or-later
#include "ui/MainWindow.h"

#include "core/Studio.h"
#include "ui/MonitorPanel.h"
#include "ui/TopBar.h"
#include "ui/TransitionPanel.h"

#include <QFrame>
#include <QHBoxLayout>
#include <QLabel>
#include <QTimer>
#include <QVBoxLayout>

namespace goyo::ui {

MainWindow::MainWindow(const std::string &testMediaPath, QWidget *parent) : QMainWindow(parent)
{
	setWindowTitle(QStringLiteral("GOYO LIVE STUDIO"));
	resize(1672, 941); // design.png 기준 크기
	setMinimumSize(1280, 720);

	// libobs 시그널(다른 스레드)을 이 창의 이벤트 루프로 넘기는 함수
	core::MainThreadPoster post = [this](std::function<void()> fn) {
		QMetaObject::invokeMethod(this, std::move(fn), Qt::QueuedConnection);
	};
	studio_ = std::make_unique<core::Studio>(post);
	studio_->switcher().onChanged = [this]() { onSwitcherChanged(); };

	// ---- 화면 구성 ----
	auto *central = new QWidget(this);
	central->setObjectName(QStringLiteral("Central"));
	auto *root = new QVBoxLayout(central);
	root->setContentsMargins(0, 0, 0, 0);
	root->setSpacing(0);

	root->addWidget(new TopBar(central));

	auto *content = new QWidget(central);
	auto *cl = new QVBoxLayout(content);
	cl->setContentsMargins(10, 8, 10, 6);
	cl->setSpacing(10);

	// 상단 모니터 영역: PREVIEW | 전환 패널 | PROGRAM
	auto *monitors = new QHBoxLayout();
	monitors->setSpacing(14);
	preview_ = new MonitorPanel(MonitorPanel::Kind::Preview, content);
	program_ = new MonitorPanel(MonitorPanel::Kind::Program, content);
	transitions_ = new TransitionPanel(*studio_, content);
	transitions_->setFixedWidth(150);
	monitors->addWidget(preview_, 1);
	monitors->addWidget(transitions_);
	monitors->addWidget(program_, 1);
	cl->addLayout(monitors, 37);

	// 아래 영역 (이후 단계에서 채움)
	auto *lower = new QHBoxLayout();
	lower->setSpacing(10);
	lower->addWidget(buildPlaceholder(QStringLiteral("입력 썸네일 · 필터 탭 · 검색  (3단계)")), 1);
	auto *right = buildPlaceholder(QStringLiteral("오디오 믹서 · 송출 채널  (4·5단계)"));
	right->setFixedWidth(512);
	lower->addWidget(right);
	cl->addLayout(lower, 42);

	auto *toolbar = buildPlaceholder(QStringLiteral("입력 추가 · 녹화 · 방송 송출 · 외부 출력 …  (3·5단계)"));
	toolbar->setFixedHeight(42);
	cl->addWidget(toolbar);

	root->addWidget(content, 1);

	auto *status = buildPlaceholder(QStringLiteral("상태바: 해상도 · 렌더 시간 · CPU · GPU · 드롭 · 녹화 여유  (6단계)"));
	status->setFixedHeight(28);
	root->addWidget(status);

	setCentralWidget(central);

	// 미터·타임코드 갱신 (메인 스레드에서 core가 모은 값을 읽기만 함)
	meterTimer_ = new QTimer(this);
	meterTimer_->setInterval(33);
	connect(meterTimer_, &QTimer::timeout, this, [this]() {
		preview_->tick();
		program_->tick();
	});
	meterTimer_->start();

	// 개발용 테스트 입력 (3단계에서 "입력 추가"로 대체)
	studio_->createTestInputs(testMediaPath);
	onSwitcherChanged();
}

MainWindow::~MainWindow()
{
	// 화면 위젯(obs_display, 볼륨미터)을 먼저 없애고, 그다음 입력·전환(libobs 소스)을 해제한다
	meterTimer_->stop();
	studio_->switcher().onChanged = nullptr;
	delete takeCentralWidget();
	studio_.reset();
}

void MainWindow::onSwitcherChanged()
{
	if (!preview_ || !program_ || !transitions_)
		return;
	core::Switcher &sw = studio_->switcher();
	preview_->setInput(sw.preview());
	program_->setInput(sw.program());
	transitions_->refresh();
}

QWidget *MainWindow::buildPlaceholder(const QString &text)
{
	auto *frame = new QFrame(this);
	frame->setProperty("role", "placeholder");
	auto *l = new QVBoxLayout(frame);
	auto *label = new QLabel(text, frame);
	label->setProperty("role", "placeholder");
	label->setAlignment(Qt::AlignCenter);
	l->addWidget(label);
	return frame;
}

} // namespace goyo::ui
