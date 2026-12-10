// SPDX-License-Identifier: GPL-2.0-or-later
#include "core/WebController.h"

#include "core/Input.h"
#include "core/Outputs.h"
#include "core/SecretStore.h"
#include "core/Studio.h"

#include <QHostAddress>
#include <QNetworkInterface>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTimer>
#include <QUrl>
#include <QXmlStreamWriter>

#include <algorithm>

namespace goyo::core {

namespace {

constexpr qsizetype kMaxRequest = 16 * 1024;

// 조작 화면. 1초마다 /api 상태를 읽어 다시 그린다. 입력 이름은 textContent로만 넣는다
const char *kPage = R"HTML(<!DOCTYPE html><html><head><meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1"><title>GOYO LIVE STUDIO</title><style>
body{margin:0;background:#1a1a1a;color:#eee;font:15px -apple-system,Segoe UI,sans-serif}
.bar{position:sticky;top:0;background:#111;padding:8px;display:flex;flex-wrap:wrap;gap:6px}
button{background:#333;color:#fff;border:1px solid #555;padding:10px 12px;font:inherit;min-width:44px}
button.on{background:#1e9c3b}button.rec{background:#b3261e}
.in{border:1px solid #333;margin:8px;background:#222}.in h3{margin:0;padding:8px;font-size:15px;background:#444}
.in.pv h3{background:#ec8a13}.in.pg h3{background:#1e9c3b}.in div{padding:6px;display:flex;flex-wrap:wrap;gap:5px}
</style></head><body><div class="bar" id="bar"></div><div id="list"></div><script>
const f=(n,i,v)=>fetch('/api/?Function='+n+(i?'&Input='+i:'')+(v!==undefined?'&Value='+v:'')).then(load);
const b=(p,t,c,k)=>{const e=document.createElement('button');e.textContent=t;e.onclick=c;if(k)e.className=k;p.append(e)};
let last='';
async function load(){const t=await(await fetch('/api/')).text();if(t===last)return;last=t;
const x=new DOMParser().parseFromString(t,'text/xml'),q=s=>x.querySelector(s)?.textContent;
const bar=document.getElementById('bar');bar.textContent='';
b(bar,'Cut',()=>f('Cut'));b(bar,'Fade',()=>f('Fade'));b(bar,'FTB',()=>f('FadeToBlack'),q('fadeToBlack')==='True'?'rec':'');
b(bar,'Record',()=>f('StartStopRecording'),q('recording')==='True'?'rec':'');
b(bar,'Stream',()=>f('StartStopStreaming'),q('streaming')==='True'?'rec':'');
const list=document.getElementById('list');list.textContent='';
const ov=[...x.querySelectorAll('overlay')].map(o=>o.textContent);
for(const i of x.querySelectorAll('input')){const n=i.getAttribute('number'),d=document.createElement('div');
d.className='in'+(q('active')===n?' pg':q('preview')===n?' pv':'');
const h=document.createElement('h3');h.textContent=n+'  '+i.getAttribute('title');d.append(h);
const r=document.createElement('div');d.append(r);
b(r,'Preview',()=>f('PreviewInput',n));b(r,'Cut',()=>f('CutDirect',n));b(r,'GO',()=>f('QuickPlay',n));
if(i.hasAttribute('muted'))b(r,'Audio',()=>f('Audio',n),i.getAttribute('muted')==='False'?'on':'');
for(let k=0;k<4;k++)b(r,k+1,()=>f('OverlayInput'+(k+1),n),ov[k]===n?'on':'');
list.append(d)}}
load();setInterval(load,1000)</script></body></html>)HTML";

const char *kTally = R"HTML(<!DOCTYPE html><html><head><meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1"><title>Tally</title><style>
html,body{height:100%;margin:0}body{display:flex;align-items:center;justify-content:center;background:#222;
color:#fff;font:700 40vmin sans-serif}</style></head><body><script>
const n=location.pathname.split('/').pop();document.body.append(n);
setInterval(async()=>{try{const x=new DOMParser().parseFromString(await(await fetch('/api/')).text(),'text/xml'),
q=s=>x.querySelector(s)?.textContent,o=[...x.querySelectorAll('overlay')].some(e=>e.textContent===n);
document.body.style.background=q('active')===n||o?'#c62828':q('preview')===n?'#1e9c3b':'#222'}
catch(e){document.body.style.background='#555'}},300)</script></body></html>)HTML";

const char *boolText(bool on)
{
	return on ? "True" : "False";
}

} // namespace

WebController::WebController(Studio &studio, QObject *parent) : QObject(parent), studio_(studio), server_(new QTcpServer(this))
{
	connect(server_, &QTcpServer::newConnection, this, &WebController::accept);
}

bool WebController::start(int port, const QString &user, QString &error)
{
	stop();
	std::string password, secretError;
	if (secret::exists(kSecretKey) && !secret::load(kSecretKey, password, secretError)) {
		// 비밀번호를 읽지 못하면 잠기지 않은 채로 열지 않는다
		error = QString::fromStdString(secretError);
		return false;
	}
	return listen(port, user, password, error);
}

bool WebController::listen(int port, const QString &user, const std::string &password, QString &error)
{
	stop();
	authorization_ = password.empty() ? QByteArray()
					  : "Basic " + (user.toUtf8() + ':' + QByteArray::fromStdString(password)).toBase64();
	if (!server_->listen(QHostAddress::Any, quint16(port))) {
		error = server_->errorString();
		return false;
	}
	blog(LOG_INFO, "[web] 웹 컨트롤러 시작: 포트 %d, 비밀번호 %s", port, password.empty() ? "없음" : "있음");
	return true;
}

void WebController::stop()
{
	if (server_->isListening())
		server_->close();
}

bool WebController::isRunning() const
{
	return server_->isListening();
}

QStringList WebController::addresses(int port)
{
	QStringList out;
	for (const QHostAddress &a : QNetworkInterface::allAddresses())
		if (a.protocol() == QAbstractSocket::IPv4Protocol && !a.isLoopback() && !a.isLinkLocal())
			out << QStringLiteral("http://%1:%2").arg(a.toString()).arg(port);
	if (out.isEmpty())
		out << QStringLiteral("http://127.0.0.1:%1").arg(port);
	return out;
}

void WebController::accept()
{
	while (QTcpSocket *s = server_->nextPendingConnection()) {
		connect(s, &QTcpSocket::readyRead, this, [this, s]() { read(s); });
		connect(s, &QTcpSocket::disconnected, s, &QObject::deleteLater);
		QTimer::singleShot(10000, s, [s]() { s->abort(); }); // 요청을 보내지 않고 붙어 있는 연결
	}
}

void WebController::read(QTcpSocket *socket)
{
	const QByteArray data = socket->peek(kMaxRequest);
	const qsizetype end = data.indexOf("\r\n\r\n");
	if (end < 0) {
		if (data.size() >= kMaxRequest)
			socket->abort();
		return;
	}
	socket->readAll();
	socket->disconnect(this); // 연결마다 요청 하나 (Connection: close)
	const QList<QByteArray> lines = data.left(end).split('\n');
	const QList<QByteArray> request = lines[0].trimmed().split(' ');
	QByteArray auth, host, from;
	bool crossSite = false;
	for (const QByteArray &line : lines.mid(1)) {
		const qsizetype colon = line.indexOf(':');
		const QByteArray name = line.left(colon).trimmed().toLower(), value = line.mid(colon + 1).trimmed();
		if (name == "authorization")
			auth = value;
		else if (name == "sec-fetch-site")
			crossSite = crossSite || value == "cross-site";
		else if (name == "host")
			host = value;
		else if (name == "origin" || (name == "referer" && from.isEmpty()))
			from = value;
	}
	// https가 아닌 주소에는 브라우저가 sec-fetch-site를 보내지 않으므로, 요청을 보낸 페이지의 주소도 본다
	if (!from.isEmpty()) {
		const QUrl page(QString::fromUtf8(from)), self(QStringLiteral("http://") + QString::fromUtf8(host));
		crossSite = crossSite || page.host() != self.host() || page.port(80) != self.port(80);
	}
	Reply r;
	QByteArray extra;
	if (request.size() < 2 || request[0] != "GET") {
		r = {405, "text/plain", "Only GET is supported"};
	} else if (crossSite && request[1].startsWith("/api")) {
		// 다른 웹사이트가 이 컴퓨터의 브라우저를 통해 몰래 조작하는 것을 막는다
		r = {403, "text/plain", "Cross-site requests are not allowed"};
	} else if (!authorization_.isEmpty() && auth != authorization_) {
		r = {401, "text/plain", "Password required"};
		extra = "WWW-Authenticate: Basic realm=\"GOYO LIVE STUDIO\"\r\n";
	} else {
		r = handle(request[1]);
	}
	const char *reason = r.status == 200 ? "OK" : r.status == 401 ? "Unauthorized" : r.status == 403 ? "Forbidden"
			     : r.status == 404 ? "Not Found" : r.status == 405 ? "Method Not Allowed" : "Error";
	socket->write("HTTP/1.1 " + QByteArray::number(r.status) + ' ' + reason + "\r\nContent-Type: " + r.type +
		      "\r\nContent-Length: " + QByteArray::number(r.body.size()) +
		      "\r\nCache-Control: no-store\r\nConnection: close\r\n" + extra + "\r\n" + r.body);
	connect(socket, &QTcpSocket::disconnected, socket, &QObject::deleteLater);
	socket->disconnectFromHost();
}

WebController::Reply WebController::handle(const QByteArray &target)
{
	const QUrl url = QUrl::fromEncoded("http://x" + target);
	const QString path = url.path();
	if (path == QLatin1String("/") || path == QLatin1String("/controller"))
		return {200, "text/html; charset=utf-8", kPage};
	if (path.startsWith(QLatin1String("/tally/")))
		return {200, "text/html; charset=utf-8", kTally};
	if (path == QLatin1String("/api") || path == QLatin1String("/api/")) {
		const QUrlQuery q(url);
		if (!q.hasQueryItem(QStringLiteral("Function")))
			return {200, "text/xml; charset=utf-8", stateXml()};
		QString error;
		if (run(q, error))
			return {200, "text/plain", "Function completed successfully."};
		return {500, "text/plain; charset=utf-8", error.toUtf8()};
	}
	return {404, "text/plain", "Not found"};
}

bool WebController::run(const QUrlQuery &q, QString &error)
{
	const QString fn = q.queryItemValue(QStringLiteral("Function"));
	const QString target = q.queryItemValue(QStringLiteral("Input"), QUrl::FullyDecoded);
	const QString value = q.queryItemValue(QStringLiteral("Value"), QUrl::FullyDecoded);
	Switcher &sw = studio_.switcher();
	Outputs &out = studio_.outputs();

	// Input: 번호 또는 이름. 비었으면 프리뷰 입력 (0 = Preview, -1 = Output)
	Input *in = nullptr;
	bool isNumber = false;
	const int number = target.toInt(&isNumber);
	if (target.isEmpty() || (isNumber && number == 0))
		in = sw.preview();
	else if (isNumber && number == -1)
		in = sw.program();
	else if (isNumber)
		in = studio_.inputByNumber(number);
	else
		for (const auto &i : studio_.inputs())
			if (i->name() == target.toStdString())
				in = i.get();
	const int ms = std::clamp(q.queryItemValue(QStringLiteral("Duration")).toInt(), 0, 60000);
	const auto fail = [&error](const QString &text) {
		error = text;
		return false;
	};
	std::string coreError;
	const auto done = [&](bool ok) { return ok ? true : fail(QString::fromStdString(coreError)); };

	// ---- 입력이 필요 없는 것 ----
	if (fn == QLatin1String("FadeToBlack"))
		return sw.toggleFadeToBlack(), true;
	if (fn == QLatin1String("StartRecording") || (fn == QLatin1String("StartStopRecording") && !out.isRecording()))
		return done(out.startRecording(coreError));
	if (fn == QLatin1String("StopRecording") || fn == QLatin1String("StartStopRecording"))
		return out.stopRecording(), true;
	if (fn == QLatin1String("StartStreaming") || (fn == QLatin1String("StartStopStreaming") && !out.isStreaming()))
		return done(out.startStreaming(coreError));
	if (fn == QLatin1String("StopStreaming") || fn == QLatin1String("StartStopStreaming"))
		return out.stopStreaming(), true;
	// 쇼츠 클립 (D-117): 버퍼 켜기/끄기, 지금까지 N초 저장
	if (fn == QLatin1String("StartShortsClipBuffer"))
		return done(out.startClipBuffer(out.clipSeconds(), coreError));
	if (fn == QLatin1String("StopShortsClipBuffer"))
		return out.stopClipBuffer(), true;
	if (fn == QLatin1String("SaveShortsClip"))
		return done(out.saveClip(coreError));
	if (fn == QLatin1String("StartMultiCorder"))
		return done(studio_.startIsoRecording(coreError));
	if (fn == QLatin1String("StopMultiCorder"))
		return out.stopIso(), true;
	if (fn == QLatin1String("StartPlayList"))
		return studio_.playlist().start() ? true : fail(QStringLiteral("The PlayList is empty"));
	if (fn == QLatin1String("StopPlayList"))
		return studio_.playlist().stop(), true;
	if (fn == QLatin1String("NextPlayListEntry"))
		return studio_.playlist().next(), true;
	if (fn == QLatin1String("PreviousPlayListEntry"))
		return studio_.playlist().previous(), true;
	for (int i = 0; i < Overlays::kCount; ++i)
		if (fn == QStringLiteral("OverlayInput%1Out").arg(i + 1) || fn == QStringLiteral("OverlayInput%1Off").arg(i + 1))
			return studio_.overlays().hide(i, fn.endsWith(QLatin1String("Out"))), true;

	// ---- 입력에 하는 것 ----
	if (!in)
		return fail(QStringLiteral("Input not found"));
	if (fn == QLatin1String("PreviewInput"))
		return sw.setPreview(in), true;
	if (fn == QLatin1String("CutDirect") || fn == QLatin1String("ActiveInput") || fn == QLatin1String("Cut"))
		return sw.sendToProgram(in, TransitionEffect::Cut), true;
	if (fn == QLatin1String("QuickPlay"))
		return studio_.runInputAction(in, "quickplay"), true;
	for (int i = 0; i < Switcher::kSlotCount; ++i)
		if (fn == QStringLiteral("Transition%1").arg(i + 1))
			return sw.sendToProgram(in, sw.slot(i).effect, sw.slot(i).ms), true;
	for (TransitionEffect e : transitions::menu(true, false)) {
		const QString name = QString::fromUtf8(transitions::label(e)).remove(QLatin1Char(' '));
		if (fn == name)
			return sw.isEffectAvailable(e) ? (sw.sendToProgram(in, e, ms > 0 ? ms : 500), true)
						       : fail(QStringLiteral("This transition is not set up"));
	}
	for (int i = 0; i < Overlays::kCount; ++i) {
		if (fn == QStringLiteral("OverlayInput%1").arg(i + 1))
			return studio_.overlays().toggle(i, in), true;
		if (fn == QStringLiteral("OverlayInput%1In").arg(i + 1))
			return studio_.overlays().show(i, in), true;
	}
	if (fn == QLatin1String("Play"))
		return in->setPaused(false), true;
	if (fn == QLatin1String("Pause"))
		return in->setPaused(true), true;
	if (fn == QLatin1String("PlayPause"))
		return in->setPaused(!in->isPaused()), true;
	if (fn == QLatin1String("Restart"))
		return in->restart(), true;
	if (fn == QLatin1String("LoopOn") || fn == QLatin1String("LoopOff"))
		return in->setLooping(fn == QLatin1String("LoopOn")), true;
	if (fn == QLatin1String("NextPicture") || fn == QLatin1String("NextItem"))
		return in->stepItem(1), true;
	if (fn == QLatin1String("PreviousPicture") || fn == QLatin1String("PreviousItem"))
		return in->stepItem(-1), true;
	if (fn == QLatin1String("AudioOn") || fn == QLatin1String("AudioOff"))
		return studio_.setInputMuted(in, fn == QLatin1String("AudioOff")), true;
	if (fn == QLatin1String("Audio"))
		return studio_.setInputMuted(in, !in->isMuted()), true;
	if (fn == QLatin1String("SetVolume"))
		return studio_.setInputVolume(in, float(std::clamp(value.toInt(), 0, 100)) / 100.0f), true;
	return fail(QStringLiteral("Unknown function"));
}

QByteArray WebController::stateXml() const
{
	QByteArray out;
	QXmlStreamWriter x(&out);
	const auto number = [](const Input *in) { return QString::number(in ? in->number() : 0); };
	x.writeStartElement(QStringLiteral("vmix")); // vMix용 도구가 읽는 이름과 같게
	x.writeStartElement(QStringLiteral("inputs"));
	for (const auto &in : studio_.inputs()) {
		x.writeStartElement(QStringLiteral("input"));
		x.writeAttribute(QStringLiteral("number"), number(in.get()));
		x.writeAttribute(QStringLiteral("type"), QString::fromUtf8(Input::kindKey(in->kind())));
		x.writeAttribute(QStringLiteral("title"), QString::fromStdString(in->name()));
		x.writeAttribute(QStringLiteral("state"), in->canPause() && !in->isPaused() ? QStringLiteral("Running") : QStringLiteral("Paused"));
		// 재생 위치는 1초마다 바뀌어 조작 화면을 다시 그리게 하므로 길이만
		x.writeAttribute(QStringLiteral("duration"), QString::number(in->isMedia() ? in->mediaDurationMs() : 0));
		x.writeAttribute(QStringLiteral("loop"), QString::fromLatin1(boolText(in->canLoop() && in->isLooping())));
		if (in->hasAudio()) {
			x.writeAttribute(QStringLiteral("muted"), QString::fromLatin1(boolText(in->isMuted())));
			x.writeAttribute(QStringLiteral("volume"), QString::number(in->volume() * 100, 'f', 1));
		}
		x.writeEndElement();
	}
	x.writeEndElement();
	x.writeStartElement(QStringLiteral("overlays"));
	for (int i = 0; i < Overlays::kCount; ++i) {
		x.writeStartElement(QStringLiteral("overlay"));
		x.writeAttribute(QStringLiteral("number"), QString::number(i + 1));
		if (const Input *in = studio_.overlays().input(i))
			x.writeCharacters(number(in));
		x.writeEndElement();
	}
	x.writeEndElement();
	const auto text = [&x](const char *name, const QString &v) { x.writeTextElement(QString::fromLatin1(name), v); };
	text("preview", number(studio_.switcher().preview()));
	text("active", number(studio_.switcher().program()));
	text("fadeToBlack", QString::fromLatin1(boolText(studio_.switcher().isBlack())));
	text("recording", QString::fromLatin1(boolText(studio_.outputs().isRecording())));
	text("streaming", QString::fromLatin1(boolText(studio_.outputs().isStreaming())));
	text("multiCorder", QString::fromLatin1(boolText(studio_.outputs().isIsoRecording())));
	text("playList", QString::fromLatin1(boolText(studio_.playlist().isRunning())));
	x.writeEndElement();
	return out;
}

} // namespace goyo::core
