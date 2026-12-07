// SPDX-License-Identifier: GPL-2.0-or-later
#include "ui/SlideImporter.h"

#include <QFileInfo>
#include <QMessageBox>
#include <QProgressDialog>

namespace goyo::ui {

SlideImporter::SlideImporter(QWidget *window) : QObject(window), window_(window) {}

SlideImporter::~SlideImporter()
{
	cancel_ = true;
	if (thread_.joinable())
		thread_.join();
}

void SlideImporter::start(const QString &presentation, Done done)
{
	jobs_.push_back({presentation, std::move(done)});
	if (!running_)
		next();
}

void SlideImporter::next()
{
	if (jobs_.empty())
		return;
	running_ = true;
	cancel_ = false;
	const QString path = jobs_.front().path;

	progress_ = new QProgressDialog(QStringLiteral("Importing slides from PowerPoint...\n%1")
						.arg(QFileInfo(path).fileName()),
					QStringLiteral("Cancel"), 0, 0, window_);
	progress_->setWindowTitle(QStringLiteral("PowerPoint"));
	progress_->setWindowModality(Qt::NonModal);
	progress_->setMinimumDuration(400); // 이미 가져온 파일은 바로 끝나므로 창을 띄우지 않는다
	progress_->setAutoReset(false);
	progress_->setValue(0);
	connect(progress_, &QProgressDialog::canceled, this, [this]() { cancel_ = true; });

	if (thread_.joinable())
		thread_.join();
	thread_ = std::thread([this, file = path.toStdString()]() {
		const core::slides::ExportResult r = core::slides::exportPresentation(file, cancel_);
		// 소멸자가 join으로 기다리므로 this는 살아 있고, 그 뒤 남은 이벤트는 Qt가 버린다
		QMetaObject::invokeMethod(this, [this, r]() { finished(r); }, Qt::QueuedConnection);
	});
}

void SlideImporter::finished(const core::slides::ExportResult &result)
{
	if (thread_.joinable())
		thread_.join();
	progress_->disconnect(this);
	progress_->close();
	progress_->deleteLater();
	progress_ = nullptr;
	const Job job = std::move(jobs_.front());
	jobs_.pop_front();
	running_ = false;
	if (result.ok && !cancel_) {
		job.done(result);
	} else if (!result.error.empty()) {
		auto *box = new QMessageBox(QMessageBox::Warning, QStringLiteral("PowerPoint"),
					    QStringLiteral("%1\n\n%2").arg(QFileInfo(job.path).fileName(),
									     QString::fromStdString(result.error)),
					    QMessageBox::Ok, window_);
		box->setAttribute(Qt::WA_DeleteOnClose);
		box->setModal(false);
		box->show();
	}
	if (!running_)
		next();
}

} // namespace goyo::ui
