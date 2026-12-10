// SPDX-License-Identifier: GPL-2.0-or-later
#include "ui/CameraForm.h"

#include "core/Input.h"
#include "core/Studio.h"

#include <QCheckBox>
#include <QCollator>
#include <QColor>
#include <QComboBox>
#include <QStandardItemModel>
#include <util/base.h>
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
#include <map>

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

// ---- 장치 목록 기억 (D-111): 카메라 목록과 장치별 형식을 읽는 데 장치마다 1초 가까이 걸린다.
// 처음 한 번만 읽고, Refresh를 누르면 다시 읽는다
struct DeviceCache {
	bool valid = false;
	std::vector<devices::Device> cameras;
	std::vector<devices::DeckLinkInput> deckLinks;
	std::map<std::string, std::vector<devices::CameraFormat>> formats;
};
DeviceCache &deviceCache()
{
	static DeviceCache cache;
	return cache;
}
void loadDevices(bool refresh)
{
	DeviceCache &c = deviceCache();
	if (c.valid && !refresh)
		return;
	c = {};
	c.cameras = devices::cameras();
	c.deckLinks = devices::deckLinkInputs();
	c.valid = true;
}
std::vector<devices::CameraFormat> cachedFormats(const std::string &id)
{
	auto &formats = deviceCache().formats;
	auto it = formats.find(id);
	if (it == formats.end())
		it = formats.emplace(id, devices::cameraFormats(id)).first;
	return it->second;
}

