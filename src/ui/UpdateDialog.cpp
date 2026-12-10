// SPDX-License-Identifier: GPL-2.0-or-later
#include "ui/UpdateDialog.h"

#include <util/base.h>

#include "core/Updater.h"

#include <QCheckBox>
#include <QFileDialog>
#include <QFileInfo>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QProgressBar>
#include <QFontMetrics>
#include <QPushButton>
#include <algorithm>
#include <QTextBrowser>
#include <QTimer>
#include <QVBoxLayout>

namespace goyo::ui {

namespace {

QString sizeText(qint64 bytes)
{
	return QStringLiteral("%1 MB").arg(double(bytes) / (1024.0 * 1024.0), 0, 'f', 1);
}

// 입력 글자 → 주소 (웹 주소가 아니면 컴퓨터의 파일 경로로)
QUrl toUrl(const QString &text)
{
	const QString t = text.trimmed();
	if (t.isEmpty())
		return {};
	if (t.startsWith(QStringLiteral("http://")) || t.startsWith(QStringLiteral("https://")) ||
	    t.startsWith(QStringLiteral("file:")))
		return QUrl(t);
	QString path = t;
	if (QFileInfo(path).isDir())
		path += QStringLiteral("/goyo-update.json"); // 폴더를 고르면 그 안의 정보 파일
	return QUrl::fromLocalFile(path);
}

QString fromUrl(const QUrl &url)
{
	return url.isLocalFile() ? url.toLocalFile() : url.toString();
}

// 단추 글자가 잘리지 않게: 스타일(굵은 글꼴 · 여백)을 적용한 뒤 글자 폭 + 여백을 최소 폭으로.
// 숨은 단추가 나타나면 레이아웃 최소 폭이 커져 창도 그만큼 넓어진다
void fitText(QPushButton *b)
{
	b->ensurePolished();
	QFont f = b->font();
	f.setBold(true); // 테마의 단추 글자는 굵다 (폭을 넉넉히)
	b->setMinimumWidth(std::max(b->sizeHint().width(), QFontMetrics(f).horizontalAdvance(b->text()) + 32));
}

} // namespace

UpdateDialog::UpdateDialog(core::Updater &updater, QWidget *parent) : QDialog(parent), updater_(updater)
{
	setWindowTitle(QStringLiteral("Update"));
	setMinimumWidth(560);
	auto *root = new QVBoxLayout(this);
	root->setContentsMargins(16, 14, 16, 12);
	root->setSpacing(10);

	// ---- 현재 버전 ----
	auto *current = new QLabel(QStringLiteral("<b>Version</b> %1 &nbsp;·&nbsp; <b>Engine</b> libobs %2 &nbsp;·&nbsp; %3")
					   .arg(core::Updater::currentVersion(), core::Updater::engineVersion(),
						core::Updater::platformKey()),
				   this);
	root->addWidget(current);

	// ---- 업데이트 주소 ----
	auto *grid = new QGridLayout();
	grid->setHorizontalSpacing(8);
	grid->addWidget(new QLabel(QStringLiteral("Update Address"), this), 0, 0);
	feed_ = new QLineEdit(fromUrl(core::Updater::feedUrl()), this);
	feed_->setPlaceholderText(QStringLiteral("https://…/goyo-update.json or a folder with the update files"));
	feed_->setToolTip(QStringLiteral("Address of goyo-update.json created by the release script (scripts/make-release.sh).\n"
					 "A web address, shared folder or local folder can be used."));
	grid->addWidget(feed_, 0, 1);
	auto *browse = new QPushButton(QStringLiteral("Folder"), this);
	grid->addWidget(browse, 0, 2);
	grid->setColumnStretch(1, 1);
	root->addLayout(grid);
	connect(browse, &QPushButton::clicked, this, [this]() {
		const QString dir = QFileDialog::getExistingDirectory(this, QStringLiteral("Folder with the update files"));
		if (dir.isEmpty())
			return;
		feed_->setText(dir + QStringLiteral("/goyo-update.json"));
		applyFeed();
	});
	connect(feed_, &QLineEdit::editingFinished, this, &UpdateDialog::applyFeed);

	auto_ = new QCheckBox(QStringLiteral("Check automatically once a day at startup"), this);
	auto_->setChecked(core::Updater::autoCheck());
	connect(auto_, &QCheckBox::toggled, this, [](bool on) { core::Updater::setAutoCheck(on); });
	root->addWidget(auto_);

	// ---- 결과 ----
	status_ = new QLabel(QStringLiteral("Click Check for Updates."), this);
	status_->setWordWrap(true);
	status_->setTextFormat(Qt::RichText);
	root->addWidget(status_);
	notes_ = new QTextBrowser(this);
	notes_->setObjectName(QStringLiteral("UpdateNotes"));
	notes_->setMinimumHeight(150);
	notes_->setVisible(false);
	root->addWidget(notes_, 1);
	progress_ = new QProgressBar(this);
	progress_->setVisible(false);
	progress_->setTextVisible(true);
	root->addWidget(progress_);

	// ---- 버튼 ----
	auto *buttons = new QHBoxLayout();
	rollback_ = new QPushButton(this);
	buttons->addWidget(rollback_);
	buttons->addStretch(1);
	skip_ = new QPushButton(QStringLiteral("Skip This Version"), this);
	cancel_ = new QPushButton(QStringLiteral("Cancel Download"), this);
	check_ = new QPushButton(QStringLiteral("Check for Updates"), this);
	install_ = new QPushButton(QStringLiteral("Download and Install"), this);
	auto *close = new QPushButton(QStringLiteral("Close"), this);
	for (QPushButton *b : {skip_, cancel_, check_, install_, close}) {
		fitText(b);
		buttons->addWidget(b);
	}
	root->addLayout(buttons);
	skip_->setVisible(false);
	cancel_->setVisible(false);
	install_->setVisible(false);
	check_->setDefault(true);
	updateRollback();

	connect(close, &QPushButton::clicked, this, &QDialog::reject);
	connect(check_, &QPushButton::clicked, this, &UpdateDialog::checkNow);
	connect(install_, &QPushButton::clicked, this, &UpdateDialog::startDownload);
	connect(cancel_, &QPushButton::clicked, this, [this]() {
		updater_.cancel();
		setBusy(false, QStringLiteral("Download cancelled."));
		install_->setVisible(updater_.hasAvailable());
	});
	connect(skip_, &QPushButton::clicked, this, [this]() {
		core::Updater::setSkippedVersion(updater_.lastInfo().version);
		status_->setText(QStringLiteral("Version %1 will not be announced automatically. (It is shown again when you check manually)")
					 .arg(updater_.lastInfo().version));
		skip_->setVisible(false);
	});
	connect(rollback_, &QPushButton::clicked, this, &UpdateDialog::rollbackRequested);
	prevChecked_ = updater_.onChecked;
	updater_.onChecked = [this](bool ok, bool available, const QString &error) {
		if (prevChecked_)
			prevChecked_(ok, available, error);
		onChecked(ok, available, error);
	};
	updater_.onDownloaded = [this](bool ok, const QString &error) { onDownloaded(ok, error); };
	updater_.onProgress = [this](qint64 got, qint64 total) {
		if (total > 0) {
			progress_->setRange(0, 1000);
			progress_->setValue(int(got * 1000 / total));
			progress_->setFormat(QStringLiteral("%1 / %2").arg(sizeText(got), sizeText(total)));
		} else {
			progress_->setRange(0, 0);
		}
	};
	// 창을 닫으면 내려받기 중단
	connect(this, &QDialog::finished, this, [this]() {
		if (updater_.busy())
			updater_.cancel();
	});
	// 이미 확인한 결과가 있으면 보여 준다 (자동 확인에서 찾은 새 버전)
	if (updater_.hasAvailable())
		onChecked(true, true, QString());
}

UpdateDialog::~UpdateDialog()
{
	updater_.cancel();
	updater_.onChecked = prevChecked_;
	updater_.onDownloaded = nullptr;
	updater_.onProgress = nullptr;
}

void UpdateDialog::applyFeed()
{
	const QUrl url = toUrl(feed_->text());
	if (url != core::Updater::feedUrl())
		core::Updater::setFeedUrl(url);
}

void UpdateDialog::checkNow()
{
	applyFeed();
	notes_->setVisible(false);
	install_->setVisible(false);
	skip_->setVisible(false);
	setBusy(true, QStringLiteral("Checking..."));
	progress_->setRange(0, 0);
	updater_.check();
}

void UpdateDialog::onChecked(bool ok, bool available, const QString &error)
{
	setBusy(false, QString());
	if (!ok) {
		status_->setText(QStringLiteral("<span style='color:#ff8a80'>%1</span>").arg(error.toHtmlEscaped()));
		return;
	}
	const core::UpdateInfo &info = updater_.lastInfo();
	if (!available) {
		status_->setText(QStringLiteral("You have the latest version. (Installed %1, latest %2)")
					 .arg(core::Updater::currentVersion(), info.version));
		return;
	}
	QString text = QStringLiteral("<b style='color:#5fe07c'>New version %1</b>").arg(info.version.toHtmlEscaped());
	if (!info.date.isEmpty())
		text += QStringLiteral(" (%1)").arg(info.date.toHtmlEscaped());
	if (info.size > 0)
		text += QStringLiteral(" · %1").arg(sizeText(info.size));
	// 엔진(libobs)이 바뀌는 업데이트는 따로 알린다 (프로젝트·플러그인 동작이 달라질 수 있음)
	if (!info.engine.isEmpty() && core::Updater::compareVersions(info.engine, core::Updater::engineVersion()) != 0)
		text += QStringLiteral("<br><b style='color:#ffb74d'>Engine change: libobs %1 → %2</b><br>"
				       "If there is a problem after installing, use Restore Previous Version.")
				.arg(core::Updater::engineVersion(), info.engine.toHtmlEscaped());
	status_->setText(text);
	notes_->setPlainText(info.notes.isEmpty() ? QStringLiteral("(no release notes)") : info.notes);
	notes_->setVisible(true);
	install_->setVisible(true);
	install_->setDefault(true);
	skip_->setVisible(true);
	if (autoInstall_)
		QTimer::singleShot(500, this, &UpdateDialog::startDownload);
}

void UpdateDialog::startDownload()
{
	QString reason;
	if (!core::Updater::canInstall(&reason)) {
		status_->setText(QStringLiteral("<span style='color:#ff8a80'>Unable to install: %1</span>").arg(reason.toHtmlEscaped()));
		return;
	}
	install_->setVisible(false);
	skip_->setVisible(false);
	setBusy(true, QStringLiteral("Downloading..."));
	cancel_->setVisible(true);
	updater_.download(updater_.lastInfo());
}

void UpdateDialog::onDownloaded(bool ok, const QString &error)
{
	cancel_->setVisible(false);
	if (!ok) {
		setBusy(false, QString());
		status_->setText(QStringLiteral("<span style='color:#ff8a80'>%1</span>").arg(error.toHtmlEscaped()));
		install_->setVisible(true);
		return;
	}
	setBusy(true, QStringLiteral("Checking the file..."));
	progress_->setRange(0, 0);
	QString stageError;
	if (!updater_.stage(&stageError)) {
		blog(LOG_WARNING, "[update] 설치 준비 실패: %s", qUtf8Printable(stageError));
		setBusy(false, QString());
		status_->setText(QStringLiteral("<span style='color:#ff8a80'>Unable to prepare the installation: %1</span>").arg(stageError.toHtmlEscaped()));
		return;
	}
	setBusy(false, QStringLiteral("Ready to install. The app closes, is replaced and starts again."));
	emit installRequested();
}

void UpdateDialog::setBusy(bool busy, const QString &status)
{
	if (!status.isEmpty())
		status_->setText(status.toHtmlEscaped());
	progress_->setVisible(busy);
	if (busy) {
		progress_->setRange(0, 1000);
		progress_->setValue(0);
		progress_->setFormat(QString());
	}
	check_->setEnabled(!busy);
	feed_->setEnabled(!busy);
	rollback_->setEnabled(!busy && core::Updater::hasBackup());
}

void UpdateDialog::updateRollback()
{
	const bool has = core::Updater::hasBackup();
	const QString kept = core::Updater::backupVersion();
	// 되돌린 뒤에는 보관된 쪽이 더 새 버전이다
	const bool newer = has && core::Updater::compareVersions(kept, core::Updater::currentVersion()) > 0;
	rollback_->setText(!has   ? QStringLiteral("Restore Previous Version")
			   : newer ? QStringLiteral("Change to Saved Version (%1)").arg(kept)
				   : QStringLiteral("Restore Previous Version (%1)").arg(kept));
	fitText(rollback_);
	rollback_->setEnabled(has);
	rollback_->setToolTip(has ? QStringLiteral("Returns to the version used before the update (the app restarts)")
				  : QStringLiteral("The previous version is kept after the first update"));
}

} // namespace goyo::ui
