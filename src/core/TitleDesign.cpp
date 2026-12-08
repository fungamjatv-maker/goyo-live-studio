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

QFont fontOf(const Object &o)
{
	QFont font(o.font.empty() ? kDefaultFont : QString::fromStdString(o.font));
	font.setPixelSize(std::max(1, o.size));
	font.setBold(o.bold);
	font.setItalic(o.italic);
	font.setHintingPreference(QFont::PreferNoHinting);
	return font;
}

void paintText(QPainter &p, const Object &o)
{
	if (o.text.empty())
		return;
	const QFont font = fontOf(o);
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

// 흐르는 글자를 한 줄(위아래로 흐르면 한 장)로 편 것. 자리는 (0, 0)부터
Object stripOf(const Object &o)
{
	Object s = o;
	s.scroll = Object::Scroll::None;
	s.x = s.y = 0;
	const bool across = o.scroll == Object::Scroll::Left || o.scroll == Object::Scroll::Right;
	QStringList lines = QString::fromStdString(o.text).split(QLatin1Char('\n'));
	const QFontMetricsF fm(fontOf(o));
	if (across) {
		lines.removeAll(QString());
		const QString line = lines.join(QStringLiteral("          "));
		s.text = line.toStdString();
		s.align = Object::Align::Left;
		s.w = std::clamp(fm.horizontalAdvance(line) + 2, 1.0, 100000.0);
	} else {
		s.h = std::clamp(fm.height() + fm.lineSpacing() * double(lines.size() - 1), 1.0, 100000.0);
	}
	return s;
}

// 상자 왼쪽 위에서 잰 strip의 자리. ms < 0이면 멈춘 그림
QPointF stripAt(const Object &o, QSizeF strip, double ms)
{
	if (ms < 0)
		return {0, 0};
	const bool across = o.scroll == Object::Scroll::Left || o.scroll == Object::Scroll::Right;
	const double box = across ? o.w : o.h, length = across ? strip.width() : strip.height();
	const double moved = std::fmod(ms * o.speed * 30.0 / 1000.0, box + length);
	switch (o.scroll) {
	case Object::Scroll::Left: return {box - moved, 0};
	case Object::Scroll::Right: return {moved - length, 0};
	case Object::Scroll::Up: return {0, box - moved};
	default: return {0, moved - length};
	}
}

void paintTicker(QPainter &p, const Object &o, double ms)
{
	const Object strip = stripOf(o);
	p.save();
	p.setClipRect(QRectF(o.x, o.y, o.w, o.h), Qt::IntersectClip);
	p.translate(QPointF(o.x, o.y) + stripAt(o, QSizeF(strip.w, strip.h), ms));
	paintText(p, strip);
	p.restore();
}

void paintObject(QPainter &p, const Object &o, ImageCache &images, double tickerMs)
{
	if (o.type == Object::Type::Box)
		paintBox(p, o);
	else if (o.type == Object::Type::Image)
		paintImage(p, o, images);
	else if (o.scroll != Object::Scroll::None)
		paintTicker(p, o, tickerMs);
	else
		paintText(p, o);
}

// 움직임의 한 순간
struct Pose {
	double opacity = 1, dx = 0, dy = 0, scale = 1;
	double reveal = 1; // Wipe: 왼쪽부터 보이는 비율
	bool still() const { return opacity == 1 && dx == 0 && dy == 0 && scale == 1 && reveal == 1; }
};

Pose poseOf(const Motion &in, const Motion &out, const Playback &pb, QRectF box)
{
	Pose r;
	const Motion &m = pb.phase == Phase::Out ? out : in;
	if (pb.phase == Phase::Rest || m.move == Move::None)
		return r;
	const double t = std::clamp((pb.ms - m.delayMs) / std::max(1, m.ms), 0.0, 1.0);
	// 들어올 때는 끝에서, 나갈 때는 처음에 천천히
	const double p = pb.phase == Phase::In ? 1 - std::pow(1 - t, 3) : 1 - std::pow(t, 3);
	if (p >= 1)
		return r;
	switch (m.move) {
	case Move::Fade: r.opacity = pb.phase == Phase::In ? t : 1 - t; break; // 일정하게
	case Move::Left: r.dx = -box.right() * (1 - p); break;
	case Move::Right: r.dx = (kDesignWidth - box.left()) * (1 - p); break;
	case Move::Top: r.dy = -box.bottom() * (1 - p); break;
	case Move::Bottom: r.dy = (kDesignHeight - box.top()) * (1 - p); break;
	case Move::Wipe: r.reveal = p; break;
	case Move::Zoom: r.scale = std::max(p, 0.001), r.opacity = p; break;
	default: break;
	}
	if (p <= 0)
		r.opacity = 0;
	return r;
}

// 글자 테두리 · 그림자 · 기운 글자가 상자 밖으로 조금 나간다
QRectF boundsOf(const Object &o)
{
	const double pad = o.type == Object::Type::Text ? o.outline * 2.0 + o.size * 0.4 + 2 : 2;
	return QRectF(o.x, o.y, o.w, o.h).adjusted(-pad, -pad, pad, pad);
}

const char *kMoveKeys[kMoveCount] = {"none", "fade", "left", "right", "top", "bottom", "wipe", "zoom"};
const char *kScrollKeys[] = {"none", "left", "right", "up", "down"};

template<size_t N> int indexOf(const char *(&keys)[N], const QString &key)
{
	for (size_t i = 0; i < N; ++i)
		if (key == QLatin1String(keys[i]))
			return int(i);
	return 0;
}

QJsonObject motionJson(const Motion &m)
{
	return {{"move", QString::fromLatin1(kMoveKeys[int(m.move)])}, {"ms", m.ms}, {"delay", m.delayMs}};
}

Motion motionFrom(const QJsonObject &j)
{
	Motion m;
	m.move = Move(indexOf(kMoveKeys, j.value(QStringLiteral("move")).toString()));
	m.ms = std::clamp(j.value(QStringLiteral("ms")).toInt(500), 1, 10000);
	m.delayMs = std::clamp(j.value(QStringLiteral("delay")).toInt(0), 0, 10000);
	return m;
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
			if (o.scroll != Object::Scroll::None) {
				j["scroll"] = QString::fromLatin1(kScrollKeys[int(o.scroll)]);
				j["speed"] = o.speed;
			}
		} else if (o.type == Object::Type::Box) {
			j["radius"] = o.radius;
			j["slant"] = o.slant;
		} else {
			j["file"] = str(o.file);
		}
		if (o.in.move != Move::None)
			j["in"] = motionJson(o.in);
		if (o.out.move != Move::None)
			j["out"] = motionJson(o.out);
		list.append(j);
	}
	QJsonObject root{{"name", str(design.name)}, {"objects", list}};
	if (design.in.move != Move::None)
		root["in"] = motionJson(design.in);
	if (design.out.move != Move::None)
		root["out"] = motionJson(design.out);
	return QJsonDocument(root).toJson(QJsonDocument::Compact).toStdString();
}

