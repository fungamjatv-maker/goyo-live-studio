// SPDX-License-Identifier: GPL-2.0-or-later
#include "ui/StatusBar.h"

#include "core/Performance.h"

#include <QHBoxLayout>
#include <QLabel>
#include <QMenu>
#include <QStyle>
#include <QSysInfo>
#include <QToolButton>

namespace goyo::ui {

namespace {

void setTone(QWidget *label, const char *tone)
{
	const QString t = QString::fromLatin1(tone);
	if (label->property("tone").toString() == t)
		return;
	label->setProperty("tone", t);
	label->style()->unpolish(label);
	label->style()->polish(label);
}

QLabel *separator(QWidget *parent)
{
	auto *l = new QLabel(QStringLiteral("|"), parent);
	l->setObjectName(QStringLiteral("StatusSep"));
	return l;
}

QString bytesText(uint64_t bytes)
{
	const double gb = double(bytes) / (1024.0 * 1024.0 * 1024.0);
	if (gb >= 1024.0)
		return QStringLiteral("%1 TB").arg(gb / 1024.0, 0, 'f', 1);
	if (gb >= 1.0)
		return QStringLiteral("%1 GB").arg(gb, 0, 'f', gb >= 100 ? 0 : 1);
	return QStringLiteral("%1 MB").arg(double(bytes) / (1024.0 * 1024.0), 0, 'f', 0);
}

QString percentOf(uint64_t part, uint64_t total)
{
	return total ? QStringLiteral("%1%").arg(100.0 * double(part) / double(total), 0, 'f', 1) : QStringLiteral("0%");
}

} // namespace

StatusBar::StatusBar(QWidget *parent) : QFrame(parent)
{
	setObjectName(QStringLiteral("StatusBar"));
	setAttribute(Qt::WA_StyledBackground);
	auto *l = new QHBoxLayout(this);
	l->setContentsMargins(14, 0, 14, 0);
	l->setSpacing(12);

	auto make = [this](const QString &tip) {
		auto *label = new QLabel(this);
		label->setObjectName(QStringLiteral("StatusItem"));
		label->setToolTip(tip);
		return label;
	};
	dot_ = new QLabel(QStringLiteral("●"), this);
	dot_->setObjectName(QStringLiteral("StatusDot"));
	format_ = new QToolButton(this);
	format_->setObjectName(QStringLiteral("StatusFormat"));
	format_->setPopupMode(QToolButton::InstantPopup);
	format_->setFocusPolicy(Qt::NoFocus);
	format_->setCursor(Qt::PointingHandCursor);
	formatMenu_ = new QMenu(format_);
	format_->setMenu(formatMenu_);
	render_ = make(QStringLiteral("Average time to render one frame"));
	cpu_ = make(QStringLiteral("CPU used by this program (all cores)"));
	gpu_ = make(QStringLiteral("GPU used by the whole system"));
	drops_ = make(QString());
	disk_ = make(QString());
	memory_ = make(QStringLiteral("Memory used by this program"));
	platform_ = make(QString());

	l->addWidget(dot_);
	l->addWidget(format_);
	for (QLabel *item : {render_, cpu_, gpu_, drops_, disk_}) {
		l->addWidget(separator(this));
		l->addWidget(item);
	}
	l->addStretch(1);
	l->addWidget(memory_);
	l->addWidget(separator(this));
#if defined(Q_OS_MACOS)
	platform_->setText(QStringLiteral("macOS %1 · %2").arg(QSysInfo::productVersion(), QSysInfo::currentCpuArchitecture()));
#elif defined(Q_OS_WIN)
	platform_->setText(QStringLiteral("Windows %1 · %2").arg(QSysInfo::productVersion(), QSysInfo::currentCpuArchitecture()));
#else
	platform_->setText(QSysInfo::prettyProductName());
#endif
	l->addWidget(platform_);
}

void StatusBar::update(const core::PerfSample &s)
{
	// ---- 해상도·fps: 실제 fps가 목표의 95%/80% 아래면 주황/빨강 (OBSBasicStats) ----
	const double target = s.targetFps > 0 ? s.targetFps : 30.0;
	const QString fpsText = target == double(int(target)) ? QString::number(int(target))
							     : QString::number(target, 'f', 2);
	format_->setText(QStringLiteral("%1p%2 ▾").arg(s.outputHeight).arg(fpsText));
	format_->setToolTip(QStringLiteral("Output %1x%2, actual %3 / %4 fps\nClick to change the Output Size and Master Frame Rate")
				    .arg(s.outputWidth)
				    .arg(s.outputHeight)
				    .arg(s.activeFps, 0, 'f', 2)
				    .arg(target, 0, 'f', 2));
	const char *fpsTone = s.activeFps < target * 0.8 ? "bad" : s.activeFps < target * 0.95 ? "warn" : "";
	setTone(dot_, fpsTone);
	setTone(format_, fpsTone);

	// ---- 렌더 시간: 프레임 시간을 넘으면 빨강, 75% 넘으면 주황 ----
	render_->setText(QStringLiteral("Render Time: %1 ms").arg(s.renderMs, 0, 'f', 1));
	setTone(render_, s.renderMs > s.frameMs ? "bad" : s.renderMs > s.frameMs * 0.75 ? "warn" : "");

	cpu_->setText(QStringLiteral("CPU %1%").arg(s.cpuPercent, 0, 'f', 0));
	gpu_->setText(s.gpuPercent < 0 ? QStringLiteral("GPU –") : QStringLiteral("GPU %1%").arg(s.gpuPercent, 0, 'f', 0));

	// ---- 드롭: 렌더 지연 + 인코딩 건너뜀 + 네트워크 드롭. 비율 5%/1% 넘으면 빨강/주황 ----
	const uint64_t dropped = s.totalDropped();
	drops_->setText(QStringLiteral("Dropped: %1").arg(dropped));
	drops_->setToolTip(QStringLiteral("Render lag %1 / %2 (%3)\nEncoder skipped %4 / %5 (%6)\nNetwork dropped %7 / %8 (%9)")
				   .arg(s.laggedFrames)
				   .arg(s.renderedFrames)
				   .arg(percentOf(s.laggedFrames, s.renderedFrames))
				   .arg(s.skippedFrames)
				   .arg(s.encodedFrames)
				   .arg(percentOf(s.skippedFrames, s.encodedFrames))
				   .arg(s.networkDropped)
				   .arg(s.networkFrames)
				   .arg(percentOf(uint64_t(s.networkDropped), uint64_t(s.networkFrames))));
	auto worst = [](uint64_t part, uint64_t total) { return total ? 100.0 * double(part) / double(total) : 0.0; };
	const double rate = std::max({worst(s.laggedFrames, s.renderedFrames), worst(s.skippedFrames, s.encodedFrames),
				      worst(uint64_t(s.networkDropped), uint64_t(s.networkFrames))});
	setTone(drops_, rate > 5.0 ? "bad" : rate > 1.0 || dropped > 0 ? "warn" : "");

	// ---- 녹화 여유: 1 GB/5 GB 아래면 빨강/주황 ----
	if (s.freeDiskBytes >= 0) {
		disk_->setText(QStringLiteral("Disk: %1").arg(bytesText(uint64_t(s.freeDiskBytes))));
		const double gb = double(s.freeDiskBytes) / (1024.0 * 1024.0 * 1024.0);
		setTone(disk_, gb < 1.0 ? "bad" : gb < 5.0 ? "warn" : "");
	} else {
		disk_->setText(QStringLiteral("Disk: –"));
	}
	memory_->setText(QStringLiteral("Memory: %1").arg(bytesText(s.memoryBytes)));
}

} // namespace goyo::ui