// 가상 카메라 (다른 방송 프로그램이 내보내는 화면): 목록 맨 아래 따로
bool isVirtualCamera(const QString &name)
{
	static const char *marks[] = {"virtual", "vmix video", "obs ", "obs-", "ndi webcam", "xsplit", "manycam", "snap camera",
				      "streamlabs", "prism"};
	const QString n = name.toLower() + QLatin1Char(' ');
	for (const char *m : marks)
		if (n.contains(QLatin1String(m)))
			return true;
	return false;
}
// DeckLink 카드의 DirectShow 이름 (같은 단자를 DeckLink 항목으로 한 번 더 보여 줌)
bool isBlackmagicDirectShow(const QString &name)
{
	return name.startsWith(QLatin1String("Blackmagic WDM Capture"), Qt::CaseInsensitive) ||
	       name.startsWith(QLatin1String("Decklink Video Capture"), Qt::CaseInsensitive);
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
	{
		// 목록 다시 읽기 (새로 꽂은 카메라). 처음 읽은 목록은 기억해 두어 창이 빨리 열린다
		auto *refresh = new QPushButton(QStringLiteral("Refresh"), this);
		refresh->setToolTip(QStringLiteral("Search for cameras again (after connecting a new device)"));
		auto *line = new QHBoxLayout();
		line->setSpacing(6);
		form->removeRow(form->rowCount() - 1); // row()가 넣은 줄을 단추와 함께 다시 넣는다
		camera_ = new QComboBox(this);
		camera_->setObjectName(QStringLiteral("Camera"));
		camera_->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
		camera_->setMinimumWidth(260);
		camera_->setMaxVisibleItems(24);
		line->addWidget(camera_, 1);
		line->addWidget(refresh);
		form->addRow(QStringLiteral("Camera"), line);
		connect(refresh, &QPushButton::clicked, this, [this]() { fillCameras(true); });
	}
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

	// ---- 장치 목록 (vMix처럼 묶고 정리, D-111): 처음 한 번만 읽고 기억한다 ----
	dlOnly_ = current && str(current, Input::kCameraEngine) == QLatin1String("decklink");
	fillCameras(false);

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

void CameraForm::fillCameras(bool refresh)
{
	const QString keep = camera_->currentData().toString();
	loadDevices(refresh);
	const DeviceCache &cache = deviceCache();
	const QSignalBlocker block(camera_);
	camera_->clear();
	camera_->setEnabled(true);
	deckLinks_.clear();

	QCollator collator;
	collator.setNumericMode(true); // "(2)"가 "(10)"보다 앞
	collator.setCaseSensitivity(Qt::CaseInsensitive);
	using Item = std::pair<QString, QString>; // 이름, 값
	const auto sorted = [&collator](std::vector<Item> items) {
		std::sort(items.begin(), items.end(), [&collator](const Item &a, const Item &b) { return collator.compare(a.first, b.first) < 0; });
		return items;
	};
	const QString currentId = !current_ ? QString() : dlOnly_ ? kDl + str(current_, "device_hash") : kAv + str(current_, "device");

	// 묶음: Blackmagic DeckLink · 캡처 장치 · 가상 카메라 (vMix처럼 장치 종류별로 정리)
	std::vector<Item> deck, capture, virtuals;
	if (!current_ || dlOnly_) {
		deckLinks_ = cache.deckLinks;
		// 플러그인 목록 첫 줄은 빈 항목("장치 없음")이다
		std::erase_if(deckLinks_, [](const devices::DeckLinkInput &d) { return d.device.id.empty(); });
		for (const devices::DeckLinkInput &d : deckLinks_)
			deck.emplace_back(QString::fromStdString(d.device.name), kDl + QString::fromStdString(d.device.id));
	}
	if (!dlOnly_)
		for (const devices::Device &d : cache.cameras) {
			const QString name = QString::fromStdString(d.name), id = kAv + QString::fromStdString(d.id);
			// DeckLink 항목이 있으면 같은 카드의 DirectShow 이름은 숨긴다 (지금 쓰는 장치는 남김)
			if (!deck.empty() && isBlackmagicDirectShow(name) && id != currentId)
				continue;
			(isVirtualCamera(name) ? virtuals : capture).emplace_back(name, id);
		}

	auto *model = qobject_cast<QStandardItemModel *>(camera_->model());
	const auto header = [this, model](const QString &title) {
		camera_->addItem(QStringLiteral("── %1 ──").arg(title));
		if (model)
			if (QStandardItem *it = model->item(camera_->count() - 1)) {
				it->setFlags(Qt::NoItemFlags); // 고를 수 없는 제목 줄
				QFont f = it->font();
				f.setBold(true);
				it->setFont(f);
				it->setForeground(QColor(0x8a, 0x93, 0x9c));
			}
	};
	const auto group = [&](const QString &title, const std::vector<Item> &items) {
		if (items.empty())
			return;
		header(title);
		for (const Item &i : sorted(items))
			camera_->addItem(i.first, i.second);
	};
	group(QStringLiteral("Blackmagic DeckLink"), deck);
	group(QStringLiteral("Video Capture Devices"), capture);
	group(QStringLiteral("Virtual Cameras"), virtuals);

	if (current_ && currentId.size() > 3 && camera_->findData(currentId) < 0) {
		// 지금 장치가 빠져 있어도 설정을 잃지 않게 목록에 남긴다
		const QString name = str(current_, "device_name");
		camera_->insertItem(0, QStringLiteral("%1 (not connected)").arg(name.isEmpty() ? QStringLiteral("Camera") : name), currentId);
	}
	// 처음 값: 쓰던 장치 → 지금 장치 → 첫 번째로 고를 수 있는 장치
	int at = camera_->findData(keep.isEmpty() ? currentId : keep);
	if (at < 0)
		for (int i = 0; i < camera_->count() && at < 0; ++i)
			if (camera_->itemData(i).isValid())
				at = i;
	if (at < 0)
		unavailable(camera_, QStringLiteral("No cameras connected"));
	else
		camera_->setCurrentIndex(at);
	blog(LOG_INFO, "[camera] 목록: DeckLink %zu, 캡처 %zu, 가상 %zu (원래 %zu개)", deck.size(), capture.size(), virtuals.size(),
	     cache.cameras.size() + cache.deckLinks.size());
	if (refresh)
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
		formats_ = cachedFormats(id.mid(kAv.size()).toStdString());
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
		return QStringLiteral("There are no cameras connected. Connect a camera and press Refresh.");
	if (!camera_->currentData().isValid())
		return QStringLiteral("Please select a camera.");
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