bool fromJson(const std::string &json, Design &design)
{
	const QJsonDocument doc = QJsonDocument::fromJson(QByteArray::fromStdString(json));
	if (!doc.isObject() || !doc.object().value(QStringLiteral("objects")).isArray())
		return false;
	Design d;
	d.name = doc.object().value(QStringLiteral("name")).toString().toStdString();
	d.in = motionFrom(doc.object().value(QStringLiteral("in")).toObject());
	d.out = motionFrom(doc.object().value(QStringLiteral("out")).toObject());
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
		o.scroll = Object::Scroll(indexOf(kScrollKeys, j.value(QStringLiteral("scroll")).toString()));
		o.speed = int(num(j, "speed", 4, 1, 100));
		o.in = motionFrom(j.value(QStringLiteral("in")).toObject());
		o.out = motionFrom(j.value(QStringLiteral("out")).toObject());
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

int Design::totalMs(Phase phase) const
{
	if (phase == Phase::Rest)
		return 0;
	int ms = (phase == Phase::In ? in : out).totalMs();
	for (const Object &o : objects)
		ms = std::max(ms, (phase == Phase::In ? o.in : o.out).totalMs());
	return ms;
}

Motion motionOf(obs_data_t *settings, Phase phase)
{
	const std::string prefix = phase == Phase::Out ? "out_" : "in_";
	Motion m;
	m.move = Move(indexOf(kMoveKeys, QString::fromUtf8(obs_data_get_string(settings, (prefix + "move").c_str()))));
	const int ms = int(obs_data_get_int(settings, (prefix + "ms").c_str()));
	m.ms = ms > 0 ? std::min(ms, 10000) : 500;
	return m;
}

void setMotion(obs_data_t *settings, Phase phase, const Motion &motion)
{
	const std::string prefix = phase == Phase::Out ? "out_" : "in_";
	obs_data_set_string(settings, (prefix + "move").c_str(), kMoveKeys[int(motion.move)]);
	obs_data_set_int(settings, (prefix + "ms").c_str(), motion.ms);
}

std::vector<Preset> presets()
{
	std::vector<Preset> list;
	Design text = plainText("Enter your text here");
	list.push_back({text, "Type any text. Press Return for a new line"});

	const auto box = [](const char *key, const char *name, double x, double y, double w, double h, uint32_t color) {
		Object o;
		o.type = Object::Type::Box;
		o.key = key, o.name = name;
		o.x = x, o.y = y, o.w = w, o.h = h, o.color = color;
		return o;
	};
	const auto words = [](const char *key, const char *name, double x, double y, double w, double h, int size, const char *t) {
		Object o;
		o.key = key, o.name = name, o.text = t;
		o.x = x, o.y = y, o.w = w, o.h = h, o.size = size;
		return o;
	};
	constexpr uint32_t kAccent = 0xFFF53D6D, kDark = 0xF0261A16;
	{
		Design d{"Ticker", {box("bar", "Bar", 0, 990, 1920, 60, kDark)}, {}, {}};
		Object t = words("text", "Message", 230, 990, 1690, 60, 32, "Enter your news here\nEach line follows the one before");
		t.bold = false;
		t.scroll = Object::Scroll::Left;
		d.objects.push_back(t);
		d.objects.push_back(box("tag", "Label Background", 0, 990, 230, 60, kAccent));
		Object l = words("label", "Label", 0, 990, 230, 60, 32, "NEWS");
		l.align = Object::Align::Center;
		d.objects.push_back(l);
		d.in = d.out = {Move::Bottom, 400, 0};
		list.push_back({d, "Text that scrolls along the bottom"});
	}
	{
		Object t = words("text", "Credits", 360, 0, 1200, 1080, 56, "Director\nFirstname Lastname\n\nCamera\nFirstname Lastname\n\nThank you for watching");
		t.align = Object::Align::Center;
		t.shadow = true;
		t.scroll = Object::Scroll::Up;
		list.push_back({{"Credits", {t}, {}, {}}, "Lines that scroll up the screen"});
	}
	{
		Design d{"Countdown", {box("bar", "Background", 710, 420, 500, 240, kDark)}, {}, {}};
		d.objects.front().radius = 16;
		Object h = words("label", "Label", 740, 436, 440, 60, 34, "Starting Soon");
		h.align = Object::Align::Center;
		d.objects.push_back(h);
		Object t = words("time", "Time", 730, 500, 460, 140, 120, "05:00");
		t.align = Object::Align::Center;
		d.objects.push_back(t);
		d.in = d.out = {Move::Fade, 500, 0};
		list.push_back({d, "Counts down to the start of the show"});
	}
	return list;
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
	setMotion(s, Phase::In, design.in);
	setMotion(s, Phase::Out, design.out);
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
			out.push_back({o.key, o.name, o.text});
	return out;
}

QRectF boundsOf(const Design &design)
{
	QRectF r;
	for (const Object &o : design.objects)
		r |= boundsOf(o);
	return r & QRectF(0, 0, kDesignWidth, kDesignHeight);
}

namespace {

// pose를 그리는 좌표에 넣는다. 투명도는 겹치는 부분이 비치지 않게 한 장으로 그린 뒤 한 번에
void paintPosed(QPainter &p, const Pose &pose, QRectF box, const std::function<void(QPainter &)> &content)
{
	if (pose.still()) {
		content(p);
		return;
	}
	if (pose.opacity <= 0)
		return;
	p.save();
	p.translate(pose.dx, pose.dy);
	p.translate(box.center());
	p.scale(pose.scale, pose.scale);
	p.translate(-box.center());
	if (pose.reveal < 1)
		p.setClipRect(QRectF(box.left(), box.top(), box.width() * pose.reveal, box.height()), Qt::IntersectClip);
	if (pose.opacity < 1) {
		const QTransform device = p.deviceTransform();
		QImage image(QSize(p.device()->width(), p.device()->height()) * p.device()->devicePixelRatio(), QImage::Format_ARGB32_Premultiplied);
		image.fill(Qt::transparent);
		QPainter q(&image);
		q.setRenderHints(p.renderHints());
		q.setTransform(device);
		content(q);
		q.end();
		p.resetTransform();
		p.setClipping(false);
		p.setOpacity(pose.opacity);
		p.drawImage(QRectF(0, 0, p.device()->width(), p.device()->height()), image);
	} else {
		content(p);
	}
	p.restore();
}

} // namespace

void paint(QPainter &p, const Design &design, QSizeF size, ImageCache &images, const Playback *playback)
{
	const Playback pb = playback ? *playback : Playback();
	if (pb.phase == Phase::Out && pb.ms >= design.totalMs(Phase::Out))
		return;
	p.save();
	p.setRenderHints(QPainter::Antialiasing | QPainter::TextAntialiasing | QPainter::SmoothPixmapTransform);
	p.scale(size.width() / kDesignWidth, size.height() / kDesignHeight);
	const QRectF box = boundsOf(design);
	paintPosed(p, poseOf(design.in, design.out, pb, box), box, [&](QPainter &q) {
		for (const Object &o : design.objects)
			paintPosed(q, poseOf(o.in, o.out, pb, boundsOf(o)), boundsOf(o),
				   [&](QPainter &r) { paintObject(r, o, images, playback ? pb.tickerMs : -1); });
	});
	p.restore();
}

QImage render(const Design &design, QSize size)
{
	ImageCache images;
	QImage image(size, QImage::Format_RGBA8888_Premultiplied);
	image.fill(Qt::transparent);
	QPainter p(&image);
	paint(p, design, size, images);
	p.end();
	return image;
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

namespace {

const char *kQuadShader = R"(
uniform float4x4 ViewProj;
uniform texture2d image;
uniform float opacity;

sampler_state linear_clamp {
	Filter   = Linear;
	AddressU = Clamp;
	AddressV = Clamp;
};

struct VertInOut {
	float4 pos : POSITION;
	float2 uv  : TEXCOORD0;
};

VertInOut VSDefault(VertInOut vert_in)
{
	VertInOut vert_out;
	vert_out.pos = mul(float4(vert_in.pos.xyz, 1.0), ViewProj);
	vert_out.uv  = vert_in.uv;
	return vert_out;
}

float4 PSDraw(VertInOut vert_in) : TARGET
{
	return image.Sample(linear_clamp, vert_in.uv) * opacity;
}

technique Draw
{
	pass
	{
		vertex_shader = VSDefault(vert_in);
		pixel_shader  = PSDraw(vert_in);
	}
}
)";

gs_effect_t *createQuadShader()
{
	char *error = nullptr;
	gs_effect_t *e = gs_effect_create(kQuadShader, "goyo_title.effect", &error);
	if (!e)
		blog(LOG_ERROR, "[title] 셰이더를 만들지 못함: %s", error ? error : "");
	bfree(error);
	return e;
}

// 알파를 곱해 둔 그림을 at에 놓되 clip 안만 그린다 (화면 픽셀 좌표). pose는 box를 기준으로
void drawQuad(gs_effect_t *shader, gs_texture_t *texture, QRectF at, QRectF clip, const Pose &pose, QRectF box)
{
	if (pose.reveal < 1)
		clip &= QRectF(box.left(), box.top(), box.width() * pose.reveal, box.height());
	const QRectF r = at & clip;
	if (!shader || !texture || r.isEmpty() || pose.opacity <= 0)
		return;
	const float u0 = float((r.left() - at.left()) / at.width()), u1 = float((r.right() - at.left()) / at.width());
	const float v0 = float((r.top() - at.top()) / at.height()), v1 = float((r.bottom() - at.top()) / at.height());
	const auto map = [&](QPointF p) { return box.center() + (p - box.center()) * pose.scale + QPointF(pose.dx, pose.dy); };
	const QPointF a = map(r.topLeft()), b = map(r.bottomRight());

	const bool previous = gs_framebuffer_srgb_enabled();
	gs_enable_framebuffer_srgb(true);
	gs_blend_state_push();
	gs_blend_function(GS_BLEND_ONE, GS_BLEND_INVSRCALPHA);
	gs_effect_set_texture_srgb(gs_effect_get_param_by_name(shader, "image"), texture);
	gs_effect_set_float(gs_effect_get_param_by_name(shader, "opacity"), float(pose.opacity));
	while (gs_effect_loop(shader, "Draw")) {
		gs_render_start(true);
		const auto vertex = [](double x, double y, float u, float v) {
			gs_texcoord(u, v, 0);
			gs_vertex2f(float(x), float(y));
		};
		vertex(a.x(), a.y(), u0, v0);
		vertex(b.x(), a.y(), u1, v0);
		vertex(a.x(), b.y(), u0, v1);
		vertex(b.x(), b.y(), u1, v1);
		gs_render_stop(GS_TRISTRIP);
	}
	gs_blend_state_pop();
	gs_enable_framebuffer_srgb(previous);
}

// 1920x1080 좌표의 움직임을 화면 픽셀로
Pose scaled(Pose pose, double sx, double sy)
{
	pose.dx *= sx;
	pose.dy *= sy;
	return pose;
}

QRectF scaled(QRectF r, double sx, double sy)
{
	return QRectF(r.x() * sx, r.y() * sy, r.width() * sx, r.height() * sy);
}

// 한 번 그려 둔 그림. 그림은 작업 스레드가 만들고 텍스처는 렌더 스레드가 처음 쓸 때 올린다
struct Piece {
	struct Tile {
		QImage image;
		QRectF at; // 화면 픽셀 (흐르는 글자는 strip 안에서)
		gs_texture_t *texture = nullptr;
	};
	std::vector<Object> objects; // 같은 내용이면 다시 그리지 않는다 (움직임 설정은 뺌)
	QSize size;
	std::vector<Tile> tiles;
	QSizeF strip;         // 1920x1080 좌표
	double startMs = -1;  // 렌더 스레드: 이 글자가 흐르기 시작한 때

	Piece() = default;
	Piece(const Piece &) = delete;
	~Piece()
	{
		obs_enter_graphics();
		for (Tile &t : tiles)
			gs_texture_destroy(t.texture);
		obs_leave_graphics();
	}
};

// 함께 움직이는 묶음: 움직이지 않는 물체들은 한 장, 움직이거나 흐르는 물체는 따로
struct Part {
	std::shared_ptr<Piece> piece;
	std::optional<Object> moving;
};

bool moves(const Object &o)
{
	return o.in.move != Move::None || o.out.move != Move::None || (o.type == Object::Type::Text && o.scroll != Object::Scroll::None);
}

QImage raster(QRect area, double sx, double sy, const std::function<void(QPainter &)> &content)
{
	QImage image(area.size(), QImage::Format_RGBA8888_Premultiplied);
	image.fill(Qt::transparent);
	QPainter p(&image);
	p.setRenderHints(QPainter::Antialiasing | QPainter::TextAntialiasing | QPainter::SmoothPixmapTransform);
	p.translate(-area.topLeft());
	p.scale(sx, sy);
	content(p);
	p.end();
	image = std::move(image).convertToFormat(QImage::Format_RGBA8888);
	premultiply(image);
	return image;
}

std::shared_ptr<Piece> makePiece(const std::vector<Object> &objects, bool alone, QSize size, ImageCache &images)
{
	auto piece = std::make_shared<Piece>();
	piece->objects = objects;
	piece->size = size;
	const double sx = double(size.width()) / kDesignWidth, sy = double(size.height()) / kDesignHeight;
	const QRect screen(QPoint(0, 0), size);
	const Object &first = objects.front();
	if (alone && first.type == Object::Type::Text && first.scroll != Object::Scroll::None) {
		// 긴 글자는 그림 한 장에 다 들어가지 않으므로 나눠 그린다
		const Object strip = stripOf(first);
		piece->strip = QSizeF(strip.w, strip.h);
		constexpr int kTile = 2048, kMaxTiles = 64;
		const QRect all = scaled(QRectF(0, 0, strip.w, strip.h), sx, sy).toAlignedRect();
		const bool across = first.scroll == Object::Scroll::Left || first.scroll == Object::Scroll::Right;
		const int length = across ? all.width() : all.height();
		for (int at = 0, n = 0; at < length && n < kMaxTiles; at += kTile, ++n) {
			const int l = std::min(kTile, length - at);
			const QRect r = across ? QRect(at, 0, l, all.height()) : QRect(0, at, all.width(), l);
			piece->tiles.push_back({raster(r, sx, sy, [&](QPainter &p) { paintText(p, strip); }), QRectF(r), nullptr});
		}
		return piece;
	}
	// 따로 움직이는 물체는 화면 밖에 있다가 들어올 수도 있으므로 화면보다 조금 넓게
	const QRect area = alone ? scaled(boundsOf(first), sx, sy).toAlignedRect() &
					   screen.adjusted(-size.width(), -size.height(), size.width(), size.height())
				 : screen;
	if (!area.isEmpty())
		piece->tiles.push_back({raster(area, sx, sy,
					       [&](QPainter &p) {
						       for (const Object &o : objects)
							       paintObject(p, o, images, -1);
					       }),
					QRectF(area), nullptr});
	return piece;
}

} // namespace

struct DesignLayer::Impl {
	struct Job {
		Design design;
		QSize size;
	};
	std::mutex mutex;
	std::condition_variable wake, finished;
	std::optional<Job> job;
	std::optional<Job> last;                 // 같은 내용이면 다시 그리지 않는다
	std::optional<std::vector<Part>> ready;  // 다 그렸지만 아직 쓰지 않은 것
	QSize readySize;
	bool busy = false, stop = false;
	// 렌더 스레드
	std::optional<std::vector<Part>> parts;
	QSize size;
	gs_effect_t *shader = nullptr;
	std::thread thread;

	void run()
	{
		ImageCache images;
		std::vector<std::shared_ptr<Piece>> made; // 바로 앞에 그린 것
		std::unique_lock lock(mutex);
		for (;;) {
			wake.wait(lock, [this] { return stop || job; });
			if (stop)
				break;
			const Job j = std::move(*job);
			job.reset();
			busy = true;
			lock.unlock();
			// 더 이상 쓰지 않는 그림 파일은 버린다
			std::erase_if(images, [&](const auto &e) {
				return std::none_of(j.design.objects.begin(), j.design.objects.end(),
						    [&](const Object &o) { return o.file == e.first; });
			});
			std::vector<Part> list = build(j, made, images);
			std::vector<std::shared_ptr<Piece>> next;
			for (const Part &p : list)
				next.push_back(p.piece);
			made = std::move(next); // 텍스처를 지울 수 있으므로 잠그지 않은 채로
			std::optional<std::vector<Part>> unused;
			lock.lock();
			unused = std::move(ready);
			ready = std::move(list);
			readySize = j.size;
			busy = false;
			finished.notify_all();
			if (unused) {
				lock.unlock();
				unused.reset();
				lock.lock();
			}
		}
		lock.unlock();
	}

	static std::vector<Part> build(const Job &j, const std::vector<std::shared_ptr<Piece>> &made, ImageCache &images)
	{
		std::vector<Part> list;
		const auto add = [&](std::vector<Object> objects, std::optional<Object> moving) {
			for (Object &o : objects) {
				o.in = o.out = Motion();
				o.speed = 0;
			}
			for (const auto &m : made)
				if (m->size == j.size && m->objects == objects) {
					list.push_back({m, std::move(moving)});
					return;
				}
			list.push_back({makePiece(objects, moving.has_value(), j.size, images), std::move(moving)});
		};
		std::vector<Object> still;
		for (const Object &o : j.design.objects) {
			if (!moves(o)) {
				still.push_back(o);
				continue;
			}
			if (!still.empty())
				add(std::exchange(still, {}), std::nullopt);
			add({o}, o);
		}
		if (!still.empty())
			add(std::move(still), std::nullopt);
		return list;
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
	obs_enter_graphics();
	gs_effect_destroy(d_->shader);
	obs_leave_graphics();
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

bool DesignLayer::draw(const Playback &playback)
{
	std::optional<std::vector<Part>> next;
	{
		std::lock_guard lock(d_->mutex);
		next = std::exchange(d_->ready, std::nullopt);
		if (next)
			d_->size = d_->readySize;
	}
	if (next)
		std::swap(d_->parts, next); // 앞의 그림은 잠그지 않은 채 여기서 지워진다
	next.reset();
	if (!d_->parts)
		return false;
	if (!d_->shader)
		d_->shader = createQuadShader();
	const double sx = double(d_->size.width()) / kDesignWidth, sy = double(d_->size.height()) / kDesignHeight;
	for (Part &part : *d_->parts) {
		for (Piece::Tile &t : part.piece->tiles)
			if (!t.image.isNull()) {
				const uint8_t *data = t.image.constBits(); // RGBA8888은 줄 사이에 빈 곳이 없다
				t.texture = gs_texture_create(uint32_t(t.image.width()), uint32_t(t.image.height()), GS_RGBA, 1, &data, 0);
				t.image = QImage();
			}
		if (!part.moving) {
			for (const Piece::Tile &t : part.piece->tiles)
				drawQuad(d_->shader, t.texture, t.at, t.at, Pose(), t.at);
			continue;
		}
		const Object &o = *part.moving;
		const QRectF bounds = boundsOf(o);
		const Pose pose = scaled(poseOf(o.in, o.out, playback, bounds), sx, sy);
		if (part.piece->strip.isEmpty()) {
			for (const Piece::Tile &t : part.piece->tiles)
				drawQuad(d_->shader, t.texture, t.at, t.at, pose, scaled(bounds, sx, sy));
			continue;
		}
		// 글자가 바뀌면 그때부터 다시 흐른다 (vMix Ticker의 Replace)
		double &start = part.piece->startMs;
		if (start < 0 || start > playback.tickerMs)
			start = playback.tickerMs < 100 ? 0 : playback.tickerMs;
		const QRectF box = scaled(QRectF(o.x, o.y, o.w, o.h), sx, sy);
		QPointF at = stripAt(o, part.piece->strip, playback.tickerMs - start);
		at = box.topLeft() + QPointF(at.x() * sx, at.y() * sy);
		// 계산 오차로 글자가 흐려지지 않게 픽셀에 맞으면 붙인다
		const auto snap = [](double v) { return std::abs(v - std::round(v)) < 0.02 ? std::round(v) : v; };
		at = QPointF(snap(at.x()), snap(at.y()));
		for (const Piece::Tile &t : part.piece->tiles)
			drawQuad(d_->shader, t.texture, t.at.translated(at), box, pose, box);
	}
	return true;
}

WholeMotion::~WholeMotion()
{
	obs_enter_graphics();
	gs_effect_destroy(shader_);
	gs_texrender_destroy(target_);
	obs_leave_graphics();
}

void WholeMotion::draw(const Motion &in, const Motion &out, const Playback &playback, QRectF box, QSize size,
		       const std::function<void()> &content)
{
	const double sx = double(size.width()) / kDesignWidth, sy = double(size.height()) / kDesignHeight;
	const Pose pose = scaled(poseOf(in, out, playback, box), sx, sy);
	if (pose.still()) {
		content();
		return;
	}
	if (pose.opacity <= 0)
		return;
	if (!shader_)
		shader_ = createQuadShader();
	if (!target_)
		target_ = gs_texrender_create(GS_RGBA, GS_ZS_NONE);
	gs_texrender_reset(target_);
	if (!gs_texrender_begin(target_, uint32_t(size.width()), uint32_t(size.height())))
		return;
	vec4 clear;
	vec4_zero(&clear);
	gs_clear(GS_CLEAR_COLOR, &clear, 0.0f, 0);
	gs_ortho(0.0f, float(size.width()), 0.0f, float(size.height()), -100.0f, 100.0f);
	const bool linear = gs_set_linear_srgb(true);
	gs_blend_state_push();
	gs_blend_function_separate(GS_BLEND_SRCALPHA, GS_BLEND_INVSRCALPHA, GS_BLEND_ONE, GS_BLEND_INVSRCALPHA);
	content();
	gs_blend_state_pop();
	gs_set_linear_srgb(linear);
	gs_texrender_end(target_);
	const QRectF screen(QPointF(0, 0), QSizeF(size));
	drawQuad(shader_, gs_texrender_get_texture(target_), screen, screen, pose, scaled(box, sx, sy));
}

int totalMs(obs_source_t *title, Phase phase)
{
	OBSDataAutoRelease s = obs_source_get_settings(title);
	return isCustom(s) ? designOf(s).totalMs(phase) : motionOf(s, phase).totalMs();
}

void play(obs_source_t *title, Phase phase)
{
	if (phase == Phase::Out && totalMs(title, phase) <= 0)
		return; // 사라지는 움직임이 없다
	calldata_t cd = {};
	calldata_set_int(&cd, "phase", int(phase));
	proc_handler_call(obs_source_get_proc_handler(title), "goyo_title_play", &cd);
	calldata_free(&cd);
}

bool enter(obs_source_t *source, bool animate)
{
	if (!source || strcmp(obs_source_get_unversioned_id(source), kSourceId) != 0)
		return false;
	const bool moving = animate && totalMs(source, Phase::In) > 0;
	play(source, moving ? Phase::In : Phase::Rest);
	return moving;
}

} // namespace goyo::core::titles
