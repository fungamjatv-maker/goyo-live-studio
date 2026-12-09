// SPDX-License-Identifier: GPL-2.0-or-later
#include "ui/PictureTest.h"

#include "core/MultiView.h"
#include "core/ObsCore.h"
#include "core/Input.h"
#include "core/NdiInput.h"
#include "core/Overlays.h"
#include "core/Studio.h"
#include "core/TitleDesign.h"
#include "core/TitlePresets.h"
#include "core/Transitions.h"
#include "ui/InputTile.h"
#include "ui/MultiViewEdit.h"
#include "ui/OutputDialogs.h"
#include "ui/ProjectorWindow.h"
#include "ui/TitleEditor.h"

#include <util/platform.h>

#include <QApplication>
#include <QComboBox>
#include <QDir>
#include <QEventLoop>
#include <QImage>
#include <QLineEdit>
#include <QListWidget>
#include <QMouseEvent>
#include <QPainter>
#include <QPushButton>
#include <QTimer>

#include <atomic>
#include <cmath>
#include <cstdlib>

namespace goyo::ui {

namespace {

using core::Input;
using core::Look;
using core::Placement;

constexpr int W = 320, H = 180;

void wait(int ms)
{
	QEventLoop loop;
	QTimer::singleShot(ms, &loop, &QEventLoop::quit);
	loop.exec();
}

QImage shot(obs_source_t *source)
{
	const auto px = core::picture::grab(source, W, H);
	return px.empty() ? QImage() : QImage(px.data(), W, H, W * 4, QImage::Format_RGBA8888).copy();
}

QImage output()
{
	// 출력 전체 (오버레이 포함): 채널을 아래에서 위로 겹친다
	QImage out(W, H, QImage::Format_RGBA8888);
	out.fill(Qt::black);
	QPainter p(&out);
	for (uint32_t ch = 0; ch <= core::Overlays::kCount; ++ch) {
		OBSSourceAutoRelease s = obs_get_output_source(ch);
		if (s)
			p.drawImage(0, 0, shot(s));
	}
	return out;
}

QImage picture(int n, const QColor &bg)
{
	QImage im(1920, 1080, QImage::Format_ARGB32);
	im.fill(bg);
	QPainter p(&im);
	p.setPen(Qt::white);
	QFont f = p.font();
	f.setPixelSize(500);
	f.setBold(true);
	p.setFont(f);
	p.drawText(im.rect(), Qt::AlignCenter, QString::number(n));
	p.setPen(QPen(Qt::yellow, 30));
	p.drawRect(im.rect().adjusted(15, 15, -15, -15));
	return im;
}

} // namespace

void runPictureTest(core::Studio &studio, const QString &folder)
{
	QDir().mkpath(folder);
	int failed = 0;
	const auto check = [&](const char *name, const QColor &got, const QColor &want, int tolerance = 6) {
		const bool ok = std::abs(got.red() - want.red()) <= tolerance && std::abs(got.green() - want.green()) <= tolerance &&
				std::abs(got.blue() - want.blue()) <= tolerance && std::abs(got.alpha() - want.alpha()) <= tolerance;
		failed += !ok;
		blog(LOG_INFO, "[test] %s %s: %d,%d,%d,%d (기대 %d,%d,%d,%d)", ok ? "통과" : "실패", name, got.red(), got.green(),
		     got.blue(), got.alpha(), want.red(), want.green(), want.blue(), want.alpha());
	};
	const auto truth = [&](const char *name, bool ok) {
		failed += !ok;
		blog(LOG_INFO, "[test] %s %s", ok ? "통과" : "실패", name);
		return ok;
	};
	const auto image = [&](const char *name, const QImage &im) {
		const QString file = QDir(folder).filePath(QStringLiteral("%1.png").arg(QString::fromUtf8(name)));
		im.save(file);
		OBSDataAutoRelease s = obs_data_create();
		obs_data_set_string(s, "file", file.toUtf8().constData());
		return studio.createInput(Input::Kind::Image, name, s);
	};
	studio.clear();
	QImage flat(1920, 1080, QImage::Format_ARGB32);
	flat.fill(QColor(100, 150, 200));
	Input *colour = image("flat", flat);
	QImage green(1920, 1080, QImage::Format_ARGB32);
	green.fill(QColor(20, 200, 40));
	{
		QPainter p(&green);
		p.fillRect(660, 240, 600, 600, QColor(200, 120, 90));
	}
	Input *screen = image("green", green);
	Input *one = image("one", picture(1, QColor(170, 30, 30)));
	Input *two = image("two", picture(2, QColor(30, 60, 170)));
	wait(700);

	const QPoint mid(W / 2, H / 2), corner(10, 10);
	const auto at = [&](Input *in, QPoint p) { return shot(in->source()).pixelColor(p); };
	const auto look = [&](Input *in, const std::function<void(Look &)> &f) {
		Look l;
		f(l);
		studio.setInputLook(in, l);
		wait(80);
	};
	// ---- 색
	check("원본 그대로", at(colour, mid), QColor(100, 150, 200), 2);
	look(colour, [](Look &l) { l.red = 50; l.blue = -50; });
	check("Red +50 · Blue -50", at(colour, mid), QColor(150, 150, 150));
	look(colour, [](Look &l) { l.saturation = 0; });
	{
		const QColor g = at(colour, mid);
		truth("Saturation 0 = 회색", std::abs(g.red() - g.green()) < 3 && std::abs(g.green() - g.blue()) < 3 && g.red() > 120 && g.red() < 170);
	}
	look(colour, [](Look &l) { l.blackStretch = 50; l.whiteStretch = 205; });
	check("Black 50 · White 205", at(colour, mid), QColor(82, 165, 247));
	look(colour, [](Look &l) { l.alpha = 128; });
	truth("Alpha 128", std::abs(at(colour, mid).alpha() - 128) < 4);
	look(colour, [](Look &l) { l.gain[3] = 0.5f; });
	check("Gain 0.5", at(colour, mid), QColor(50, 75, 100));
	look(colour, [](Look &l) { l.hue = 120; });
	truth("Hue 120이면 색이 돌아감", at(colour, mid).blue() < at(colour, mid).red() || at(colour, mid).blue() < at(colour, mid).green());
	look(colour, [](Look &) {});
	check("되돌리면 원본", at(colour, mid), QColor(100, 150, 200), 2);

	// ---- 키
	look(screen, [](Look &l) {
		l.keyOn = true;
		l.keyColour = 0x14C828;
		std::fill(std::begin(l.keyTolerance), std::end(l.keyTolerance), 40.0f);
	});
	shot(screen->source()).save(QDir(folder).filePath(QStringLiteral("out-key.png")));
	truth("초록 배경은 투명", at(screen, corner).alpha() < 5);
	check("앞 물체는 그대로", at(screen, mid), QColor(200, 120, 90));
	{
		const uint32_t c = core::picture::pickColour(screen->rawSource(), 0.02, 0.02);
		check("스포이트", QColor::fromRgb(c), QColor(20, 200, 40), 3);
	}

	// ---- 효과
	look(one, [](Look &l) {
		core::Effect e;
		e.type = core::Effect::Type::Blur;
		e.strength = 0.8f;
		e.crop[2] = 0.5f;
		l.effects.push_back(e);
	});
	shot(one->source()).save(QDir(folder).filePath(QStringLiteral("out-blur-left.png")));
	QImage mask(1920, 1080, QImage::Format_ARGB32);
	mask.fill(Qt::transparent);
	{
		QPainter p(&mask);
		p.setBrush(Qt::red);
		p.drawEllipse(QPoint(960, 540), 500, 500);
		p.end();
		mask.save(QDir(folder).filePath(QStringLiteral("mask.png")));
	}
	look(one, [&](Look &l) {
		core::Effect e;
		e.type = core::Effect::Type::Mask;
		e.strength = 1;
		e.file = QDir(folder).filePath(QStringLiteral("mask.png")).toStdString();
		l.effects.push_back(e);
	});
	wait(300);
	truth("마스크 밖은 투명", at(one, corner).alpha() < 5);
	truth("마스크 안은 보임", at(one, mid).alpha() > 250);
	{
		QFile f(QDir(folder).filePath(QStringLiteral("swap.cube"))); // 빨강과 파랑을 바꾸는 LUT
		if (f.open(QIODevice::WriteOnly)) {
			f.write("LUT_3D_SIZE 2\n");
			for (int b = 0; b < 2; ++b)
				for (int g = 0; g < 2; ++g)
					for (int r = 0; r < 2; ++r)
						f.write(QStringLiteral("%1 %2 %3\n").arg(b).arg(g).arg(r).toUtf8());
		}
	}
	look(colour, [&](Look &l) {
		core::Effect e;
		e.type = core::Effect::Type::Lut;
		e.strength = 1;
		e.file = QDir(folder).filePath(QStringLiteral("swap.cube")).toStdString();
		l.effects.push_back(e);
	});
	wait(300);
	check("LUT (빨강 ↔ 파랑)", at(colour, mid), QColor(200, 150, 100));
	look(colour, [](Look &) {});
	look(one, [](Look &) {});
	look(screen, [](Look &) {});

	// ---- 위치 · 레이어
	Placement p;
	p.zoom = 0.5f;
	p.panX = 0.5f;
	p.panY = 0.5f;
	studio.setInputPosition(colour, p);
	wait(100);
	truth("오른쪽 위로 옮김: 왼쪽 아래는 빔", at(colour, QPoint(40, 140)).alpha() < 5);
	check("오른쪽 위에 보임", at(colour, QPoint(240, 45)), QColor(100, 150, 200), 3);
	studio.setInputPosition(colour, Placement());
	core::Layer l;
	l.input = one;
	l.place.zoom = 0.4f;
	l.place.panX = -0.5f;
	l.border.thickness = 20;
	l.border.colour = 0xFFFFFF;
	l.border.radius = 0.2f;
	truth("레이어 1에 넣기", studio.setInputLayer(colour, 0, l));
	l.input = two;
	l.place.panX = 0.5f;
	l.place.rotate = 20;
	studio.setInputLayer(colour, 1, l);
	core::Layer loop;
	loop.input = colour;
	truth("서로 물리는 레이어는 거절", !studio.setInputLayer(one, 0, loop));
	wait(150);
	shot(colour->source()).save(QDir(folder).filePath(QStringLiteral("out-layers.png")));

	// ---- 전환: 효과마다 30% · 70%
	core::Switcher &sw = studio.switcher();
	const auto menu = core::transitions::menu(false, false);
	QImage sheet(5 * (W + 4), int((menu.size() * 2 + 4) / 5) * (H + 24), QImage::Format_RGB32);
	sheet.fill(QColor(40, 40, 40));
	QPainter sp(&sheet);
	sp.setPen(Qt::white);
	int cell = 0;
	const auto add = [&](const QString &name, const QImage &im) {
		const QPoint o((cell % 5) * (W + 4), (cell / 5) * (H + 24));
		sp.drawImage(o, im);
		sp.drawText(o + QPoint(6, H + 17), name);
		++cell;
	};
	for (core::TransitionEffect e : menu) {
		const bool merge = e == core::TransitionEffect::Merge;
		sw.restore(one, merge ? colour : two);
		sw.setSlot(0, {e, 500});
		for (float t : {0.3f, 0.7f}) {
			sw.setManualPosition(t);
			wait(350); // T-bar는 부드럽게 따라온다
			add(QStringLiteral("%1 %2").arg(QString::fromUtf8(core::transitions::label(e))).arg(double(t)), output());
		}
		sw.setManualPosition(1.0f);
		sw.releaseManual();
		for (int i = 0; i < 40 && sw.isTransitioning(); ++i)
			wait(50);
		truth(core::transitions::label(e), !sw.isTransitioning() && sw.program() == (merge ? colour : two));
	}
	sp.end();
	sheet.save(QDir(folder).filePath(QStringLiteral("out-transitions.png")));

	// 단추로 (시간만큼 걸려 끝나는지)
	sw.restore(one, two);
	sw.setSlot(1, {core::TransitionEffect::CubeZoom, 600});
	sw.runSlot(1);
	wait(300);
	truth("단추 전환: 중간에는 진행 중", sw.isTransitioning());
	wait(600);
	truth("단추 전환: 끝나면 출력", !sw.isTransitioning() && sw.program() == two && sw.preview() == one);
	check("출력 화면 = 2", output().pixelColor(30, 90), QColor(30, 60, 170));

	// ---- 오버레이
	core::Overlays &ov = studio.overlays();
	core::Overlays::Settings os;
	os.pip = true;
	os.place.zoom = 0.3f;
	os.place.panX = 0.6f;
	os.place.panY = 0.6f;
	os.border.thickness = 12;
	os.effect = core::TransitionEffect::Zoom;
	os.effectMs = 300;
	os.durationMs = 1200;
	ov.setSettings(0, os);
	ov.show(0, one);
	wait(600);
	{
		const QImage im = output();
		im.save(QDir(folder).filePath(QStringLiteral("out-overlay.png")));
		check("PiP 안쪽 = 1번 입력", im.pixelColor(225, 50), QColor(170, 30, 30), 10);
		check("PiP 바깥 = 출력", im.pixelColor(30, 150), QColor(30, 60, 170));
	}
	wait(1300);
	truth("1.2초 뒤 저절로 내림", ov.input(0) == nullptr);
	os.pip = false;
	os.alpha = 128;
	os.durationMs = 0;
	os.effect = core::TransitionEffect::Cut;
	ov.setSettings(1, os);
	ov.show(1, one);
	wait(150);
	{
		const QColor c = output().pixelColor(30, 90);
		truth("Alpha 128 오버레이는 반쯤 비침", c.red() > 70 && c.red() < 140 && c.blue() > 70 && c.blue() < 140);
	}
	ov.hide(1);

	// ---- 가상 입력 · 저장하고 다시 열기
	Input *v = studio.createVirtual(colour);
	wait(150);
	truth("가상 입력", v && shot(v->source()).pixelColor(5, 5).alpha() > 250);
	const std::string file = QDir(folder).filePath(QStringLiteral("test.goyo")).toStdString();
	std::string error;
	const core::Layer before = colour->layer(1);
	truth("저장", studio.saveProject(file, error));
	truth("다시 열기", studio.loadProject(file, error));
	wait(500);
	Input *again = studio.inputByNumber(1);
	truth("레이어가 그대로", again && again->layer(1).place == before.place && again->layer(1).border == before.border &&
					   again->layer(1).input == studio.inputByNumber(4));
	truth("전환 단추가 그대로", sw.slot(1).effect == core::TransitionEffect::CubeZoom && sw.slot(1).ms == 600);
	truth("오버레이 설정이 그대로", ov.settings(0).pip && ov.settings(0).durationMs == 1200);
	// ---- 그림 묶음(알파) · 목록 · Output 입력 · Stinger
	studio.clear();
	const QString seq = QDir(folder).filePath(QStringLiteral("seq"));
	QDir().mkpath(seq);
	for (int i = 0; i < 30; ++i) {
		QImage im(960, 540, QImage::Format_ARGB32);
		im.fill(Qt::transparent);
		QPainter p(&im);
		// 왼쪽부터 덮었다가 오른쪽으로 빠진다 (10~20번 그림은 화면 전체)
		const int from = i < 20 ? 0 : (i - 20) * 96, to = i < 10 ? (i + 1) * 96 : 960;
		p.fillRect(from, 0, to - from, 540, QColor(240, 200, 20));
		p.end();
		im.save(QStringLiteral("%1/wipe_%2.png").arg(seq).arg(i, 4, 10, QLatin1Char('0')));
	}
	OBSDataAutoRelease ss = core::Input::defaultSettings(Input::Kind::Media);
	obs_data_set_string(ss, "local_file", (seq + QStringLiteral("/wipe_%04d.png")).toUtf8().constData());
	obs_data_set_string(ss, "ffmpeg_options", "framerate=30 start_number=0");
	obs_data_set_bool(ss, "looping", false);
	Input *stinger = studio.createInput(Input::Kind::Media, "stinger", ss);
	one = image("one", picture(1, QColor(170, 30, 30)));
	two = image("two", picture(2, QColor(30, 60, 170)));
	wait(800);
	truth("그림 묶음의 길이 1초", std::llabs(stinger->mediaDurationMs() - 1000) < 60);
	{
		const QImage im = shot(stinger->source());
		const QColor left = im.pixelColor(10, 90), right = im.pixelColor(300, 90);
		if (!truth("그림 묶음: 왼쪽은 색, 오른쪽은 투명", left.red() > 200 && right.alpha() < 5))
			blog(LOG_INFO, "[test]   왼쪽 %d,%d,%d,%d · 오른쪽 %d,%d,%d,%d · 재생 %lld ms", left.red(), left.green(), left.blue(),
			     left.alpha(), right.red(), right.green(), right.blue(), right.alpha(),
			     (long long)stinger->mediaTimeMs());
	}
	studio.setStinger(0, stinger, 500);
	sw.restore(one, two);
	truth("Stinger 1 사용 가능", sw.isEffectAvailable(core::TransitionEffect::Stinger1) &&
					    !sw.isEffectAvailable(core::TransitionEffect::Stinger2));
	sw.setSlot(2, {core::TransitionEffect::Stinger1, 500});
	wait(500);
	sw.runSlot(2);
	wait(500);
	output().save(QDir(folder).filePath(QStringLiteral("out-stinger.png")));
	check("Stinger 가운데: 화면 전체가 덮임", output().pixelColor(160, 90), QColor(240, 200, 20), 12);
	for (int i = 0; i < 40 && sw.isTransitioning(); ++i)
		wait(50);
	truth("Stinger 끝", !sw.isTransitioning() && sw.program() == two);
	check("Stinger 뒤 = 2", output().pixelColor(30, 90), QColor(30, 60, 170));

	OBSDataAutoRelease vs = core::Input::defaultSettings(Input::Kind::Virtual);
	obs_data_set_string(vs, "mode", "output");
	Input *out = studio.createInput(Input::Kind::Virtual, "Output", vs);
	wait(200);
	check("Output 입력 = 출력 화면", shot(out->source()).pixelColor(30, 90), QColor(30, 60, 170));

	Input *list = studio.createInput(Input::Kind::List, "List", nullptr);
	// 그림 묶음 1.2초짜리 두 개 (경로 글자만 다름)
	const std::string a = (seq + QStringLiteral("/wipe_%04d.png")).toStdString(), b = (seq + QStringLiteral("/./wipe_%04d.png")).toStdString();
	list->setListFiles({a, b});
	sw.sendToProgram(list, core::TransitionEffect::Cut);
	wait(600);
	truth("목록: 첫 파일", list->listIndex() == 0 && list->listFiles().size() == 2);
	wait(1000);
	truth("목록: 끝나면 저절로 다음 파일", list->listIndex() == 1);
	list->setPaused(true);
	list->setLooping(false);
	truth("목록: 반복을 끄면 끝에서 멈춤", !list->stepItem(1));
	list->setLooping(true);
	truth("목록: 반복이면 처음으로", list->stepItem(1) && list->listIndex() == 0);

	// ---- 자막의 움직임 (D-077)
	studio.clear();
	namespace titles = core::titles;
	one = image("one", picture(1, QColor(170, 30, 30)));
	two = image("two", picture(2, QColor(30, 60, 170)));
	const auto title = [&](const titles::Design &d) {
		OBSDataAutoRelease s = titles::designSettings(d);
		return studio.createInput(Input::Kind::Template, d.name, s);
	};
	titles::Object box;
	box.type = titles::Object::Type::Box;
	box.key = "box";
	box.x = 960, box.y = 480, box.w = 360, box.h = 240, box.color = 0xFF14C828; // 초록 (화면 160~220, 80~120)
	titles::Design sliding{"slide", {box}, {titles::Move::Left, 600, 0}, {titles::Move::Fade, 600, 0}};
	Input *slide = title(sliding);
	sw.restore(one, two);
	wait(500);
	const QPoint place(200, 110);
	const QColor red(170, 30, 30), boxColour(40, 200, 20);
	check("움직임 없는 때: 자막이 보임", at(slide, place), boxColour);
	ov.show(0, slide);
	wait(60);
	check("In 처음: 제자리에 없음", output().pixelColor(place), red, 12);
	wait(800);
	check("In 끝: 제자리", output().pixelColor(place), boxColour, 12);
	ov.hide(0);
	truth("Out: 바로 내린 것으로 봄", !ov.input(0));
	wait(300);
	{
		const QColor c = shot(slide->source()).pixelColor(place);
		truth("Out 가운데: 흐려지는 중", c.alpha() > 60 && c.alpha() < 200);
		output().save(QDir(folder).filePath(QStringLiteral("title-out.png")));
	}
	wait(800);
	check("Out 뒤: 출력에 없음", output().pixelColor(place), red, 12);
	check("Out 뒤: 자막은 다시 보이는 상태", at(slide, place), boxColour);
	ov.show(0, slide);
	wait(800);
	ov.hide(0);
	wait(100);
	ov.show(0, slide);
	wait(1000);
	check("Out 도중에 다시 올림", output().pixelColor(place), boxColour, 12);
	sw.setPreview(slide);
	ov.hide(0, false);
	sw.cut();
	wait(60);
	truth("출력으로 Cut: In 시작", output().pixelColor(place).green() < 100);
	wait(800);
	check("출력으로 Cut: In 끝", output().pixelColor(place), boxColour, 12);
	sw.restore(one, two);
	// 물체마다 다른 움직임과 늦추기
	titles::Object late = box;
	late.key = "late", late.x = 0, late.y = 0, late.color = 0xFFFFFFFF;
	late.in = {titles::Move::Wipe, 300, 700};
	Input *objects = title({"objects", {box, late}, {}, {}});
	wait(400);
	ov.show(1, objects);
	wait(350);
	check("물체 In: 움직임 없는 물체는 바로", output().pixelColor(place), boxColour, 12);
	truth("물체 In: 늦춘 물체는 아직", output().pixelColor(30, 20) != QColor(255, 255, 255));
	wait(900);
	check("물체 In: 끝", output().pixelColor(30, 20), QColor(255, 255, 255), 12);
	ov.hide(1);
	// 기본 템플릿
	OBSDataAutoRelease bs = titles::defaultSettings("lower_third");
	titles::setMotion(bs, titles::Phase::In, {titles::Move::Bottom, 600, 0});
	titles::setMotion(bs, titles::Phase::Out, {titles::Move::Zoom, 600, 0});
	Input *lower = studio.createInput(Input::Kind::Template, "lower", bs);
	wait(500);
	const QImage still = shot(lower->source());
	const auto solid = [](const QImage &im) {
		int n = 0;
		for (int y = 0; y < im.height(); ++y)
			for (int x = 0; x < im.width(); ++x)
				n += im.pixelColor(x, y).alpha() > 200;
		return n;
	};
	ov.show(0, lower);
	wait(30);
	truth("기본 템플릿 In 처음: 화면 밖", solid(shot(lower->source())) < solid(still) / 2);
	wait(250);
	output().save(QDir(folder).filePath(QStringLiteral("title-in.png")));
	wait(800);
	truth("기본 템플릿 In 끝 = 원래 그림", shot(lower->source()) == still && solid(still) > 500);
	ov.hide(0);
	wait(100);
	studio.removeInput(lower); // 사라지는 도중에 지워도 된다
	wait(200);
	check("사라지는 도중에 지움", output().pixelColor(80, 160), red, 12);
	// 흐르는 글자: speed 4 = 1초에 120 픽셀 (320 폭에서 20)
	titles::Object words;
	words.key = "t", words.text = "I", words.x = 0, words.y = 0, words.w = 1920, words.h = 200, words.size = 120;
	words.scroll = titles::Object::Scroll::Left, words.speed = 20;
	Input *ticker = title({"ticker", {words}, {}, {}});
	wait(500);
	ov.show(0, ticker, false);
	const auto left = [&]() {
		const QImage im = shot(ticker->source());
		for (int x = 0; x < im.width(); ++x)
			for (int y = 0; y < 30; ++y)
				if (im.pixelColor(x, y).alpha() > 100)
					return x;
		return -1;
	};
	wait(500);
	const int x1 = left();
	const uint64_t t1 = os_gettime_ns();
	wait(1000);
	const int x2 = left();
	const double moved = (x1 - x2) / (double(os_gettime_ns() - t1) / 1e9);
	blog(LOG_INFO, "[test] 흐르는 글자 %d → %d, 1초에 %.1f (기대 100)", x1, x2, moved);
	truth("흐르는 글자의 빠르기", x1 > 0 && x2 > 0 && std::abs(moved - 100) < 8);
	// 카운트다운과 트리거
	Input *clock = title(titles::presets().back().design);
	{
		OBSDataAutoRelease s = clock->settings();
		core::Countdown::Settings c = core::Countdown::Settings::load(s);
		truth("카운트다운: 시간 글자를 고름", c.key == "time" && c.text(0) == "05:00");
		c.durationMs = 7230000;
		truth("카운트다운: mm:ss는 시간을 분에 더함", c.text(0) == "120:30");
		c.reverse = true, c.stopMs = 5000;
		truth("카운트다운: Reverse는 올려 셈", c.text(0) == "00:05" && c.text(61500) == "01:06");
		c = core::Countdown::Settings();
		c.key = "time", c.durationMs = 2000;
		OBSDataAutoRelease change = obs_data_create();
		c.save(change);
		clock->updateSettings(change);
	}
	const auto timeText = [&]() {
		OBSDataAutoRelease s = clock->settings();
		return titles::fieldText(s, "time");
	};
	core::Triggers::Trigger done;
	done.event = core::Triggers::Event::CountdownCompleted;
	done.step = {core::Macros::Action::Program, two, int(core::TransitionEffect::Cut)};
	studio.setInputTriggers(clock, {done});
	studio.countdown().start(clock);
	truth("카운트다운 시작", timeText() == "00:02" && studio.countdown().isRunning(clock));
	wait(1300);
	truth("카운트다운 1초 뒤", timeText() == "00:01" && sw.program() == one);
	studio.countdown().pause(clock);
	wait(1000);
	truth("카운트다운 일시정지", timeText() == "00:01" && !studio.countdown().isRunning(clock));
	studio.countdown().pause(clock);
	wait(1000);
	truth("카운트다운 끝과 트리거", timeText() == "00:00" && !studio.countdown().isRunning(clock) && sw.program() == two);
	studio.countdown().stop(clock);
	truth("카운트다운 정지 = 처음 시간", timeText() == "00:02");
	studio.countdown().start(clock);
	studio.removeInput(clock);
	wait(200);
	// 자막 글자 묶음 (D-078)
	{
		const std::vector<titles::Field> f = {{"name", "Name", ""}, {"role", "Description", ""}};
		const std::vector<titles::TextPreset> list = {{{"name", "홍길동"}, {"role", "가수, \"작곡가\""}}, {{"name", "두 줄\n이름"}, {"role", ""}}};
		const std::string csv = titles::presetsToCsv(list, f);
		truth("CSV 내보냈다 불러오면 그대로", titles::presetsFromCsv(csv, f) == list);
		truth("CSV 이름 줄의 순서가 달라도 맞춤",
		      titles::presetsFromCsv("description;Name\r\nb;a\r\n;\r\n", f) == std::vector<titles::TextPreset>{{{"name", "a"}, {"role", "b"}}});
		truth("CSV 이름 줄이 없으면 차례로",
		      titles::presetsFromCsv("a,b\nc", f) == std::vector<titles::TextPreset>{{{"name", "a"}, {"role", "b"}}, {{"name", "c"}, {"role", ""}}});
		truth("한국어 엑셀의 CSV (CP949)",
		      titles::presetsFromCsv("\xc8""\xab""\xb1""\xe6""\xb5""\xbf"",""\xb0""\xa1""\xbc""\xf6""\n", f) == std::vector<titles::TextPreset>{{{"name", "홍길동"}, {"role", "가수"}}});
		truth("빈 CSV", titles::presetsFromCsv("", f).empty() && titles::presetsFromCsv("\xEF\xBB\xBF", f).empty());

		OBSDataAutoRelease s = titles::defaultSettings("name_caption");
		titles::setTextPresets(s, list);
		Input *guest = studio.createInput(Input::Kind::Template, "guest", s);
		const auto text = [](Input *in, const char *key) {
			OBSDataAutoRelease d = in->settings();
			return titles::fieldText(d, key);
		};
		wait(300);
		const QImage before = shot(guest->source());
		truth("글자 묶음: 없는 번호", !studio.selectTitlePreset(guest, 2) && !studio.selectTitlePreset(guest, -1) && !studio.stepTitlePreset(one, 1));
		studio.macros().runSteps("test", {{core::Macros::Action::PresetSelect, guest, 2}});
		truth("글자 묶음: 번호로 고르기", text(guest, "name") == "두 줄\n이름" && text(guest, "role").empty());
		studio.stepTitlePreset(guest, 1);
		truth("글자 묶음: 다음 (끝에서 처음으로)", text(guest, "name") == "홍길동");
		wait(300);
		truth("글자 묶음: 화면이 바뀜", shot(guest->source()) != before);

		const std::string file = QDir(folder).filePath(QStringLiteral("presets.goyo")).toStdString();
		std::string error;
		truth("글자 묶음: 저장", studio.saveProject(file, error) && studio.loadProject(file, error));
		guest = studio.inputs().back().get();
		{
			OBSDataAutoRelease d = guest->settings();
			truth("글자 묶음: 다시 열면 그대로", titles::textPresets(d) == list && titles::currentPreset(d) == 0);
		}
		// 편집 창
		auto *editor = new TitleEditor(studio, guest);
		editor->show();
		auto *presets = editor->findChild<QListWidget *>(QStringLiteral("PresetList"));
		const auto press = [&](const char *label) {
			for (QPushButton *b : editor->findChildren<QPushButton *>())
				if (b->text() == QString::fromUtf8(label))
					b->click();
		};
		const auto names = [&]() {
			OBSDataAutoRelease d = guest->settings();
			QStringList out;
			for (const titles::TextPreset &p : titles::textPresets(d))
				out << QString::fromStdString(p.at("name"));
			return out.join(QLatin1Char('|'));
		};
		truth("편집 창: 목록과 고른 줄", presets->count() == 2 && presets->currentRow() == 0);
		editor->findChildren<QLineEdit *>().front()->setText(QStringLiteral("새 이름"));
		press("+");
		truth("편집 창: +", names() == QStringLiteral("홍길동|두 줄\n이름|새 이름") && presets->currentRow() == 2);
		presets->setCurrentRow(0);
		truth("편집 창: 고르면 글자가 바뀜", text(guest, "name") == "홍길동" &&
							    editor->findChildren<QLineEdit *>().front()->text() == QStringLiteral("홍길동"));
		editor->findChildren<QLineEdit *>().front()->setText(QStringLiteral("고친 이름"));
		press("Update");
		presets->model()->moveRow({}, 0, {}, 3);
		wait(50);
		truth("편집 창: Update와 순서", names() == QStringLiteral("두 줄\n이름|새 이름|고친 이름") && presets->currentRow() == 2);
		press("−");
		truth("편집 창: −는 글자를 그대로 둠", names() == QStringLiteral("두 줄\n이름|새 이름") && text(guest, "name") == "고친 이름");
		editor->reject();
		delete editor;
		truth("편집 창: Cancel", names() == QStringLiteral("홍길동|두 줄\n이름") && text(guest, "name") == "홍길동");
	}
	// ---- MultiView (D-079) ----
	{
		namespace mv = core::multiview;
		studio.clear();
		const QColor colours[4] = {QColor(200, 40, 40), QColor(40, 60, 200), QColor(40, 180, 60), QColor(180, 170, 40)};
		Input *in[4];
		for (int i = 0; i < 4; ++i) {
			QImage im(1920, 1080, QImage::Format_ARGB32);
			im.fill(colours[i]);
			in[i] = image(("mv" + std::to_string(i + 1)).c_str(), im);
		}
		Input *title = studio.createInput(Input::Kind::Template, "자막");
		studio.switcher().sendToProgram(in[0], core::Switcher::Effect::Cut);
		studio.switcher().setPreview(in[1]);
		wait(700);
		core::MultiView view(studio, 0);
		const core::MultiView::Buses buses = {{{-10, -60}, {-100, -100}, {-3, -3}, {-100, -100}, {-100, -100}}};
		const uint32_t orange = 0xff8c00, dark = 0x006400;
		const auto grab = [&]() {
			view.update(buses, orange, dark);
			view.grab(1280, 720); // 글자를 이 크기로 다시 만들게
			view.update(buses, orange, dark);
			return view.grab(1280, 720);
		};
		const auto near = [](const QColor &a, const QColor &b) {
			return std::abs(a.red() - b.red()) < 7 && std::abs(a.green() - b.green()) < 7 && std::abs(a.blue() - b.blue()) < 7;
		};
		mv::Settings s;
		studio.setMultiView(0, s);
		QImage im = grab();
		im.save(QDir(folder).filePath(QStringLiteral("out-multiview-8.png")));
		check("MultiView: 프리뷰 칸", im.pixelColor(320, 200), colours[1]);
		check("MultiView: 출력 칸", im.pixelColor(960, 200), colours[0]);
		for (int i = 0; i < 4; ++i)
			check("MultiView: 입력 칸", im.pixelColor(160 + 320 * i, 460), colours[i]);
		check("MultiView: 프리뷰 이름 색", im.pixelColor(600, 10), QColor::fromRgb(orange));
		check("MultiView: 출력 이름 색", im.pixelColor(1240, 10), QColor::fromRgb(dark));
		check("MultiView: 빈 칸", im.pixelColor(1120, 640), Qt::black);
		{
			// 출력 칸의 미터: 왼쪽 -10 dB는 주황까지, 오른쪽은 꺼짐
			int lit = 0;
			for (int x = 1200; x < 1280; ++x)
				lit += near(im.pixelColor(x, 340), QColor(0x3d, 0xd1, 0x4a));
			truth("MultiView: 출력 미터는 한쪽만", lit >= 4 && lit <= 16);
		}
		truth("MultiView: 누른 자리의 입력", view.inputAt(0.1, 0.6) == in[0] && view.inputAt(0.9, 0.6) == in[3] && view.inputAt(0.1, 0.9) == title &&
							 !view.inputAt(0.9, 0.9) && !view.inputAt(0.1, 0.1));
		// 종류로 고르기, 아래 이름, 입력만
		s.layout = mv::Layout::Four;
		s.inputsOnly = true;
		s.titleTop = false;
		s.places[0] = {"image", 3};
		s.places[1] = {Input::kindKey(Input::Kind::Title), 1};
		s.places[3] = {"", 4};
		studio.setMultiView(0, s);
		im = grab();
		im.save(QDir(folder).filePath(QStringLiteral("out-multiview-2.png")));
		check("MultiView: 이미지 가운데 셋째", im.pixelColor(320, 150), colours[2]);
		check("MultiView: 넷째 입력", im.pixelColor(960, 500), colours[3]);
		truth("MultiView: 자막 첫째", view.inputAt(0.9, 0.1) == title);
		s.layout = mv::Layout::Legacy;
		s.inputsOnly = false;
		studio.setMultiView(0, s);
		im = grab();
		im.save(QDir(folder).filePath(QStringLiteral("out-multiview-legacy.png")));
		check("MultiView: Legacy 프리뷰 테두리", im.pixelColor(320, 3), QColor::fromRgb(orange));
		check("MultiView: Legacy 출력 테두리", im.pixelColor(960, 3), QColor::fromRgb(dark));
		check("MultiView: Legacy 입력 칸", im.pixelColor(160, 450), colours[2]);
		for (mv::Layout l : {mv::Layout::Sixteen, mv::Layout::Single}) {
			s.layout = l;
			studio.setMultiView(0, s);
			grab().save(QDir(folder).filePath(QStringLiteral("out-multiview-%1.png").arg(mv::slotCount(s))));
		}
		truth("MultiView: 칸 수", mv::slotCount(s) == 1 && mv::cells(mv::Layout::Sixteen, false).size() == 16);
		// 보고 있는 입력 지우기
		core::ExternalOutputs::Settings es = studio.external().settings();
		const core::ExternalOutputs::Settings before = es;
		const auto removing = studio.onInputRemoving;
		studio.onInputRemoving = [&](Input *i) {
			view.dropInput(i);
			removing(i);
		};
		s.layout = mv::Layout::Four;
		s.places[0] = {"", 3};
		studio.setMultiView(0, s);
		grab();
		studio.removeInput(in[2]);
		check("MultiView: 지운 입력의 칸은 바로 비움", view.grab(1280, 720).pixelColor(320, 600), Qt::black);
		check("MultiView: 다음 입력이 그 자리로", grab().pixelColor(320, 600), colours[3]);
		// 저장
		es.fullscreenSource = core::ExternalOutputs::Source::MultiView2;
		studio.external().setSettings(es);
		s.meterBus = 4;
		s.clickSelect = s.inputTitles = true;
		s.places[5] = {"camera", 2};
		studio.setMultiView(1, s);
		const std::string file = QDir(folder).filePath(QStringLiteral("multiview.goyo")).toStdString();
		std::string error;
		truth("MultiView: 저장", studio.saveProject(file, error));
		studio.setMultiView(1, {});
		studio.external().setSettings(before);
		truth("MultiView: 다시 열면 그대로", studio.loadProject(file, error) && studio.multiView(1) == s &&
							   studio.external().settings().fullscreenSource == core::ExternalOutputs::Source::MultiView2);
		studio.external().setSettings(before);
		// Customise Layout 창: 그대로 OK면 같은 값
		truth("MultiView: 설정 창", MultiViewDialog(studio, s).settings() == s);
		studio.onInputRemoving = removing;
		// 창을 띄운 채 프로젝트를 비운다
		{
			ProjectorWindow window(studio, ProjectorWindow::Kind::MultiView2, nullptr);
			window.setAttribute(Qt::WA_DeleteOnClose, false);
			window.multiView()->update(buses, orange, dark);
			wait(300);
			studio.switcher().setPreview(studio.inputs()[2].get());
			const QPointF at(window.width() * 0.75, window.height() * 0.75); // 넷째 칸: 둘째 입력 칸 = 자막 첫째
			QMouseEvent press(QEvent::MouseButtonPress, at, window.mapToGlobal(at), Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
			QApplication::sendEvent(&window, &press);
			truth("MultiView: 누르면 프리뷰로", studio.switcher().preview() && studio.switcher().preview() == window.multiView()->inputAt(0.75, 0.75));
			window.setKind(ProjectorWindow::Kind::Program);
			wait(100);
			window.setKind(ProjectorWindow::Kind::MultiView);
			window.multiView()->update(buses, orange, dark);
			wait(100);
			window.close();
			studio.clear();
		}
	}
	// ---- MultiCorder (D-080) ----
	{
		using Outputs = core::Outputs;
		studio.clear();
		Outputs &out = studio.outputs();
		const Outputs::IsoSettings before = out.isoSettings();
		QImage im(1920, 1080, QImage::Format_ARGB32);
		im.fill(QColor(200, 40, 40));
		Input *a = image("iso1", im), *b = image("iso2", im);
		a->setIso(true);
		b->setIso(true);
		QDir dir(folder);
		QDir(dir.filePath(QStringLiteral("iso"))).removeRecursively();
		dir.mkpath(QStringLiteral("iso/all"));
		dir.mkpath(QStringLiteral("iso/own"));
		Outputs::IsoSettings s;
		s.format = "mkv";
		s.wav = s.output = true;
		truth("MultiCorder: 설정", out.setIsoSettings(s));
		{
			IsoDialog dialog(studio);
			dialog.setFolder({}, dir.filePath(QStringLiteral("iso/all")).toStdString());
			dialog.setFolder({b->number()}, dir.filePath(QStringLiteral("iso/own")).toStdString());
		}
		std::string error;
		const std::string file = dir.filePath(QStringLiteral("iso.goyo")).toStdString();
		truth("MultiCorder: 저장", studio.saveProject(file, error));
		const Outputs::IsoSettings saved = out.isoSettings();
		out.setIsoSettings({});
		truth("MultiCorder: 다시 열면 그대로", studio.loadProject(file, error) && out.isoSettings() == saved && saved.wav && saved.output);
		a = studio.inputs()[0].get();
		b = studio.inputs()[1].get();
		truth("MultiCorder: 입력 폴더", QString::fromStdString(b->isoFolder()).endsWith(QStringLiteral("iso/own")));
		studio.switcher().sendToProgram(a, core::Switcher::Effect::Cut);
		wait(500);
		truth("MultiCorder: 시작", studio.startIsoRecording(error));
		wait(2500);
		truth("MultiCorder: 녹화 중에는 설정을 못 바꿈", !out.setIsoSettings({}));
		studio.removeInput(b); // 녹화 중인 입력 지우기
		wait(1000);
		truth("MultiCorder: 나머지는 계속 녹화", out.isIsoRecording());
		out.stopIso();
		for (int i = 0; i < 50 && out.isoState() != Outputs::State::Idle; ++i)
			wait(100);
		truth("MultiCorder: 멈춤", out.isoState() == Outputs::State::Idle);
		const auto files = [&](const char *sub) {
			int n = 0;
			for (const QFileInfo &f : QDir(dir.filePath(QString::fromUtf8(sub))).entryInfoList(QDir::Files))
				n += f.size() > 10000;
			return n;
		};
		truth("MultiCorder: 입력 1 · Output 파일", files("iso/all") == 4);
		truth("MultiCorder: 지운 입력의 파일", files("iso/own") == 2);
		studio.clear();
		out.setIsoSettings(before);
	}
	// ---- 오디오 버스 A ~ D (D-081) ----
	{
		using Mixer = core::AudioMixer;
		studio.clear();
		Mixer &audio = studio.audio();
		Input *beep = studio.createInput(Input::Kind::SyncTest, "beep"); // 1초마다 -6 dB 1 kHz
		studio.setInputAfv(beep, false);
		studio.setInputVolume(beep, 0.02f); // -34 dB: 스피커로 나가도 작게
		const auto level = [&](int mix) { // 1.2초 동안의 최대값 (mix 5 = 헤드폰)
			std::atomic<float> peak{0.0f};
			const audio_output_callback_t tap = [](void *param, size_t, audio_data *data) {
				auto &p = *static_cast<std::atomic<float> *>(param);
				const auto *s = reinterpret_cast<const float *>(data->data[0]);
				for (uint32_t i = 0; i < data->frames; ++i)
					p = std::max(p.load(), std::fabs(s[i]));
			};
			audio_output_connect(core::BusAudio::audio(), size_t(mix), nullptr, tap, &peak);
			wait(1300);
			audio_output_disconnect(core::BusAudio::audio(), size_t(mix), tap, &peak);
			return peak > 0.0f ? 20.0f * std::log10(peak.load()) : Mixer::kSilenceDb;
		};
		const auto near = [](float a, float b) { return std::abs(a - b) < 0.6f; };
		const int C = 3, D = 4, phones = int(Mixer::kHeadphoneMix);
		wait(1500);
		const float base = level(0);
		truth("버스: MASTER에 소리", near(base, -40.0f));
		studio.setInputBus(beep, Input::BusMaster, false);
		studio.setInputBus(beep, Input::BusD, true);
		wait(300);
		truth("버스: D에만 소리", near(level(D), base));
		truth("버스: MASTER · C는 무음", level(0) < -90.0f && level(C) < -90.0f);
		truth("버스: 헤드폰도 무음", level(phones) < -90.0f);
		studio.setBusToMaster(D, true);
		wait(300);
		truth("버스: D를 MASTER로", near(level(0), base) && near(level(phones), base));
		studio.setBusVolume(D, 0.5f);
		wait(300);
		truth("버스: 버스 페이더 뒤의 소리가 간다", near(level(0), base - 6.0f));
		core::AudioOptions o = beep->audioOptions();
		o.headphones = 0.5f; // 헤드폰이 MASTER를 그대로 쓰지 않는 경우
		studio.setInputAudioOptions(beep, o);
		wait(300);
		truth("버스: 헤드폰을 따로 섞을 때도", near(level(phones), base - 6.0f));
		studio.setInputSolo(beep, true);
		wait(300);
		truth("버스: 솔로 중에는 솔로만", near(level(phones), base - 6.0f));
		studio.setInputSolo(beep, false);
		o.headphones = 1.0f;
		o.busGain[size_t(D)] = 0.25f;
		studio.setInputAudioOptions(beep, o);
		studio.setInputBus(beep, Input::BusC, true);
		wait(300);
		truth("버스: 입력의 버스 믹서", near(level(D), base - 18.0f) && near(level(C), base));
		std::string error;
		const std::string file = QDir(folder).filePath(QStringLiteral("buses.goyo")).toStdString();
		truth("버스: 저장", studio.saveProject(file, error));
		studio.clear();
		truth("버스: 새 프로젝트는 기본값", !audio.busToMaster(D) && audio.busVolume(D) == 1.0f);
		truth("버스: 다시 열면 그대로", studio.loadProject(file, error) && audio.busToMaster(D) && !audio.busToMaster(C) && audio.busVolume(D) == 0.5f &&
						   studio.inputs()[0]->buses() == (Input::BusC | Input::BusD) &&
						   studio.inputs()[0]->audioOptions().busGain[size_t(D)] == 0.25f);
		studio.clear();
	}
	// ---- Mix 입력 (D-083) ----
	{
		using core::Macros;
		using Effect = core::Switcher::Effect;
		studio.clear();
		const QColor red(200, 40, 40), green(40, 170, 60), blue(40, 60, 200), black(0, 0, 0);
		const auto solid = [&](const char *name, const QColor &c) {
			QImage im(1920, 1080, QImage::Format_ARGB32);
			im.fill(c);
			return image(name, im);
		};
		Input *a = solid("mix-red", red), *b = solid("mix-green", green), *c = solid("mix-blue", blue);
		Input *m = studio.createInput(Input::Kind::Mix, "Mix2"), *m3 = studio.createInput(Input::Kind::Mix, "Mix3");
		truth("Mix: 번호는 2부터", studio.mixNumber(m) == 2 && studio.mixNumber(m3) == 3 && studio.mixNumber(a) == 0);
		core::Switcher &mix = *m->mixer();
		studio.switcher().restore(c, nullptr);
		wait(500);
		const auto now = [&](Input *in) { return shot(in->source()).pixelColor(160, 90); };
		const auto finish = [&](Input *in) {
			for (int i = 0; i < 60 && in->mixer()->isTransitioning(); ++i) {
				studio.tick();
				wait(50);
			}
			wait(60);
		};
		mix.sendToProgram(a, Effect::Cut);
		mix.setPreview(b);
		wait(100);
		check("Mix: 출력 고르기", now(m), red);
		check("Mix: 본 출력은 그대로", output().pixelColor(160, 90), blue);
		{
			const QImage im = shot(m->monitorSource());
			im.save(QDir(folder).filePath(QStringLiteral("out-mix-tile.png")));
			check("Mix: 타일 왼쪽 = 프리뷰", im.pixelColor(80, 90), green);
			check("Mix: 타일 오른쪽 = 출력", im.pixelColor(240, 90), red);
			m->setOutputOnly(true);
			check("Mix: Show Output Only", shot(m->monitorSource()).pixelColor(80, 90), red);
			m->setOutputOnly(false);
		}
		mix.cut();
		wait(100);
		check("Mix: Cut", now(m), green);
		truth("Mix: 프리뷰와 출력이 서로 바뀜", mix.program() == b && mix.preview() == a);
		studio.setMixTransition(m, {Effect::Fade, 600});
		mix.runSlot(0);
		wait(300);
		{
			const QColor half = now(m);
			truth("Mix: Fade 가운데는 섞인 색", half.red() > 70 && half.red() < 190 && half.green() > 60 && half.green() < 160);
		}
		finish(m);
		check("Mix: Fade 끝", now(m), red);
		truth("Mix: Fade 뒤 상태", mix.program() == a && mix.preview() == b && !mix.isTransitioning());
		mix.runSlot(0);
		finish(m);
		mix.runSlot(0);
		finish(m);
		check("Mix: 되풀이해도 같음", now(m), red);
		for (Effect e : core::transitions::menu(false, false)) {
			studio.setMixTransition(m, {e, 120});
			mix.runSlot(0);
			finish(m);
			const bool ok = !mix.isTransitioning() && std::abs(now(m).red() - (mix.program() == a ? red : green).red()) < 8;
			if (!ok)
				truth(core::transitions::label(e), false);
		}
		mix.restore(a, b);
		// 타일 단추 · 목록
		{
			InputTile tile(studio, m);
			const int wide = tile.sideWidth();
			const auto combos = tile.findChildren<QComboBox *>();
			QPushButton *cut = nullptr;
			for (QPushButton *button : tile.findChildren<QPushButton *>())
				if (button->text() == QLatin1String("Cut") && button->property("role").toString() == QLatin1String("transition"))
					cut = button;
			truth("Mix 타일: 목록과 단추", wide > 0 && combos.size() == 2 && cut && combos[0]->count() == 4 &&
							     combos[0]->currentText() == QLatin1String("2 mix-green") &&
							     combos[1]->currentText() == QLatin1String("1 mix-red"));
			cut->click();
			tile.refresh();
			truth("Mix 타일: Cut 단추", mix.program() == b && combos[1]->currentText() == QLatin1String("2 mix-green"));
			combos[0]->setCurrentIndex(2);
			emit combos[0]->activated(2);
			combos[1]->setCurrentIndex(0);
			emit combos[1]->activated(0);
			truth("Mix 타일: 목록에서 고르기", mix.preview() == c && mix.program() == a);
			studio.setMixOutputOnly(m, true);
			tile.refresh();
			truth("Mix 타일: Show Output Only", tile.sideWidth() == 0);
			studio.setMixOutputOnly(m, false);
			mix.restore(a, b);
		}
		// 본 출력 · 다른 Mix · 레이어에서 쓰기
		studio.switcher().sendToProgram(m, Effect::Cut);
		wait(100);
		check("Mix: 본 출력에는 섞은 화면만", output().pixelColor(80, 90), red);
		m3->mixer()->sendToProgram(m, Effect::Cut);
		wait(100);
		check("Mix: 다른 Mix 안에", now(m3), red);
		truth("Mix: 서로 물리면 거절", mix.wouldLoop(m3) && !m3->mixer()->wouldLoop(b));
		mix.sendToProgram(m3, Effect::Cut);
		mix.setPreview(m3);
		mix.cut();
		mix.runSlot(0);
		truth("Mix: 물리는 입력은 내보내지 않음", mix.program() == a && !mix.isTransitioning());
		check("Mix: 물리는 입력을 프리뷰에 둬도 그려짐", shot(m->monitorSource()).pixelColor(80, 90), red);
		mix.setPreview(b);
		core::Layer l;
		l.input = m;
		truth("Mix: 보여 주는 입력의 레이어로는 거절", !studio.setInputLayer(a, 0, l));
		truth("Mix: 다른 입력의 레이어로는 가능", studio.setInputLayer(c, 0, l));
		truth("Mix: 그 입력은 이제 물림", mix.wouldLoop(c));
		l.input = nullptr;
		studio.setInputLayer(c, 0, l);
		// 매크로의 Mix 값
		const auto step = [&](Macros::Action action, Input *in, int value, Input *on) {
			Macros::Step s;
			s.action = action;
			s.input = in;
			s.value = value;
			s.onMix = true;
			s.mix = on;
			return s;
		};
		studio.switcher().restore(c, a);
		studio.macros().runSteps("mix", {step(Macros::Action::Preview, c, 0, m), step(Macros::Action::Cut, nullptr, 0, m)});
		wait(100);
		check("Mix: 매크로 Preview + Cut", now(m), blue);
		truth("Mix: 매크로가 본 출력은 건드리지 않음", studio.switcher().program() == c && studio.switcher().preview() == a);
		studio.macros().runSteps("mix", {step(Macros::Action::Program, b, int(Effect::Wipe), m)});
		finish(m);
		check("Mix: 매크로 Active Input", now(m), green);
		studio.overlays().setDurationMs(100);
		studio.macros().runSteps("mix", {step(Macros::Action::OverlayIn, a, 2, m)});
		wait(300);
		check("Mix: 오버레이", now(m), red);
		truth("Mix: 본 출력에는 오버레이가 없음", !studio.overlays().input(2) && m->mixOverlays(false)->input(2) == a);
		check("Mix: 본 출력 화면도 그대로", output().pixelColor(160, 90), blue);
		// 저장
		{
			Macros::Macro macro;
			macro.id = studio.macros().add("Mix");
			macro.name = "Mix";
			macro.steps = {step(Macros::Action::Cut, nullptr, 0, m), step(Macros::Action::Cut, nullptr, 0, nullptr)};
			studio.macros().update(macro);
			core::ExternalOutputs::Settings es = studio.external().settings();
			const auto before = es;
			es.fullscreenSource = core::ExternalOutputs::Source::Input;
			es.fullscreenInput = m;
			studio.external().setSettings(es);
			studio.setMixTransition(m, {Effect::CubeZoom, 700});
			m3->setOutputOnly(true);
			const std::string file = QDir(folder).filePath(QStringLiteral("mix.goyo")).toStdString();
			std::string error;
			truth("Mix: 저장", studio.saveProject(file, error) && studio.loadProject(file, error));
			const auto at = [&](int i) { return studio.inputs()[size_t(i)].get(); };
			a = at(0), b = at(1), c = at(2), m = at(3), m3 = at(4);
			wait(700);
			truth("Mix: 다시 열면 그대로", m->mixer() && m->mixer()->program() == b && m->mixer()->slot(0).effect == Effect::CubeZoom &&
							     m->mixer()->slot(0).ms == 700 && m3->mixer()->program() == m && m3->isOutputOnly() &&
							     !m->isOutputOnly() && m->mixOverlays(false) && m->mixOverlays(false)->input(2) == a);
			check("Mix: 다시 연 화면", now(m3), red);
			const auto &steps = studio.macros().macros().front().steps;
			truth("Mix: 매크로의 Mix", steps[0].onMix && steps[0].mix == m && steps[1].onMix && !steps[1].mix);
			truth("Mix: 전체 화면 입력", studio.external().settings().fullscreenInput == m);
			{
				ProjectorWindow window(studio, ProjectorWindow::Kind::Input, nullptr, m);
				window.setAttribute(Qt::WA_DeleteOnClose, false);
				wait(200);
				truth("Mix: 따로 띄운 창", window.input() == m && window.windowTitle().endsWith(QStringLiteral("Mix2")));
				window.dropInput(m);
				truth("Mix: 지운 입력의 창은 비움", !window.input());
				wait(100);
				window.close();
			}
			// 입력 지우기
			m->mixOverlays()->hide(2, false);
			m->mixer()->setPreview(c);
			m->mixer()->autoTransition(Effect::Fade, 2000);
			wait(200);
			studio.removeInput(c);
			wait(100);
			truth("Mix: 들어오던 입력을 지우면 취소", !m->mixer()->isTransitioning() && m->mixer()->program() == b && !m->mixer()->preview());
			check("Mix: 화면은 원래대로", now(m), green);
			studio.removeInput(b);
			wait(100);
			truth("Mix: 출력 입력을 지우면 빔", !m->mixer()->program());
			m->mixer()->sendToProgram(a, Effect::Cut);
			studio.removeInput(m);
			truth("Mix: 지운 Mix를 가리키던 것", studio.macros().macros().front().steps[0].onMix &&
								   !studio.macros().macros().front().steps[0].mix && !m3->mixer()->program() &&
								   !studio.external().settings().fullscreenInput);
			studio.switcher().restore(a, m3);
			studio.macros().run(studio.macros().macros().front().id);
			truth("Mix: 지운 Mix의 매크로는 본 출력을 바꾸지 않음", studio.switcher().program() == a);
			studio.external().setSettings(before);
		}
		// Stinger
		studio.clear();
		a = solid("mix-red", red), b = solid("mix-green", green);
		{
			OBSDataAutoRelease s = core::Input::defaultSettings(Input::Kind::Media);
			obs_data_set_string(s, "local_file", QDir(folder).filePath(QStringLiteral("seq/wipe_%04d.png")).toUtf8().constData());
			Input *file = studio.createInput(Input::Kind::Media, "stinger", s);
			studio.setStinger(0, file, 500);
			m = studio.createInput(Input::Kind::Mix, "Mix2");
			studio.switcher().restore(a, nullptr);
			m->mixer()->restore(a, b);
			wait(700);
			truth("Mix: Stinger 사용 가능", m->mixer()->isEffectAvailable(Effect::Stinger1));
			m->mixer()->autoTransition(Effect::Stinger1);
			wait(100);
			truth("Mix: Stinger 시작", m->mixer()->isTransitioning());
			for (int i = 0; i < 80 && m->mixer()->isTransitioning(); ++i) {
				now(m);
				wait(50);
			}
			truth("Mix: Stinger 끝", !m->mixer()->isTransitioning() && m->mixer()->program() == b);
			check("Mix: Stinger 뒤 화면", now(m), green);
			m->mixer()->autoTransition(Effect::Fade, 200);
			finish(m);
			check("Mix: Stinger 다음 Fade", now(m), red);
		}
		// 소리: Mix로 보여 주는 입력의 소리는 나가지 않는다
		studio.clear();
		{
			Input *beep = studio.createInput(Input::Kind::SyncTest, "beep");
			studio.setInputVolume(beep, 0.02f);
			m = studio.createInput(Input::Kind::Mix, "Mix2");
			truth("Mix: 소리 없는 입력", !m->hasAudio());
			m->mixer()->sendToProgram(beep, Effect::Cut);
			const auto level = [&]() {
				std::atomic<float> peak{0.0f};
				const audio_output_callback_t tap = [](void *param, size_t, audio_data *data) {
					auto &p = *static_cast<std::atomic<float> *>(param);
					const auto *s = reinterpret_cast<const float *>(data->data[0]);
					for (uint32_t i = 0; i < data->frames; ++i)
						p = std::max(p.load(), std::fabs(s[i]));
				};
				audio_output_connect(core::BusAudio::audio(), 0, nullptr, tap, &peak);
				wait(1500);
				audio_output_disconnect(core::BusAudio::audio(), 0, tap, &peak);
				return peak.load();
			};
			studio.switcher().restore(beep, nullptr);
			wait(1500);
			truth("Mix: 직접 내보내면 소리", level() > 0.001f);
			studio.switcher().restore(m, nullptr);
			wait(500);
			truth("Mix: Mix로 내보내면 무음", level() < 0.0001f);
			studio.setInputAfv(beep, false);
			wait(500);
			truth("Mix: 자동 믹스를 끈 입력은 들림", level() > 0.001f);
		}
		studio.clear();
		int made = 0;
		while (studio.createInput(Input::Kind::Mix, "Mix") && made < 30)
			++made;
		truth("Mix: 15개까지", made == Input::kMaxMixes);
		wait(200);
		studio.clear();
	}
	// ---- Mix를 NDI · DeckLink · MultiView로 (D-085) ----
	{
		using Effect = core::Switcher::Effect;
		using From = core::ExternalOutputs::From;
		studio.clear();
		const QColor red(200, 40, 40), green(40, 170, 60), blue(40, 60, 200);
		const auto solid = [&](const char *name, const QColor &c) {
			QImage im(1920, 1080, QImage::Format_ARGB32);
			im.fill(c);
			return image(name, im);
		};
		Input *a = solid("out-red", red), *b = solid("out-green", green), *c = solid("out-blue", blue);
		Input *m = studio.createInput(Input::Kind::Mix, "Mix2");
		studio.switcher().restore(c, a);
		m->mixer()->restore(a, b);
		core::ExternalOutputs &ext = studio.external();
		const auto before = ext.settings();
		const auto use = [&](const From &from) {
			auto es = ext.settings();
			es.deckLinkFrom = es.ndiFrom = from;
			ext.setSettings(es);
		};
		use({true, m});
		// MultiView
		core::multiview::Settings ms;
		ms.mix = 2;
		ms.clickSelect = true;
		studio.setMultiView(0, ms);
		wait(700);
		const core::MultiView::Buses buses{};
		const uint32_t orange = 0xff8c00, dark = 0x006400;
		{
			core::MultiView view(studio, 0);
			const auto grab = [&]() {
				view.update(buses, orange, dark);
				view.grab(1280, 720);
				view.update(buses, orange, dark);
				return view.grab(1280, 720);
			};
			QImage im = grab();
			im.save(QDir(folder).filePath(QStringLiteral("out-multiview-mix.png")));
			check("MultiView Mix: 프리뷰 칸", im.pixelColor(320, 200), green);
			check("MultiView Mix: 출력 칸", im.pixelColor(960, 200), red);
			m->mixer()->cut();
			wait(100);
			im = grab();
			check("MultiView Mix: Cut 뒤 프리뷰", im.pixelColor(320, 200), red);
			check("MultiView Mix: Cut 뒤 출력", im.pixelColor(960, 200), green);
			ms.mix = 1;
			studio.setMultiView(0, ms);
			check("MultiView Mix: 1은 본 출력", grab().pixelColor(960, 200), blue);
			ms.mix = 9;
			studio.setMultiView(0, ms);
			im = grab();
			check("MultiView Mix: 없는 Mix는 빈 칸", im.pixelColor(960, 200), Qt::black);
			check("MultiView Mix: 없는 Mix의 프리뷰도 빈 칸", im.pixelColor(320, 200), Qt::black);
			truth("MultiView Mix: 설정 창에 없는 Mix", MultiViewDialog(studio, ms).settings() == ms);
			ms.mix = 2;
			studio.setMultiView(0, ms);
			truth("MultiView Mix: 설정 창", MultiViewDialog(studio, ms).settings() == ms);
		}
		{
			ProjectorWindow window(studio, ProjectorWindow::Kind::MultiView, nullptr);
			window.setAttribute(Qt::WA_DeleteOnClose, false);
			window.multiView()->update(buses, orange, dark);
			wait(200);
			const auto press = [&](double x, double y) {
				const QPointF at(window.width() * x, window.height() * y);
				QMouseEvent e(QEvent::MouseButtonPress, at, window.mapToGlobal(at), Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
				QApplication::sendEvent(&window, &e);
			};
			press(0.6, 0.65); // 셋째 입력
			truth("MultiView Mix: 누르면 그 Mix의 프리뷰로", m->mixer()->preview() == c && studio.switcher().preview() == a);
			press(0.9, 0.65); // 넷째 = 그 Mix 자신
			truth("MultiView Mix: 자기 자신은 거절", m->mixer()->preview() == c && studio.switcher().preview() == a);
			window.close();
		}
		// 저장
		const std::string file = QDir(folder).filePath(QStringLiteral("mix-out.goyo")).toStdString();
		std::string error;
		truth("Mix 내보내기: 저장", studio.saveProject(file, error) && studio.loadProject(file, error));
		const auto at = [&](int i) { return studio.inputs()[size_t(i)].get(); };
		a = at(0), b = at(1), c = at(2), m = at(3);
		truth("Mix 내보내기: 다시 열면 그대로", ext.settings().ndiFrom == From{true, m} && ext.settings().deckLinkFrom == From{true, m} &&
							       studio.multiView(0).mix == 2);
		// NDI로 실제로 보낸다. 받는 쪽 색은 build/ndi-check GOYO-TEST 로 본다: 초록 → 빨강 → 파랑(본 출력) → 빨강 → 검정
		if (core::ExternalOutputs::ndiAvailable()) {
			auto es = ext.settings();
			es.ndiName = "GOYO-TEST";
			ext.setSettings(es);
			truth("Mix 내보내기: NDI 시작", ext.startNdi(error));
			wait(5000);
			m->mixer()->sendToProgram(a, Effect::Cut);
			wait(1500);
			use({});
			truth("Mix 내보내기: 본 출력으로 바꿔도 계속", ext.ndiActive());
			wait(3000);
			use({true, m});
			truth("Mix 내보내기: 다시 Mix로", ext.ndiActive());
			wait(3000);
		}
		studio.removeInput(m);
		truth("Mix 내보내기: 지운 Mix는 본 출력이 되지 않음", ext.settings().ndiFrom == From{true, nullptr} && ext.settings().deckLinkFrom == From{true, nullptr});
		if (ext.ndiActive()) {
			wait(1500);
			ext.stopNdi();
		}
		truth("Mix 내보내기: 지운 것도 저장", studio.saveProject(file, error) && studio.loadProject(file, error) &&
							    ext.settings().ndiFrom == From{true, nullptr});
		ext.setSettings(before);
		studio.setMultiView(0, {});
		studio.clear();
	}
	// ---- 장면 사이의 텍스처를 건너뛰어도 그림이 같은지 (D-089) ----
	{
		studio.clear();
		QImage glass(1920, 1080, QImage::Format_ARGB32);
		glass.fill(Qt::transparent);
		{
			QPainter p(&glass);
			p.setRenderHint(QPainter::Antialiasing);
			QLinearGradient g(0, 0, 1920, 0);
			g.setColorAt(0, QColor(250, 40, 30, 0));
			g.setColorAt(1, QColor(30, 90, 250, 255));
			p.fillRect(0, 0, 1920, 700, g);
			p.setBrush(QColor(240, 220, 40, 128));
			p.drawEllipse(QPoint(900, 700), 300, 300);
		}
		Input *in = image("nested", glass);
		wait(500);
		uint32_t cx, cy;
		{
			const core::VideoSettings v = core::VideoSettings::current();
			cx = v.baseWidth;
			cy = v.baseHeight;
		}
		// 예전 방식: 장면을 장면에 바로 넣는다 (libobs가 화면 크기 텍스처를 거친다). 다른 곳의 가장 큰 차이와 평균 차이
		const auto same = [&](const char *name, obs_source_t *inner, const Placement &place, int most, double mean) {
			studio.setInputPosition(in, place);
			wait(120);
			obs_scene_t *mid = obs_scene_create_private("test-mid"), *top = obs_scene_create_private("test-top");
			obs_scene_add(mid, inner);
			place.apply(obs_scene_add(top, obs_scene_get_source(mid)), true);
			wait(120);
			const auto a = core::picture::grab(obs_scene_get_source(top), cx, cy), b = core::picture::grab(in->source(), cx, cy);
			obs_scene_release(top);
			obs_scene_release(mid);
			int worst = 0, lit = 0;
			double sum = 0;
			for (size_t i = 0; i < a.size() && a.size() == b.size(); ++i) {
				const int d = std::abs(int(a[i]) - int(b[i]));
				worst = std::max(worst, d);
				sum += d;
				lit += a[i] > 20;
			}
			const double average = a.empty() ? 0 : sum / double(a.size());
			blog(LOG_INFO, "[test] 장면 텍스처 %s: 가장 큰 차이 %d, 평균 %.4f", name, worst, average);
			truth(name, !a.empty() && a.size() == b.size() && lit > 10000 && worst <= most && average <= mean);
		};
		Placement moved;
		moved.zoom = 0.6f;
		moved.panX = 0.3f;
		moved.rotate = 20;
		Placement cut = moved;
		cut.rotate = 0;
		cut.crop[0] = 0.2f;
		cut.crop[3] = 0.8f;
		same("텍스처 없이: 그대로", in->rawSource(), Placement(), 2, 0.2);
		same("텍스처 없이: 옮기고 돌림", in->rawSource(), moved, 12, 0.2);
		same("텍스처 없이: 자름", in->rawSource(), cut, 12, 0.2);
		look(in, [](Look &l) { l.red = 40; l.saturation = 1.4f; });
		same("한 번만 그려 나눠 쓰기: 그대로", in->pictureSource(), Placement(), 2, 0.2);
		same("한 번만 그려 나눠 쓰기: 옮기고 돌림", in->pictureSource(), moved, 12, 0.2);
		same("한 번만 그려 나눠 쓰기: 자름", in->pictureSource(), cut, 12, 0.2);
		// 나눠 쓰는 그림도 프레임마다 새로 그린다
		look(in, [](Look &l) { l.alpha = 128; });
		studio.setInputPosition(in, Placement());
		wait(120);
		truth("한 번만 그려 나눠 쓰기: 바뀐 값이 바로 보임", std::abs(shot(in->source()).pixelColor(316, 20).alpha() - 127) < 5);
		studio.clear();
	}
	// ---- 켜 둔 채 출력 크기 · 프레임 속도 바꾸기 (D-086) ----
	{
		using core::VideoSettings;
		studio.clear();
		const core::VideoSettings first = VideoSettings::current();
		const QColor red(200, 40, 40), blue(40, 60, 200);
		QImage half(1920, 1080, QImage::Format_ARGB32);
		half.fill(red);
		{
			QPainter p(&half);
			p.fillRect(960, 0, 960, 1080, blue);
		}
		Input *pic = image("fmt", half);
		Input *pip = studio.createInput(Input::Kind::Template, "fmt-title");
		Input *m = studio.createInput(Input::Kind::Mix, "Mix2");
		core::Layer layer;
		layer.input = pic;
		layer.on = true;
		layer.place.zoom = 0.5f;
		layer.place.panX = 0.5f; // 오른쪽 가운데
		studio.setInputLayer(pip, 0, layer);
		m->mixer()->restore(pic, pip);
		studio.switcher().restore(m, pic);
		core::Outputs &out = studio.outputs();
		const auto record = out.recordSettings();
		auto rs = record;
		rs.folder = QDir(folder).filePath(QStringLiteral("fmt")).toStdString();
		const auto film = [&](const char *name) {
			rs.name = name;
			out.setRecordSettings(rs);
			std::string error;
			truth("출력 크기: 녹화 시작", out.startRecording(error));
			wait(2500);
			truth("출력 크기: 녹화 중에는 쓰는 중", studio.videoInUse());
			VideoSettings v = VideoSettings::current();
			v.fpsNum = v.fpsNum == 25 ? 50 : 25;
			v.fpsDen = 1;
			const VideoSettings now = VideoSettings::current();
			truth("출력 크기: 녹화 중에는 거절", !core::ObsCore::applyVideo(v, error) && VideoSettings::current() == now);
			out.stopRecording();
			for (int i = 0; i < 100 && studio.videoInUse(); ++i)
				wait(50);
			truth("출력 크기: 녹화 끝", !studio.videoInUse());
		};
		const auto change = [&](uint32_t w, uint32_t h, uint32_t num, uint32_t den) {
			VideoSettings v{w, h, w, h, num, den, false};
			std::string error;
			const std::string file = QDir(folder).filePath(QStringLiteral("fmt.goyo")).toStdString();
			const bool size = w != VideoSettings::current().baseWidth || h != VideoSettings::current().baseHeight;
			bool ok = !size || studio.saveProject(file, error);
			ok = ok && core::ObsCore::applyVideo(v, error) && VideoSettings::current() == v;
			ok = ok && (!size || studio.loadProject(file, error));
			truth("출력 크기: 바꿈", ok);
			wait(1200);
			pic = studio.inputs()[0].get();
			pip = studio.inputs()[1].get();
			m = studio.inputs()[2].get();
			const QImage o = output(), l = shot(pip->source()), t = shot(m->monitorSource());
			check("출력 크기: 본 출력 왼쪽 끝", o.pixelColor(3, 90), red);
			check("출력 크기: 본 출력 오른쪽 끝", o.pixelColor(316, 90), blue);
			check("출력 크기: 레이어 자리", l.pixelColor(200, 90), red);
			check("출력 크기: 레이어 자리 끝", l.pixelColor(312, 90), blue);
			check("출력 크기: Mix 타일", t.pixelColor(170, 90), red);
			check("출력 크기: Mix 타일 끝", t.pixelColor(316, 90), blue);
		};
		film("a-before");
		change(1920, 1080, 60000, 1001);
		film("b-1080p5994");
		change(3840, 2160, 60000, 1001);
		film("c-2160p5994");
		change(1280, 720, 50, 1);
		film("d-720p50");
		out.setRecordSettings(record);
		change(first.baseWidth, first.baseHeight, first.fpsNum, first.fpsDen);
		studio.clear();
	}
	// ---- 인터레이스 (D-087) ----
	{
		using core::VideoSettings;
		studio.clear();
		const VideoSettings first = VideoSettings::current();
		std::string error;
		const VideoSettings i{1920, 1080, 1920, 1080, 60000, 1001, true}, p{1920, 1080, 1920, 1080, 60000, 1001, false},
			low{1920, 1080, 1920, 1080, 30000, 1001, false}, big{3840, 2160, 3840, 2160, 60000, 1001, true};
		truth("인터레이스: 이름", i.label() == "1080i59.94" && p.label() == "1080p59.94" && VideoSettings().label() == "1080p30");
		truth("인터레이스: 1080만", i.canInterlace() && !big.canInterlace() && !low.canInterlace());
		truth("인터레이스: 켜기", core::ObsCore::applyVideo(i, error) && VideoSettings::current() == i);
		OBSDataAutoRelease s = core::Input::defaultSettings(Input::Kind::Media);
		// 움직이는 세로 막대 (bar/p5994.mp4, bar/i5994.mov). 없으면 NDI · 녹화는 건너뛴다
		const QString bar = QDir(folder).filePath(QStringLiteral("../bar/"));
		const auto media = [&](const char *name, const char *file, bool interlaced) {
			obs_data_set_string(s, "local_file", (bar + QLatin1String(file)).toUtf8().constData());
			obs_data_set_bool(s, "looping", true);
			obs_data_set_bool(s, Input::kCameraInterlaced, interlaced);
			return studio.createInput(Input::Kind::Media, name, s);
		};
		Input *moving = media("bar-p", "p5994.mp4", false), *fields = media("bar-i", "i5994.mov", true);
		truth("인터레이스: 50 이상이면 필드마다 한 장", obs_source_get_deinterlace_mode(fields->content()) == OBS_DEINTERLACE_MODE_YADIF_2X &&
								       obs_source_get_deinterlace_mode(moving->content()) == OBS_DEINTERLACE_MODE_DISABLE);
		const bool clips = QFile::exists(bar + QLatin1String("p5994.mp4"));
		core::ExternalOutputs &ext = studio.external();
		const auto before = ext.settings();
		if (clips && core::ExternalOutputs::ndiAvailable()) {
			auto es = before;
			es.ndiName = "GOYO-FIELD";
			es.ndiFrom = {};
			ext.setSettings(es);
			studio.switcher().restore(moving, nullptr);
			truth("인터레이스: NDI 시작", ext.startNdi(error));
			wait(9000);
			ext.stopNdi();
			ext.setSettings(before);
		}
		core::Outputs &out = studio.outputs();
		const auto record = out.recordSettings();
		const auto film = [&](const char *name) {
			auto rs = record;
			rs.folder = QDir(folder).filePath(QStringLiteral("fmt")).toStdString();
			rs.name = name;
			out.setRecordSettings(rs);
			studio.switcher().restore(fields, nullptr);
			wait(1000);
			truth("인터레이스: 녹화", out.startRecording(error));
			wait(3000);
			out.stopRecording();
			for (int n = 0; n < 100 && studio.videoInUse(); ++n)
				wait(50);
		};
		if (clips)
			film("e-fields-5994");
		truth("인터레이스: 29.97로", core::ObsCore::applyVideo(low, error) && !VideoSettings::current().interlaced);
		fields->applyDeinterlace();
		truth("인터레이스: 낮으면 한 장으로", obs_source_get_deinterlace_mode(fields->content()) == OBS_DEINTERLACE_MODE_YADIF);
		if (clips)
			film("f-fields-2997");
		out.setRecordSettings(record);
		truth("인터레이스: 되돌리기", core::ObsCore::applyVideo(first, error));
		studio.clear();
	}
	// ---- 영상 파일의 p · i 알아내기 (D-088). ../bar/에 시험 영상이 있을 때만 ----
	if (const QString bar = QDir(folder).filePath(QStringLiteral("../bar/")); QFile::exists(bar + QLatin1String("i-tff.mp4"))) {
		using core::scan::Type;
		studio.clear();
		const auto path = [&](const char *f) { return (bar + QLatin1String(f)).toStdString(); };
		for (const auto &[file, want] : {std::pair{"p5994.mp4", Type::Progressive}, {"i-tff.mp4", Type::TopFirst}, {"i-bff.mp4", Type::BottomFirst},
						 {"i5994.mov", Type::TopFirst}, {"i-prores.mov", Type::TopFirst}, {"i-ts.ts", Type::TopFirst},
						 {"silent.m4a", Type::Unknown}, {"none.mp4", Type::Unknown}}) {
			const uint64_t t = os_gettime_ns();
			const Type got = core::scan::detect(path(file));
			blog(LOG_INFO, "[test] %s: %d (%llu ms)", file, int(got), (unsigned long long)((os_gettime_ns() - t) / 1000000));
			truth("p · i: 파일", got == want);
		}
		const auto mode = [](Input *in) { return obs_source_get_deinterlace_mode(in->content()); };
		const auto settle = [&]() {
			for (int i = 0; i < 40; ++i) {
				studio.tick();
				wait(25);
			}
		};
		OBSDataAutoRelease s = core::Input::defaultSettings(Input::Kind::Media);
		obs_data_set_bool(s, "looping", true);
		obs_data_set_string(s, "local_file", path("i-bff.mp4").c_str());
		Input *in = studio.createInput(Input::Kind::Media, "auto-i", s);
		obs_data_set_string(s, "local_file", path("p5994.mp4").c_str());
		Input *pin = studio.createInput(Input::Kind::Media, "auto-p", s);
		Input *list = studio.createInput(Input::Kind::List, "auto-list");
		list->setListFiles({path("p5994.mp4"), path("i-tff.mp4")});
		settle();
		truth("p · i: 자동 i", mode(in) == OBS_DEINTERLACE_MODE_YADIF && in->detectedScan() == Type::BottomFirst &&
					       obs_source_get_deinterlace_field_order(in->content()) == OBS_DEINTERLACE_FIELD_ORDER_BOTTOM);
		truth("p · i: 자동 p", mode(pin) == OBS_DEINTERLACE_MODE_DISABLE);
		truth("p · i: 목록의 p", mode(list) == OBS_DEINTERLACE_MODE_DISABLE);
		list->playListItem(1);
		settle();
		truth("p · i: 목록의 i로 넘어가면", mode(list) == OBS_DEINTERLACE_MODE_YADIF);
		in->setScan("p");
		pin->setScan("i");
		truth("p · i: 사람이 정함", mode(in) == OBS_DEINTERLACE_MODE_DISABLE && mode(pin) == OBS_DEINTERLACE_MODE_YADIF);
		const std::string file = QDir(folder).filePath(QStringLiteral("scan.goyo")).toStdString();
		std::string error;
		truth("p · i: 저장", studio.saveProject(file, error) && studio.loadProject(file, error));
		settle();
		in = studio.inputs()[0].get(), pin = studio.inputs()[1].get();
		truth("p · i: 다시 열면 그대로", in->scan() == "p" && pin->scan() == "i" && mode(in) == OBS_DEINTERLACE_MODE_DISABLE && mode(pin) == OBS_DEINTERLACE_MODE_YADIF);
		in->setScan("");
		while (studio.inputs().size() > 1) // 여러 개를 함께 돌리면 M1에서 프레임을 놓쳐 움직임을 잴 수 없다
			studio.removeInput(studio.inputs().back().get());
		// 아래 필드 먼저인 파일을 59.94p로 녹화: 막대가 앞뒤로 떨리지 않아야 한다
		const core::VideoSettings first = core::VideoSettings::current(), fast{1920, 1080, 1920, 1080, 60000, 1001, false};
		truth("p · i: 59.94로", core::ObsCore::applyVideo(fast, error));
		in->applyDeinterlace();
		core::Outputs &out = studio.outputs();
		const auto record = out.recordSettings();
		auto rs = record;
		rs.folder = QDir(folder).filePath(QStringLiteral("fmt")).toStdString();
		rs.name = "g-bff-5994";
		out.setRecordSettings(rs);
		studio.switcher().restore(in, nullptr);
		wait(800);
		truth("p · i: 녹화", out.startRecording(error));
		wait(2500);
		out.stopRecording();
		for (int n = 0; n < 100 && studio.videoInUse(); ++n)
			wait(50);
		out.setRecordSettings(record);
		truth("p · i: 되돌리기", core::ObsCore::applyVideo(first, error));
		studio.clear();
	}
	// ---- 소리 맞춤과 송출 기본 품질 (D-093) ----
	{
		const std::string file = QDir(folder).filePath(QStringLiteral("sync.goyo")).toStdString();
		std::string error;
		const core::VideoSettings first = core::VideoSettings::current();
		core::VideoSettings v = first;
		v.interlaced = false;
		const auto &audio = studio.audio();
		const struct { uint32_t num, den; int ms, live; } rates[] = {{25, 1, 59, 19}, {30000, 1001, 45, 12}, {50, 1, 19, 0}, {60000, 1001, 12, 0}};
		// 카메라처럼 바로 보여 주는 입력과 쌓았다가 보여 주는 입력 (D-095)
		Input *live = studio.createInput(Input::Kind::SyncTest, "live"), *file2 = studio.createInput(Input::Kind::SyncTest, "file");
		if (live)
			obs_source_set_async_unbuffered(live->content(), true);
		const auto delayOf = [](Input *input) { // 실제로 걸린 지연 필터의 값
			int ms = -1;
			obs_source_enum_filters(
				input->content(),
				[](obs_source_t *, obs_source_t *f, void *p) {
					OBSDataAutoRelease s = obs_source_get_settings(f);
					if (obs_data_has_user_value(s, "delay_ms"))
						*static_cast<int *>(p) = int(obs_data_get_int(s, "delay_ms"));
				},
				&ms);
			return ms;
		};
		for (const auto &r : rates) {
			v.fpsNum = r.num, v.fpsDen = r.den;
			const bool ok = core::ObsCore::applyVideo(v, error);
			studio.frameRateChanged();
			truth("소리 맞춤: 프레임 속도를 따름", ok && audio.isSyncAuto() && audio.syncOffsetMs() == r.ms);
			truth("소리 맞춤: 카메라는 한 프레임 적게", live && file2 && delayOf(live) == r.live && delayOf(file2) == r.ms);
		}
		studio.setAudioSyncOffsetMs(40);
		studio.frameRateChanged();
		truth("소리 맞춤: 직접 정한 값은 그대로", !audio.isSyncAuto() && audio.syncOffsetMs() == 40);
		truth("소리 맞춤: 직접 정한 값은 모든 입력에 같게", live && file2 && delayOf(live) == 40 && delayOf(file2) == 40);
		truth("소리 맞춤: 저장", studio.saveProject(file, error));
		studio.clear();
		truth("소리 맞춤: 새 프로젝트는 자동", audio.isSyncAuto() && audio.syncOffsetMs() == 12);
		truth("소리 맞춤: 다시 열면 그대로", studio.loadProject(file, error) && !audio.isSyncAuto() && audio.syncOffsetMs() == 40);
		// 예전 파일: 자동 표시가 없고, 송출 크기가 비어 있다
		const auto old = [&](int sync, const char *preset) {
			OBSDataAutoRelease root = obs_data_create_from_json_file(file.c_str());
			OBSDataAutoRelease a = obs_data_get_obj(root, "audio"), o = obs_data_get_obj(root, "outputs");
			obs_data_erase(a, "sync_auto");
			obs_data_set_int(a, "sync_offset_ms", sync);
			OBSDataArrayAutoRelease profiles = obs_data_get_array(o, "stream_profiles");
			OBSDataAutoRelease p = obs_data_array_item(profiles, 0);
			obs_data_set_string(p, "quality_preset", preset);
			obs_data_set_int(p, "width", 0);
			obs_data_set_int(p, "height", 0);
			const std::string to = QDir(folder).filePath(QStringLiteral("sync-old.goyo")).toStdString();
			return obs_data_save_json(root, to.c_str()) && studio.loadProject(to, error);
		};
		const auto &q = studio.outputs().streamSettings();
		truth("예전 파일: 70은 자동 · 720p는 1280x720", old(70, "720p25") && audio.isSyncAuto() && q.width == 1280 && q.height == 720);
		truth("예전 파일: 바꾼 값 · 출력 크기 그대로는 유지", old(100, "custom") && !audio.isSyncAuto() && audio.syncOffsetMs() == 100 && q.width == 0 && q.height == 0);
		truth("송출 기본 품질은 이름과 같다", core::Outputs::matchPreset({}) == core::Outputs::StreamSettings().preset);
		truth("송출 기본 품질은 1080p 6 Mbps", core::Outputs::StreamSettings().preset == "1080p6");
		bool same = true;
		for (const auto &p : core::Outputs::qualityPresets()) {
			core::Outputs::StreamSettings s;
			core::Outputs::applyPreset(s, p);
			same = same && core::Outputs::matchPreset(s) == p.key;
		}
		truth("송출 품질: 고른 이름이 그대로 보임", same);
		studio.clear();
		truth("소리 맞춤: 되돌리기", core::ObsCore::applyVideo(first, error));
		studio.frameRateChanged();
	}
	// ---- NDI 입력 (D-098): 우리 NDI 출력을 받아 본다. 런타임이 없으면 건너뛴다 ----
	if (std::string why; !core::ExternalOutputs::ndiAvailable(&why)) {
		blog(LOG_INFO, "[test] NDI 입력 시험 건너뜀: %s", why.c_str());
	} else {
		studio.clear();
		const auto solid = [&](const char *name, const QColor &c) {
			QImage im(1920, 1080, QImage::Format_ARGB32);
			im.fill(c);
			return image(name, im);
		};
		const QColor red(200, 40, 40), green(40, 170, 60);
		Input *r = solid("ndi-red", red), *g = solid("ndi-green", green);
		studio.switcher().restore(r, nullptr);
		core::ExternalOutputs &ext = studio.external();
		const auto before = ext.settings();
		auto es = before;
		es.ndiName = "GOYO NDI TEST";
		es.ndiFrom = {};
		ext.setSettings(es);
		std::string error;
		truth("NDI 입력: 우리 출력 켜기", ext.startNdi(error));
		std::string name;
		for (int i = 0; i < 50 && name.empty(); ++i) {
			wait(100);
			for (const std::string &n : core::ndi::sourceNames())
				if (n.ends_with("(GOYO NDI TEST)"))
					name = n;
		}
		truth("NDI 입력: 네트워크에서 찾음", !name.empty());
		OBSDataAutoRelease s = Input::defaultSettings(Input::Kind::Ndi);
		obs_data_set_string(s, core::ndi::kSourceName, name.c_str());
		Input *in = studio.createInput(Input::Kind::Ndi, "NDI test", s);
		truth("NDI 입력: 만들기", in && in->isLive() && Input::defaultIso(Input::Kind::Ndi) && in->hasAudio());
		const auto until = [&](const QColor &want) {
			for (int i = 0; i < 40; ++i) {
				wait(100);
				const QColor c = at(in, mid);
				if (std::abs(c.red() - want.red()) <= 6 && std::abs(c.green() - want.green()) <= 6 && std::abs(c.blue() - want.blue()) <= 6)
					break;
			}
			return at(in, mid);
		};
		if (in) {
			studio.switcher().setPreview(in);
			check("NDI 입력: 받은 화면", until(red), red);
			studio.switcher().restore(g, in);
			check("NDI 입력: 출력이 바뀌면 따라 바뀜", until(green), green);
			const std::string file = QDir(folder).filePath(QStringLiteral("ndi.goyo")).toStdString();
			truth("NDI 입력: 저장하고 다시 열기", studio.saveProject(file, error) && studio.loadProject(file, error));
			in = nullptr;
			for (const auto &i : studio.inputs())
				if (i->kind() == Input::Kind::Ndi)
					in = i.get();
			OBSDataAutoRelease again = in ? in->settings() : nullptr;
			truth("NDI 입력: 원본 이름이 그대로", again && name == obs_data_get_string(again, core::ndi::kSourceName));
			if (in) {
				check("NDI 입력: 다시 열어도 받음", until(green), green);
				ext.stopNdi();
				wait(1500);
				check("NDI 입력: 원본이 꺼져도 마지막 화면", at(in, mid), green);
			}
		}
		ext.stopNdi();
		ext.setSettings(before);
		studio.clear();
	}
	blog(LOG_INFO, "[test] 화면 시험 끝: 실패 %d", failed);
	QApplication::exit(failed ? 1 : 0);
}

} // namespace goyo::ui
