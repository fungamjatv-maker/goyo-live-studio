// SPDX-License-Identifier: GPL-2.0-or-later
#include "ui/CameraForm.h"

#include "core/Input.h"
#include "core/Studio.h"

#include <QCheckBox>
#include <QComboBox>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPushButton>
#include <QSignalBlocker>
#include <QSize>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>
#include <cstring>

namespace goyo::ui {

namespace {

using core::Input;
namespace devices = core::devices;

// 카메라 목록 값: 컴퓨터 카메라 "av:<ID>", DeckLink "dl:<hash>"
const QString kAv = QStringLiteral("av:");
const QString kDl = QStringLiteral("dl:");

QString str(obs_data_t *s, const char *key)
{
	return s ? QString::fromUtf8(obs_data_get_string(s, key)) : QString();
}

// vMix 표기: "PAL 25p", "NTSC 29.97p", "FILM 24p"
QString rateText(const devices::FrameRate &r)
{
	const double fps = r.fps();
	QString n = QString::number(fps, 'f', 3);
	while (n.endsWith(QLatin1Char('0')))
		n.chop(1);
	if (n.endsWith(QLatin1Char('.')))
		n.chop(1);
	auto near = [fps](double v) { return std::fabs(fps - v) < 0.005; };
	if (near(30000.0 / 1001.0) || near(60000.0 / 1001.0))
		n = QString::number(fps, 'f', 2); // 29.97, 59.94
	if (near(25) || near(50))
		return QStringLiteral("PAL %1p").arg(n);
	if (near(30000.0 / 1001.0) || near(30) || near(60000.0 / 1001.0) || near(60))
		return QStringLiteral("NTSC %1p").arg(n);
	if (near(24000.0 / 1001.0) || near(24))
		return QStringLiteral("FILM %1p").arg(n);
	return QStringLiteral("%1p").arg(n);
}

// 해당 없는 칸은 회색 (vMix와 같음)
void unavailable(QComboBox *c, const QString &text = QString())
{
	c->clear();
	if (!text.isEmpty())
		c->addItem(text);
	c->setEnabled(false);
}

void fillChoices(QComboBox *c, const std::vector<devices::Choice> &items, obs_data_t *current, const char *key, long long fallback)
{
	c->clear();
	for (const devices::Choice &i : items)
		c->addItem(QString::fromStdString(i.second), qlonglong(i.first));
	const bool saved = current && obs_data_has_user_value(current, key);
	c->setCurrentIndex(std::max(0, c->findData(qlonglong(saved ? obs_data_get_int(current, key) : fallback))));
	c->setEnabled(c->count() > 0);
}

} // namespace

CameraForm::CameraForm(obs_data_t *current, QWidget *parent) : QWidget(parent), current_(current)
{
	auto *form = new QFormLayout(this);
	form->setContentsMargins(0, 6, 0, 0);
	form->setHorizontalSpacing(14);
	form->setVerticalSpacing(10);
	form->setLabelAlignment(Qt::AlignLeft | Qt::AlignVCenter);
	form->setFormAlignment(Qt::AlignLeft | Qt::AlignTop);
	form->setFieldGrowthPolicy(QFormLayout::ExpandingFieldsGrow);
	auto row = [this, form](const QString &label, const char *name) {
		auto *c = new QComboBox(this);
		c->setObjectName(QString::fromLatin1(name));
		c->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
		c->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
		c->setMinimumWidth(260);
		c->setMaxVisibleItems(20);
		form->addRow(label, c);
		return c;
	};
	camera_ = row(QStringLiteral("Camera"), "Camera");
	input_ = row(QStringLiteral("Input"), "CameraInput");
	input_->setToolTip(QStringLiteral("Video connector of the capture card (SDI, HDMI ...)"));
	size_ = row(QStringLiteral("Resolution"), "CameraSize");
	rate_ = row(QStringLiteral("Frame Rate"), "CameraRate");
	interlaced_ = new QCheckBox(QStringLiteral("Interlaced"), this);
	interlaced_->setToolTip(QStringLiteral("Removes the interlacing lines of 50i and 59.94i sources. Turn off for progressive (p, PsF) sources"));
	form->addRow(QString(), interlaced_);
	pixel_ = row(QStringLiteral("Video Format"), "CameraPixel");
	audio_ = row(QStringLiteral("Audio Device"), "CameraAudio");
	audioInput_ = row(QStringLiteral("Audio Input"), "CameraAudioInput");
	audioFormat_ = row(QStringLiteral("Audio Format"), "CameraAudioFormat");

	// ---- 장치 목록 ----
	const bool dlOnly = current && str(current, Input::kCameraEngine) == QLatin1String("decklink");
	if (!dlOnly)
		for (const devices::Device &d : devices::cameras())
			camera_->addItem(QString::fromStdString(d.name), kAv + QString::fromStdString(d.id));
	if (!current || dlOnly) {
		deckLinks_ = devices::deckLinkInputs();
		for (const devices::DeckLinkInput &d : deckLinks_)
			camera_->addItem(QString::fromStdString(d.device.name), kDl + QString::fromStdString(d.device.id));
	}
	if (current) {
		// 지금 장치가 빠져 있어도 설정을 잃지 않게 목록에 남긴다
		const QString id = dlOnly ? kDl + str(current, "device_hash") : kAv + str(current, "device");
		if (id.size() > 3 && camera_->findData(id) < 0) {
			const QString name = str(current, "device_name");
			camera_->insertItem(0, QStringLiteral("%1 (not connected)").arg(name.isEmpty() ? QStringLiteral("Camera") : name), id);
		}
		camera_->setCurrentIndex(std::max(0, camera_->findData(id)));
	}
	if (camera_->count() == 0)
		unavailable(camera_, QStringLiteral("No cameras connected"));

	// ---- 오디오 장치 (vMix: Built In Audio · None · 컴퓨터의 모든 오디오 장치) ----
	audio_->addItem(QStringLiteral("Built in Audio"), QStringLiteral("builtin"));
	audio_->addItem(QStringLiteral("None"), QStringLiteral("none"));
	for (const devices::Device &d : devices::audioInputs())
		audio_->addItem(QString::fromStdString(d.name), QString::fromStdString(d.id));
	if (current) {
		QString id = str(current, Input::kCameraAudio);
		if (id.isEmpty())
			id = QStringLiteral("none");
		if (audio_->findData(id) < 0)
			audio_->addItem(QStringLiteral("Audio device not connected"), id);
		audio_->setCurrentIndex(audio_->findData(id));
		interlaced_->setChecked(obs_data_get_bool(current, Input::kCameraInterlaced));
	}
	audio_->setToolTip(QStringLiteral("Built in Audio: the microphone or HDMI audio of the camera or capture card"));

	connect(camera_, &QComboBox::currentIndexChanged, this, &CameraForm::fillDevice);
	connect(size_, &QComboBox::currentIndexChanged, this, &CameraForm::fillRates);
	connect(rate_, &QComboBox::currentIndexChanged, this, &CameraForm::fillPixels);
	connect(audio_, &QComboBox::currentIndexChanged, this, [this]() {
		const bool own = deckLink() && audio_->currentData().toString() == QLatin1String("builtin");
		audioInput_->setEnabled(own && audioInput_->count() > 0);
		audioFormat_->setEnabled(own && audioFormat_->count() > 0);
	});
	fillDevice();
}

const devices::DeckLinkInput *CameraForm::deckLink() const
{
	const QString id = camera_->currentData().toString();
	for (const devices::DeckLinkInput &d : deckLinks_)
		if (id == kDl + QString::fromStdString(d.device.id))
			return &d;
	return nullptr;
}

void CameraForm::fillDevice()
{
	const QSignalBlocker b1(size_), b2(rate_);
	const QString id = camera_->currentData().toString();
	formats_.clear();
	if (const devices::DeckLinkInput *d = deckLink()) {
		// DeckLink는 해상도와 프레임 수가 한 항목이다 ("1080i59.94")
		fillChoices(input_, d->videoInputs, current_, "video_connection", 0);
		fillChoices(size_, d->modes, current_, "mode_id", -1);
		unavailable(rate_, QStringLiteral("Set by Resolution"));
		fillChoices(pixel_, d->pixelFormats, current_, "pixel_format", 0);
		fillChoices(audioInput_, d->audioInputs, current_, "audio_connection", 0);
		fillChoices(audioFormat_, d->channels, current_, "channel_format", SPEAKERS_STEREO);
		emit audio_->currentIndexChanged(audio_->currentIndex()); // 오디오 칸 켜기/끄기
		return;
	}
	unavailable(input_);
	unavailable(audioInput_, QStringLiteral("Default"));
	unavailable(audioFormat_, QStringLiteral("Default"));
	if (id.startsWith(kAv))
		formats_ = devices::cameraFormats(id.mid(kAv.size()).toStdString());
	if (formats_.empty()) {
		unavailable(size_, QStringLiteral("Auto"));
		unavailable(rate_, QStringLiteral("Auto"));
		unavailable(pixel_, QStringLiteral("Default"));
		return;
	}
	std::vector<QSize> sizes;
	for (const devices::CameraFormat &f : formats_)
		if (std::find(sizes.begin(), sizes.end(), QSize(f.width, f.height)) == sizes.end())
			sizes.emplace_back(f.width, f.height);
	std::sort(sizes.begin(), sizes.end(), [](const QSize &a, const QSize &b) {
		return a.width() != b.width() ? a.width() < b.width() : a.height() < b.height();
	});
	// 처음 값: 저장된 형식의 크기 → 1920x1080 → 가장 큰 크기
	QSize want(1920, 1080);
	const std::string saved = str(current_, "supported_format").toStdString();
	for (const devices::CameraFormat &f : formats_)
		if (f.key == saved)
			want = QSize(f.width, f.height);
	size_->clear();
	for (const QSize &s : sizes)
		size_->addItem(QStringLiteral("%1x%2").arg(s.width()).arg(s.height()), s);
	const int at = size_->findData(want);
	size_->setCurrentIndex(at >= 0 ? at : size_->count() - 1);
	size_->setEnabled(true);
	fillRates();
}

void CameraForm::fillRates()
{
	if (formats_.empty())
		return;
	const QSignalBlocker block(rate_);
	const QSize size = size_->currentData().toSize();
	// 처음 값: 쓰던 값 → 저장된 값 → 방송 화면의 프레임 수에 가장 가까운 값
	double want = 0.0;
	media_frames_per_second saved = {};
	obs_video_info ovi = {};
	if (rate_->isEnabled() && rate_->currentData().isValid()) {
		const QSize r = rate_->currentData().toSize();
		want = double(r.width()) / r.height();
	} else if (current_ && obs_data_get_frames_per_second(current_, "frame_rate", &saved, nullptr) && saved.denominator) {
		want = double(saved.numerator) / saved.denominator;
	} else if (obs_get_video_info(&ovi)) {
		want = double(ovi.fps_num) / ovi.fps_den;
	}
	std::vector<devices::FrameRate> rates;
	for (const devices::CameraFormat &f : formats_)
		if (QSize(f.width, f.height) == size)
			for (const devices::FrameRate &r : f.rates)
				if (std::none_of(rates.begin(), rates.end(), [&r](const devices::FrameRate &o) {
					    return std::fabs(o.fps() - r.fps()) < 0.005;
				    }))
					rates.push_back(r);
	std::sort(rates.begin(), rates.end(),
		  [](const devices::FrameRate &a, const devices::FrameRate &b) { return a.fps() < b.fps(); });
	rate_->clear();
	int best = 0;
	for (size_t i = 0; i < rates.size(); ++i) {
		rate_->addItem(rateText(rates[i]), QSize(int(rates[i].num), int(rates[i].den))); // 분수를 QSize로 담는다
		if (std::fabs(rates[i].fps() - want) < std::fabs(rates[size_t(best)].fps() - want))
			best = int(i);
	}
	rate_->setCurrentIndex(best);
	rate_->setEnabled(rate_->count() > 0);
	fillPixels();
}

namespace {
// 이 형식이 낼 수 있는, 고른 값과 같은 프레임 수 (형식마다 분수가 조금 다를 수 있다)
const devices::FrameRate *matchRate(const devices::CameraFormat &f, const QSize &chosen)
{
	for (const devices::FrameRate &r : f.rates)
		if (chosen.height() > 0 && std::fabs(r.fps() - double(chosen.width()) / chosen.height()) < 0.005)
			return &r;
	return nullptr;
}
} // namespace

void CameraForm::fillPixels()
{
	if (formats_.empty())
		return;
	const QString want = pixel_->isEnabled() && pixel_->currentIndex() >= 0 ? pixel_->currentData().toString()
										: str(current_, "goyo_video_format");
	pixel_->clear();
	pixel_->addItem(QStringLiteral("Default"), QString());
	for (const devices::CameraFormat &f : formats_) {
		const QString name = QString::fromStdString(f.pixel);
		if (QSize(f.width, f.height) == size_->currentData().toSize() && matchRate(f, rate_->currentData().toSize()) &&
		    pixel_->findData(name) < 0)
			pixel_->addItem(name, name);
	}
	pixel_->setCurrentIndex(std::max(0, pixel_->findData(want)));
	pixel_->setEnabled(true);
}

QString CameraForm::cameraName() const
{
	return camera_->currentText();
}

QString CameraForm::collect(obs_data_t *s) const
{
	if (!camera_->isEnabled())
		return QStringLiteral("There are no cameras connected. Connect a camera and open this window again.");
	obs_data_set_bool(s, Input::kCameraInterlaced, interlaced_->isChecked());
	const QString audio = audio_->currentData().toString();
	obs_data_set_string(s, Input::kCameraAudio, audio.toUtf8().constData());
	const QString id = camera_->currentData().toString();
	if (id.startsWith(kDl)) {
		obs_data_set_string(s, Input::kCameraEngine, "decklink");
		const devices::DeckLinkInput *d = deckLink();
		if (!d)
			return {}; // 연결 안 된 장치: 나머지 설정은 그대로
		obs_data_set_string(s, "device_hash", d->device.id.c_str());
		obs_data_set_string(s, "device_name", d->device.name.c_str());
		obs_data_set_int(s, "mode_id", size_->currentData().toLongLong());
		obs_data_set_string(s, "mode_name", size_->currentText().toUtf8().constData());
		if (input_->count())
			obs_data_set_int(s, "video_connection", input_->currentData().toLongLong());
		if (pixel_->count())
			obs_data_set_int(s, "pixel_format", pixel_->currentData().toLongLong());
		if (audioInput_->count())
			obs_data_set_int(s, "audio_connection", audioInput_->currentData().toLongLong());
		// 내장 오디오가 아니면 플러그인이 소리를 내지 않게 한다
		obs_data_set_int(s, "channel_format",
				 audio == QLatin1String("builtin") ? audioFormat_->currentData().toLongLong() : SPEAKERS_UNKNOWN);
		return {};
	}
	obs_data_set_string(s, "device", id.mid(kAv.size()).toUtf8().constData());
	const QSize size = size_->currentData().toSize(), rate = rate_->currentData().toSize();
	const std::string pixel = pixel_->currentData().toString().toStdString();
	const devices::CameraFormat *best = nullptr;
	for (const devices::CameraFormat &f : formats_)
		if (QSize(f.width, f.height) == size && matchRate(f, rate) && (pixel.empty() || f.pixel == pixel) &&
		    (!best || f.rank < best->rank))
			best = &f;
	if (!best) {
		// 형식을 알 수 없는 장치: 쓰던 설정이 없을 때만 플러그인의 높은 화질
		if (!current_) {
			obs_data_set_bool(s, "use_preset", true);
			obs_data_set_string(s, "preset", "AVCaptureSessionPresetHigh");
		}
		return {};
	}
	const devices::FrameRate *r = matchRate(*best, rate);
	obs_data_set_bool(s, "use_preset", false);
	obs_data_set_string(s, "supported_format", best->key.c_str());
	obs_data_set_frames_per_second(s, "frame_rate", media_frames_per_second{r->num, r->den}, nullptr);
	obs_data_set_string(s, "goyo_video_format", pixel.c_str());
	return {};
}

// ---------------------------------------------------------------- 카메라 설정 창

CameraDialog::CameraDialog(core::Studio &studio, core::Input *input, QWidget *parent)
	: QDialog(parent),
	  studio_(studio),
	  input_(input)
{
	setWindowTitle(QStringLiteral("Camera Settings - %1").arg(QString::fromStdString(input->name())));
	resize(560, 480);
	auto *root = new QVBoxLayout(this);
	root->setContentsMargins(14, 14, 14, 12);
	root->setSpacing(10);
	auto *top = new QHBoxLayout();
	top->addWidget(new QLabel(QStringLiteral("Name"), this));
	name_ = new QLineEdit(QString::fromStdString(input->name()), this);
	top->addSpacing(40);
	top->addWidget(name_, 1);
	root->addLayout(top);
	OBSDataAutoRelease s = input->settings();
	form_ = new CameraForm(s, this);
	root->addWidget(form_);
	root->addStretch(1);
	// 단추 순서는 vMix와 같게 확인 · 취소 (QDialogButtonBox는 Mac에서 순서를 바꾼다)
	auto *bottom = new QHBoxLayout();
	bottom->addStretch(1);
	auto *ok = new QPushButton(QStringLiteral("OK"), this);
	ok->setDefault(true);
	ok->setMinimumWidth(100);
	auto *cancel = new QPushButton(QStringLiteral("Cancel"), this);
	cancel->setAutoDefault(false);
	cancel->setMinimumWidth(100);
	bottom->addWidget(ok);
	bottom->addWidget(cancel);
	root->addLayout(bottom);
	connect(ok, &QPushButton::clicked, this, &CameraDialog::accept);
	connect(cancel, &QPushButton::clicked, this, &QDialog::reject);
}

void CameraDialog::accept()
{
	OBSDataAutoRelease s = input_->settings();
	const QString problem = form_->collect(s);
	if (!problem.isEmpty()) {
		QMessageBox::information(this, windowTitle(), problem);
		return;
	}
	input_->updateSettings(s);
	const std::string name = name_->text().trimmed().toStdString();
	if (!name.empty() && name != input_->name())
		studio_.renameInput(input_, name);
	QDialog::accept();
}

} // namespace goyo::ui
