// SPDX-License-Identifier: GPL-2.0-or-later
#include "core/TitleDesign.h"

#include "core/Logging.h"
#include "core/Slides.h"

#include <obs.hpp>
#include <graphics/srgb.h>

#include <QDir>
#include <QFile>
#include <QFont>
#include <QFontMetricsF>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QPainter>
#include <QPainterPath>
#include <QSaveFile>
#include <QStringList>
#include <QUuid>

#include <algorithm>
#include <array>
#include <cmath>
#include <condition_variable>
#include <mutex>
#include <optional>
#include <thread>

namespace goyo::core::titles {

namespace {

#if defined(_WIN32)
const QString kDefaultFont = QStringLiteral("Malgun Gothic");
#else
const QString kDefaultFont = QStringLiteral("Apple SD Gothic Neo");
#endif

QColor colour(uint32_t abgr)
{
	return QColor(int(abgr & 0xFF), int((abgr >> 8) & 0xFF), int((abgr >> 16) & 0xFF), int(abgr >> 24));
}

const char *typeName(Object::Type t)
{
	return t == Object::Type::Text ? "text" : t == Object::Type::Box ? "box" : "image";
}

void paintText(QPainter &p, const Object &o)
{
	if (o.text.empty())
		return;
	QFont font(o.font.empty() ? kDefaultFont : QString::fromStdString(o.font));
	font.setPixelSize(std::max(1, o.size));
	font.setBold(o.bold);
	font.setItalic(o.italic);
	font.setHintingPreference(QFont::PreferNoHinting);
	const QFontMetricsF fm(font);
	const QStringList lines = QString::fromStdString(o.text).split(QLatin1Char('\n'));
	double width = 1;
	for (const QString &l : lines)
		width = std::max(width, fm.horizontalAdvance(l));
	const double height = std::max(1.0, fm.height() + fm.lineSpacing() * double(lines.size() - 1));
	const double s = std::min({1.0, o.w / width, o.h / height});
	p.save();
	p.translate(o.x, o.y + (o.h - height * s) / 2);
	p.scale(s, s);
	p.setFont(font);
	const double box = o.w / s;
	const auto at = [&](int i) {
		const double free = box - fm.horizontalAdvance(lines[i]);
		const double x = o.align == Object::Align::Left ? 0 : o.align == Object::Align::Center ? free / 2 : free;
		return QPointF(x, fm.ascent() + fm.lineSpacing() * i);
	};
	if (o.shadow || o.outline > 0) {
		QPainterPath path;
		path.setFillRule(Qt::WindingFill);
		for (int i = 0; i < lines.size(); ++i)
			path.addText(at(i), font, lines[i]);
		const QPen pen(colour(o.outlineColor), o.outline * 2.0, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin);
		if (o.shadow) {
			const double d = std::max(2.0, o.size * 0.06);
			const QColor dark(0, 0, 0, 160);
			QPainterPath all = path;
			if (o.outline > 0) {
				QPainterPathStroker stroker(pen);
				all = stroker.createStroke(path).united(path);
			}
			p.fillPath(all.translated(d, d), dark);
		}
		if (o.outline > 0)
			p.strokePath(path, pen);
	}
	p.setPen(colour(o.color));
	for (int i = 0; i < lines.size(); ++i)
		p.drawText(at(i), lines[i]);
	p.restore();
}

void paintBox(QPainter &p, const Object &o)
{
	QPainterPath path;
	if (o.slant != 0) {
		const double k = std::clamp(double(o.slant), -o.w, o.w), a = std::max(k, 0.0), b = std::max(-k, 0.0);
		path.addPolygon(QPolygonF({{o.x + a, o.y}, {o.x + o.w - b, o.y}, {o.x + o.w - a, o.y + o.h}, {o.x + b, o.y + o.h}}));
		path.closeSubpath();
	} else {
		const double r = std::min({double(o.radius), o.w / 2, o.h / 2});
		path.addRoundedRect(QRectF(o.x, o.y, o.w, o.h), r, r);
	}
	p.fillPath(path, colour(o.color));
}

void paintImage(QPainter &p, const Object &o, ImageCache &images)
{
	if (o.file.empty())
		return;
	auto it = images.find(o.file);
	if (it == images.end())
		it = images.emplace(o.file, slides::loadImage(o.file, 3840, 2160)).first;
	if (it->second.isNull())
		return;
	const QSizeF size = QSizeF(it->second.size()).scaled(o.w, o.h, Qt::KeepAspectRatio);
	p.save();
	p.setOpacity(double(o.color >> 24) / 255.0);
	p.drawImage(QRectF(QPointF(o.x + (o.w - size.width()) / 2, o.y + (o.h - size.height()) / 2), size), it->second);
	p.restore();
}

QString folder()
{
	return QDir(QString::fromStdString(logging::configDir())).filePath(QStringLiteral("titles"));
}

// 선형 공간에서 알파를 곱한다 (libobs의 그림 소스와 같은 형식). 반투명한 점만 계산하고 표를 쓴다
void premultiply(QImage &image)
{
	static const auto toLinear = [] {
		std::array<float, 256> t{};
		for (int i = 0; i < 256; ++i)
			t[size_t(i)] = gs_srgb_nonlinear_to_linear(float(i) / 255.0f);
		return t;
	}();
	static const auto toSrgb = [] {
		std::vector<uint8_t> t(65536);
		for (size_t i = 0; i < t.size(); ++i)
			t[i] = uint8_t(gs_srgb_linear_to_nonlinear(float(i) / 65535.0f) * 255.0f + 0.5f);
		return t;
	}();
	for (int y = 0; y < image.height(); ++y) {
		uint8_t *px = image.scanLine(y);
		for (int x = 0; x < image.width(); ++x, px += 4) {
			if (px[3] == 255)
				continue;
			const float a = float(px[3]) / 255.0f;
			for (int c = 0; c < 3; ++c)
				px[c] = toSrgb[size_t(toLinear[px[c]] * a * 65535.0f + 0.5f)];
		}
	}
}

} // namespace

std::string Design::newKey() const
{
	for (int i = 1;; ++i) {
		const std::string key = "o" + std::to_string(i);
		if (std::none_of(objects.begin(), objects.end(), [&](const Object &o) { return o.key == key; }))
			return key;
	}
}

std::string toJson(const Design &design)
{
	QJsonArray list;
	const auto str = [](const std::string &s) { return QString::fromStdString(s); };
	for (const Object &o : design.objects) {
		QJsonObject j{{"type", QString::fromLatin1(typeName(o.type))}, {"key", str(o.key)}, {"name", str(o.name)},
			      {"x", o.x}, {"y", o.y}, {"w", o.w}, {"h", o.h}, {"color", double(o.color)}};
		if (o.type == Object::Type::Text) {
			j["text"] = str(o.text);
			j["font"] = str(o.font);
			j["size"] = o.size;
			j["bold"] = o.bold;
			j["italic"] = o.italic;
			j["shadow"] = o.shadow;
			j["align"] = int(o.align);
			j["outline"] = o.outline;
			j["outline_color"] = double(o.outlineColor);
		} else if (o.type == Object::Type::Box) {
			j["radius"] = o.radius;
			j["slant"] = o.slant;
		} else {
			j["file"] = str(o.file);
		}
		list.append(j);
	}
	const QJsonObject root{{"name", str(design.name)}, {"objects", list}};
	return QJsonDocument(root).toJson(QJsonDocument::Compact).toStdString();
}

bool fromJson(const std::string &json, Design &design)
{
	const QJsonDocument doc = QJsonDocument::fromJson(QByteArray::fromStdString(json));
	if (!doc.isObject() || !doc.object().value(QStringLiteral("objects")).isArray())
		return false;
	Design d;
	d.name = doc.object().value(QStringLiteral("name")).toString().toStdString();
	// 파일에서 온 값은 그릴 수 있는 범위로 자른다
	const auto num = [](const QJsonObject &j, const char *key, double fallback, double lo, double hi) {
		return std::clamp(j.value(QLatin1String(key)).toDouble(fallback), lo, hi);
	};
	for (const QJsonValue &v : doc.object().value(QStringLiteral("objects")).toArray()) {
		const QJsonObject j = v.toObject();
		Object o;
		const QString type = j.value(QStringLiteral("type")).toString();
		o.type = type == QLatin1String("box") ? Object::Type::Box : type == QLatin1String("image") ? Object::Type::Image : Object::Type::Text;
		o.key = j.value(QStringLiteral("key")).toString().toStdString();
		if (o.key.empty() || std::any_of(d.objects.begin(), d.objects.end(), [&](const Object &e) { return e.key == o.key; }))
			o.key = d.newKey();
		o.name = j.value(QStringLiteral("name")).toString().toStdString();
		o.x = num(j, "x", 0, -8000, 8000);
		o.y = num(j, "y", 0, -8000, 8000);
		o.w = num(j, "w", 400, 1, 8000);
		o.h = num(j, "h", 100, 1, 8000);
		o.color = uint32_t(num(j, "color", 4294967295.0, 0, 4294967295.0));
		o.text = j.value(QStringLiteral("text")).toString().toStdString();
		o.font = j.value(QStringLiteral("font")).toString().toStdString();
		o.size = int(num(j, "size", 48, 1, 1000));
		o.bold = j.value(QStringLiteral("bold")).toBool(true);
		o.italic = j.value(QStringLiteral("italic")).toBool(false);
		o.shadow = j.value(QStringLiteral("shadow")).toBool(false);
		o.align = Object::Align(int(num(j, "align", 0, 0, 2)));
		o.outline = int(num(j, "outline", 0, 0, 100));
		o.outlineColor = uint32_t(num(j, "outline_color", 4278190080.0, 0, 4294967295.0));
		o.radius = int(num(j, "radius", 0, 0, 1000));
		o.slant = int(num(j, "slant", 0, -1000, 1000));
		o.file = j.value(QStringLiteral("file")).toString().toStdString();
		d.objects.push_back(std::move(o));
	}
	design = std::move(d);
	return true;
}

Design plainText(const std::string &text)
{
	Object o;
	o.key = "o1";
	o.name = "Text";
	o.x = 120, o.y = 820, o.w = 1680, o.h = 200;
	o.text = text;
	o.size = 72;
	o.align = Object::Align::Center;
	o.outline = 4;
	o.shadow = true;
	return {"Text only", {o}};
}

bool isCustom(obs_data_t *settings)
{
	return std::string(obs_data_get_string(settings, "template")) == kCustomId;
}

obs_data_t *designSettings(const Design &design)
{
	obs_data_t *s = obs_data_create();
	obs_data_set_string(s, "template", kCustomId);
	obs_data_set_string(s, "design", toJson(design).c_str());
	for (const Object &o : design.objects)
		if (o.type == Object::Type::Text)
			setFieldText(s, o.key, o.text);
	return s;
}

std::vector<Field> fieldsOf(obs_data_t *settings)
{
	if (!isCustom(settings)) {
		const TemplateInfo *info = find(obs_data_get_string(settings, "template"));
		return (info ? *info : templates().front()).fields;
	}
	std::vector<Field> out;
	for (const Object &o : designOf(settings).objects)
		if (o.type == Object::Type::Text)
			out.push_back({o.key, o.name, {}});
	return out;
}

void paint(QPainter &p, const Design &design, QSizeF size, ImageCache &images)
{
	p.save();
	p.setRenderHints(QPainter::Antialiasing | QPainter::TextAntialiasing | QPainter::SmoothPixmapTransform);
	p.scale(size.width() / kDesignWidth, size.height() / kDesignHeight);
	for (const Object &o : design.objects) {
		if (o.type == Object::Type::Text)
			paintText(p, o);
		else if (o.type == Object::Type::Box)
			paintBox(p, o);
		else
			paintImage(p, o, images);
	}
	p.restore();
}

namespace {
QImage renderWith(const Design &design, QSize size, ImageCache &images)
{
	QImage image(size, QImage::Format_RGBA8888_Premultiplied);
	image.fill(Qt::transparent);
	QPainter p(&image);
	paint(p, design, size, images);
	p.end();
	return image;
}
} // namespace

QImage render(const Design &design, QSize size)
{
	ImageCache images;
	return renderWith(design, size, images);
}

// ---------------------------------------------------------------- My Titles

std::vector<UserTitle> userTitles()
{
	std::vector<UserTitle> out;
	const QDir dir(folder());
	for (const QString &name : dir.entryList({QStringLiteral("*.json")}, QDir::Files)) {
		QFile f(dir.filePath(name));
		UserTitle t;
		if (!f.open(QIODevice::ReadOnly) || !fromJson(f.readAll().toStdString(), t.design)) {
			blog(LOG_WARNING, "[title] 자막 디자인을 읽지 못함: %s", name.toUtf8().constData());
			continue;
		}
		t.id = name.chopped(5).toStdString();
		out.push_back(std::move(t));
	}
	std::sort(out.begin(), out.end(), [](const UserTitle &a, const UserTitle &b) {
		return QString::localeAwareCompare(QString::fromStdString(a.design.name), QString::fromStdString(b.design.name)) < 0;
	});
	return out;
}

std::string saveUserTitle(const std::string &id, const Design &design)
{
	const QString name = id.empty() ? QUuid::createUuid().toString(QUuid::WithoutBraces) : QString::fromStdString(id);
	if (!QDir().mkpath(folder()))
		return {};
	QSaveFile f(QDir(folder()).filePath(name + QStringLiteral(".json")));
	const QByteArray data = QByteArray::fromStdString(toJson(design));
	if (!f.open(QIODevice::WriteOnly) || f.write(data) != data.size() || !f.commit()) {
		blog(LOG_WARNING, "[title] 자막 디자인을 저장하지 못함: %s", f.errorString().toUtf8().constData());
		return {};
	}
	return name.toStdString();
}

bool removeUserTitle(const std::string &id)
{
	return !id.empty() && QFile::remove(QDir(folder()).filePath(QString::fromStdString(id) + QStringLiteral(".json")));
}

// ---------------------------------------------------------------- 방송 화면

struct DesignLayer::Impl {
	struct Job {
		Design design;
		QSize size;
	};
	std::mutex mutex;
	std::condition_variable wake, finished;
	std::optional<Job> job;
	std::optional<Job> last; // 같은 내용이면 다시 그리지 않는다
	QImage ready;            // 다 그렸지만 아직 올리지 않은 그림
	bool busy = false, stop = false;
	gs_texture_t *texture = nullptr; // 렌더 스레드
	std::thread thread;

