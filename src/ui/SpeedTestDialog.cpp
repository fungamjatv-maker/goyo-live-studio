// SPDX-License-Identifier: GPL-2.0-or-later
#include "ui/SpeedTestDialog.h"

#include "core/Outputs.h"
#include "core/SpeedTest.h"

#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QProgressBar>
#include <QPushButton>
#include <QTimer>
#include <QVBoxLayout>

namespace goyo::ui {

using core::Outputs;

namespace {
QString mbps(double kbps)
{
	return QStringLiteral("%1 Mbps").arg(kbps / 1000.0, 0, 'f', kbps < 10000 ? 1 : 0);
}
bool vertical(const Outputs::Channel &c)
{
	return c.canvas == "vertical";
}
} // namespace

SpeedTestDialog::SpeedTestDialog(Outputs &outputs, double observedKbps, QWidget *parent)
	: QDialog(parent), outputs_(outputs), test_(new core::SpeedTest(this))
{
	setWindowTitle(QStringLiteral("Internet Speed Test"));
	setObjectName(QStringLiteral("SpeedTest"));
	setAttribute(Qt::WA_StyledBackground);
	setStyleSheet(QStringLiteral(
		"QDialog#SpeedTest{background:#12161c;}"
		"QLabel{color:#e6e6e6;}"
		"QLabel#STHead{font-size:12px;font-weight:700;color:#8fa3b8;letter-spacing:1px;}"
		"QLabel#STSpeed{font-size:40px;font-weight:800;color:#ffffff;}"
		"QLabel#STDetail{color:#9aa6b2;}"
		"QLabel#STCol{color:#8fa3b8;font-weight:700;}"
		"QLabel#STRec{color:#7ee787;font-weight:800;}"
		"QLabel#STNote{color:#ffb454;}"
		"QWidget#STTable{background:#1a2028;border:1px solid #2a323c;border-radius:8px;}"
		"QProgressBar{background:#1a2028;border:none;border-radius:4px;height:8px;}"
		"QProgressBar::chunk{background:qlineargradient(x1:0,y1:0,x2:1,y2:0,stop:0 #2f81f7,stop:1 #7ee787);border-radius:4px;}"
		"QPushButton{background:#263040;color:#ffffff;border:1px solid #34404f;border-radius:6px;padding:7px 16px;}"
		"QPushButton:hover{background:#2f3b4d;}"
		"QPushButton:disabled{color:#6b7684;}"
		"QPushButton#STApply{background:#1f6f3a;border-color:#2d8a4c;font-weight:700;}"
		"QPushButton#STApply:hover{background:#25804a;}"
		"QPushButton#STApply:disabled{background:#263040;border-color:#34404f;}"));
	setMinimumWidth(560);

	auto *root = new QVBoxLayout(this);
	root->setContentsMargins(22, 18, 22, 18);
	root->setSpacing(10);
	auto *head = new QLabel(QStringLiteral("UPLOAD SPEED"), this);
	head->setObjectName(QStringLiteral("STHead"));
	root->addWidget(head);
	speed_ = new QLabel(QStringLiteral("—"), this);
	speed_->setObjectName(QStringLiteral("STSpeed"));
	root->addWidget(speed_);
	detail_ = new QLabel(this);
	detail_->setObjectName(QStringLiteral("STDetail"));
	detail_->setWordWrap(true);
	root->addWidget(detail_);
	bar_ = new QProgressBar(this);
	bar_->setTextVisible(false);
	bar_->setRange(0, 100);
	bar_->setFixedHeight(8);
	root->addWidget(bar_);

	auto *recHead = new QLabel(QStringLiteral("RECOMMENDED QUALITY"), this);
	recHead->setObjectName(QStringLiteral("STHead"));
	root->addSpacing(6);
	root->addWidget(recHead);
	tableBox_ = new QWidget(this);
	tableBox_->setObjectName(QStringLiteral("STTable"));
	tableBox_->setAttribute(Qt::WA_StyledBackground);
	table_ = new QGridLayout(tableBox_);
	table_->setContentsMargins(14, 10, 14, 10);
	table_->setHorizontalSpacing(18);
	table_->setVerticalSpacing(8);
	root->addWidget(tableBox_);
	note_ = new QLabel(this);
	note_->setObjectName(QStringLiteral("STNote"));
	note_->setWordWrap(true);
	note_->hide();
	root->addWidget(note_);
	auto *privacy = new QLabel(QStringLiteral("The test sends meaningless data to speed.cloudflare.com for 10 seconds. "
						  "Each destination streams separately, so the upload is shared between them, "
						  "and 25% is kept in reserve."),
				   this);
	privacy->setObjectName(QStringLiteral("STDetail"));
	privacy->setWordWrap(true);
	root->addWidget(privacy);

	auto *buttons = new QHBoxLayout();
	again_ = new QPushButton(QStringLiteral("Test Again"), this);
	again_->setAutoDefault(false);
	apply_ = new QPushButton(QStringLiteral("Apply Recommended"), this);
	apply_->setObjectName(QStringLiteral("STApply"));
	auto *close = new QPushButton(QStringLiteral("Close"), this);
	close->setAutoDefault(false);
	buttons->addWidget(again_);
	buttons->addStretch(1);
	buttons->addWidget(apply_);
	buttons->addWidget(close);
	root->addLayout(buttons);

	connect(again_, &QPushButton::clicked, this, &SpeedTestDialog::startTest);
	connect(apply_, &QPushButton::clicked, this, &SpeedTestDialog::apply);
	connect(close, &QPushButton::clicked, this, &QDialog::accept);
	test_->onProgress = [this](int percent, double kbps) {
		bar_->setValue(percent);
		if (kbps > 0)
			speed_->setText(mbps(kbps));
	};
	test_->onFinished = [this](const core::SpeedTest::Result &r) {
		again_->setEnabled(true);
		bar_->setValue(100);
		if (!r.ok) {
			speed_->setText(QStringLiteral("—"));
			detail_->setText(r.error);
			refreshApply();
			return;
		}
		showResult(r.uploadKbps, r.latencyMs, QStringLiteral("Measured now"));
	};
	// 송출 상태가 바뀌면 적용 단추를 다시 판단
	auto *poll = new QTimer(this);
	poll->setInterval(1000);
	connect(poll, &QTimer::timeout, this, &SpeedTestDialog::refreshApply);
	poll->start();

	if (observedKbps > 0) {
		bar_->setValue(100);
		showResult(observedKbps, -2, QStringLiteral("Average this broadcast actually managed to send (all destinations together)"));
	} else {
		fillTable();
		refreshApply();
	}
}

void SpeedTestDialog::startTest()
{
	if (outputs_.isStreaming()) {
		detail_->setText(QStringLiteral("Stop streaming first: the test would share the connection with the stream."));
		return;
	}
	again_->setEnabled(false);
	apply_->setEnabled(false);
	bar_->setValue(0);
	speed_->setText(QStringLiteral("…"));
	detail_->setText(QStringLiteral("Measuring the upload speed (about 12 seconds)…"));
	test_->start();
}

void SpeedTestDialog::showResult(double kbps, int latencyMs, const QString &source)
{
	kbps_ = kbps;
	// 방송 중 실제로 나간 평균이면 그 값이 곧 버틸 수 있는 양: 10% 아래로 맞춘다 (recommend는 25%를 남기므로 되돌려 준다)
	planKbps_ = latencyMs == -2 ? kbps * 0.9 / 0.75 : kbps;
	speed_->setText(mbps(kbps));
	QString d = source;
	if (latencyMs >= 0) // -2 = 방송 중 관찰값
		d += QStringLiteral("  ·  latency %1 ms").arg(latencyMs);
	detail_->setText(d);
	fillTable();
	refreshApply();
}

void SpeedTestDialog::fillTable()
{
	while (QLayoutItem *it = table_->takeAt(0)) {
		delete it->widget();
		delete it;
	}
	const auto cell = [this](const QString &text, int row, int col, const char *name = nullptr) {
		auto *l = new QLabel(text, tableBox_);
		if (name)
			l->setObjectName(QString::fromLatin1(name));
		table_->addWidget(l, row, col);
	};
	cell(QStringLiteral("Destination"), 0, 0, "STCol");
	cell(QStringLiteral("Screen"), 0, 1, "STCol");
	cell(QStringLiteral("Now"), 0, 2, "STCol");
	cell(QStringLiteral("Recommended"), 0, 3, "STCol");

	int landscape = 0, verticalCount = 0;
	for (const Outputs::Channel &c : outputs_.channels())
		if (c.enabled)
			(vertical(c) ? verticalCount : landscape)++;
	const core::SpeedTest::Plan plan =
		core::SpeedTest::recommend(planKbps_, landscape, verticalCount, outputs_.streamSettings().audioBitrate);
	landscapeKbps_ = kbps_ > 0 ? plan.landscapeKbps : 0;
	verticalKbps_ = kbps_ > 0 ? plan.verticalKbps : 0;

	int row = 1;
	for (const Outputs::Channel &c : outputs_.channels()) {
		if (!c.enabled)
			continue;
		const Outputs::StreamSettings q = outputs_.effectiveQuality(c);
		const int rec = vertical(c) ? verticalKbps_ : landscapeKbps_;
		cell(QStringLiteral("%1  %2").arg(c.slot + 1).arg(QString::fromStdString(c.name)), row, 0);
		cell(vertical(c) ? QStringLiteral("9:16 Shorts") : QStringLiteral("16:9"), row, 1);
		cell(mbps(q.videoBitrate), row, 2);
		cell(rec > 0 ? mbps(rec) : QStringLiteral("—"), row, 3, "STRec");
		++row;
	}
	if (row == 1)
		cell(QStringLiteral("No streaming destination yet"), 1, 0);
	note_->setVisible(kbps_ > 0 && plan.tooSlow);
	note_->setText(QStringLiteral("The upload is low for 1080p. If the picture still breaks up, choose a 720p quality "
				      "or stream to fewer destinations at once."));
}

void SpeedTestDialog::refreshApply()
{
	const bool streaming = outputs_.isStreaming();
	apply_->setEnabled(!streaming && kbps_ > 0 && !test_->running() && !outputs_.channels().empty());
	apply_->setToolTip(streaming ? QStringLiteral("Stop streaming to change the quality (it is used from the next stream)")
				     : QString());
	again_->setEnabled(!streaming && !test_->running());
	again_->setToolTip(streaming ? QStringLiteral("Available when not streaming") : QString());
}

void SpeedTestDialog::apply()
{
	if (outputs_.isStreaming() || kbps_ <= 0)
		return;
	// 1번 목적지 품질(= 공통 품질)은 1번의 화면에 맞는 값, 나머지는 각자 품질로
	const Outputs::Channel *first = outputs_.channelAt(0);
	const bool firstVertical = first && vertical(*first);
	Outputs::StreamSettings main = outputs_.streamSettings();
	main.videoBitrate = firstVertical ? verticalKbps_ : landscapeKbps_;
	main.preset = Outputs::matchPreset(main);
	outputs_.setStreamSettings(main);
	for (Outputs::Channel c : std::vector<Outputs::Channel>(outputs_.channels())) {
		if (c.slot == 0)
			continue;
		const int want = vertical(c) ? verticalKbps_ : landscapeKbps_;
		if (c.useMainQuality && want == main.videoBitrate)
			continue; // 1번과 같은 값이면 그대로 같이 쓴다
		if (c.useMainQuality) {
			c.useMainQuality = false;
			c.quality = main;
		}
		c.quality.videoBitrate = want;
		c.quality.preset = Outputs::matchPreset(c.quality);
		outputs_.updateChannel(c);
	}
	fillTable();
	detail_->setText(QStringLiteral("Applied. The new quality is used from the next stream."));
	emit applied();
}

} // namespace goyo::ui