	void run()
	{
		ImageCache images;
		std::unique_lock lock(mutex);
		for (;;) {
			wake.wait(lock, [this] { return stop || job; });
			if (stop)
				return;
			const Job j = std::move(*job);
			job.reset();
			busy = true;
			lock.unlock();
			// 더 이상 쓰지 않는 그림 파일은 버린다
			std::erase_if(images, [&](const auto &e) {
				return std::none_of(j.design.objects.begin(), j.design.objects.end(),
						    [&](const Object &o) { return o.file == e.first; });
			});
			QImage image = renderWith(j.design, j.size, images).convertToFormat(QImage::Format_RGBA8888);
			premultiply(image);
			lock.lock();
			ready = std::move(image);
			busy = false;
			finished.notify_all();
		}
	}
};

DesignLayer::DesignLayer() : d_(std::make_unique<Impl>())
{
	d_->thread = std::thread([this] { d_->run(); });
}

DesignLayer::~DesignLayer()
{
	{
		std::lock_guard lock(d_->mutex);
		d_->stop = true;
	}
	d_->wake.notify_all();
	d_->thread.join();
	if (d_->texture) {
		obs_enter_graphics();
		gs_texture_destroy(d_->texture);
		obs_leave_graphics();
	}
}

void DesignLayer::set(const Design &design, QSize size, bool wait)
{
	std::unique_lock lock(d_->mutex);
	if (d_->last && d_->last->size == size && d_->last->design == design)
		return;
	d_->last = Impl::Job{design, size};
	d_->job = d_->last;
	d_->wake.notify_all();
	if (wait)
		d_->finished.wait(lock, [this] { return !d_->job && !d_->busy; });
}

bool DesignLayer::draw()
{
	QImage image;
	{
		std::lock_guard lock(d_->mutex);
		image = std::move(d_->ready);
		d_->ready = QImage();
	}
	if (!image.isNull()) {
		gs_texture_destroy(d_->texture);
		const uint8_t *data = image.constBits(); // RGBA8888은 줄 사이에 빈 곳이 없다
		d_->texture = gs_texture_create(uint32_t(image.width()), uint32_t(image.height()), GS_RGBA, 1, &data, 0);
	}
	if (!d_->texture)
		return false;
	const bool previous = gs_framebuffer_srgb_enabled();
	gs_enable_framebuffer_srgb(true);
	gs_blend_state_push();
	gs_blend_function(GS_BLEND_ONE, GS_BLEND_INVSRCALPHA);
	gs_effect_t *effect = obs_get_base_effect(OBS_EFFECT_DEFAULT);
	gs_effect_set_texture_srgb(gs_effect_get_param_by_name(effect, "image"), d_->texture);
	while (gs_effect_loop(effect, "Draw"))
		gs_draw_sprite(d_->texture, 0, 0, 0);
	gs_blend_state_pop();
	gs_enable_framebuffer_srgb(previous);
	return true;
}

} // namespace goyo::core::titles
