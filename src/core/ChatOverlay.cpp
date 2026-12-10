// SPDX-License-Identifier: GPL-2.0-or-later
#include "core/ChatOverlay.h"

#include "core/BrowserPlayer.h"
#include "core/Input.h"
#include "core/Logging.h"
#include "core/SecretStore.h"
#include "core/YouTubeAuth.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QPointer>
#include <QRegularExpression>
#include <QTimer>
#include <QUrl>
#include <QUrlQuery>

#include <util/base.h>
#include <util/platform.h>

#include <algorithm>
#include <cctype>
#include <fstream>
#include <set>
#include <sstream>

namespace goyo::core {

namespace chat_overlay {

namespace {

// 오버레이 페이지 (우리 디자인). 앱이 goyoChat 이벤트로 메시지를 넣는다.
// 주소 설정: style = bubble · plain · card, size = 글자 크기(px), max = 최대 줄 수, hold = 보이는 시간(초, 0이면 계속),
// align = left · right, avatar = 1 · 0, demo = 1이면 샘플 메시지로 미리 보기
constexpr const char *kOverlayHtml = R"HTML(<!DOCTYPE html>
<html><head><meta charset="utf-8"><title>GOYO Chat</title>
<style>
:root{--size:28px}
html,body{margin:0;height:100%;overflow:hidden;background:transparent;font-family:"Pretendard","Malgun Gothic","Apple SD Gothic Neo","Noto Sans KR",sans-serif}
#list{position:fixed;left:2%;top:35%;width:40%;height:60%;overflow:hidden;display:flex;flex-direction:column;justify-content:flex-end;align-items:flex-start;gap:calc(var(--size)*0.4)}
body.right #list{align-items:flex-end}
.msg{display:flex;align-items:flex-start;gap:calc(var(--size)*0.45);max-width:100%;font-size:var(--size);line-height:1.3;
  animation:in .35s cubic-bezier(.2,.9,.3,1.2) both;transition:opacity .5s,transform .5s}
body.right .msg{flex-direction:row-reverse}
.msg.out{opacity:0;transform:translateY(-12px)}
@keyframes in{from{opacity:0;transform:translateY(18px) scale(.96)}to{opacity:1;transform:none}}
.av{flex:none;width:calc(var(--size)*1.5);height:calc(var(--size)*1.5);border-radius:50%;background:#444 center/cover;box-shadow:0 2px 6px rgba(0,0,0,.4)}
body.noav .av{display:none}
.box{min-width:0;overflow-wrap:anywhere}
.name{font-weight:800;margin-right:.45em;white-space:nowrap}
.badge{display:inline-block;font-size:.55em;font-weight:800;padding:.1em .45em;border-radius:.35em;margin-right:.4em;vertical-align:.25em;color:#111}
.b-owner{background:#ffcc33}.b-mod{background:#5ab0ff}.b-member{background:#3ddc84}
.amount{display:block;font-weight:900;font-size:.8em;margin-bottom:.15em}
/* bubble: 반투명 말풍선 */
.bubble .box{background:rgba(18,20,28,.78);color:#fff;padding:.4em .75em;border-radius:1em;border-top-left-radius:.25em;box-shadow:0 4px 14px rgba(0,0,0,.35)}
body.right.bubble .box{border-top-left-radius:1em;border-top-right-radius:.25em}
.bubble .name{display:block;font-size:.75em;margin-bottom:.1em}
/* plain: 배경 없이 외곽선 글자 */
.plain .box{color:#fff;text-shadow:0 0 3px #000,0 0 3px #000,2px 2px 2px #000}
/* card: 밝은 카드 + 색 막대 */
.card .box{background:rgba(255,255,255,.94);color:#1b1d24;padding:.4em .8em;border-radius:.4em;border-left:.3em solid var(--c);box-shadow:0 4px 14px rgba(0,0,0,.25)}
body.right.card .box{border-left:none;border-right:.3em solid var(--c)}
.card .name{display:block;font-size:.72em}
/* original: 유튜브 채팅 창 모양 그대로 (미리 보기용, 실제는 유튜브 창을 연다) */
.original #list{background:#fff;padding:.4em .6em;border-radius:4px}
.original .msg{gap:.6em}
.original .av{width:1.2em;height:1.2em;box-shadow:none}
.original .box{color:#0f0f0f;font-size:.8em}
.original .name{color:#606060!important;font-weight:500;margin-right:.5em}
/* neon: 어두운 바탕 + 빛나는 테두리 */
.neon .box{background:rgba(10,8,30,.82);color:#fff;padding:.4em .75em;border-radius:.6em;border:2px solid var(--c);box-shadow:0 0 12px var(--c),inset 0 0 8px rgba(255,255,255,.08)}
.neon .name{display:block;font-size:.75em;text-shadow:0 0 8px var(--c)}
/* glass: 반투명 유리 */
.glass .box{background:rgba(255,255,255,.2);backdrop-filter:blur(12px);-webkit-backdrop-filter:blur(12px);color:#fff;padding:.4em .8em;border-radius:.9em;border:1px solid rgba(255,255,255,.4);text-shadow:0 1px 2px rgba(0,0,0,.5)}
.glass .name{display:block;font-size:.75em}
/* tag: 이름표 + 어두운 띠 */
.tag .box{color:#fff;background:rgba(0,0,0,.62);padding:.25em .7em .25em .25em;border-radius:.35em}
.tag .name{display:inline-block;background:var(--c);color:#111!important;padding:.1em .55em;margin-right:.55em;border-radius:.25em}
/* line: 색 줄 + 그림자 글자 */
.line .box{color:#fff;padding:.05em .6em;border-left:.25em solid var(--c);text-shadow:0 0 3px #000,0 2px 3px #000}
body.right.line .box{border-left:none;border-right:.25em solid var(--c)}
.line .name{display:block;font-size:.72em}
/* pop: 사람마다 다른 색의 둥근 말풍선 */
.pop .box{background:var(--c);color:#111;padding:.45em .85em;border-radius:1.2em;font-weight:700;box-shadow:0 5px 0 rgba(0,0,0,.25)}
.pop .name{display:block;font-size:.72em;color:#111!important;opacity:.75}
/* 슈퍼챗 */.super .box{background:linear-gradient(135deg,#ff8a00,#e52e71)!important;color:#fff!important;text-shadow:none}
.super .name{color:#fff!important}
.plain .super .box{padding:.3em .7em;border-radius:.5em}
</style></head>
<body><div id="list"></div>
<script>
var q=new URLSearchParams(location.search);
var style=q.get('style')||'bubble', max=parseInt(q.get('max')||'8',10)||8, hold=parseFloat(q.get('hold')||'0')||0;
document.documentElement.style.setProperty('--size',(parseInt(q.get('size')||'28',10)||28)+'px');
document.body.classList.add(style);
var box=document.getElementById('list');['x','y','w','h'].forEach(function(k,i){var v=parseFloat(q.get(k));if(!isNaN(v))box.style[['left','top','width','height'][i]]=v+'%';});
if(q.get('align')==='right')document.body.classList.add('right');
if(q.get('avatar')==='0')document.body.classList.add('noav');
var list=document.getElementById('list');
var colors=['#ff6b6b','#ffa94d','#ffd43b','#69db7c','#38d9a9','#4dabf7','#748ffc','#da77f2','#f783ac','#63e6be'];
function colorOf(n){var h=0;for(var i=0;i<n.length;i++)h=(h*31+n.charCodeAt(i))|0;return colors[Math.abs(h)%colors.length];}
function el(tag,cls,text){var e=document.createElement(tag);if(cls)e.className=cls;if(text!=null)e.textContent=text;return e;}
function removeMsg(m){if(!m.parentNode||m.classList.contains('out'))return;m.classList.add('out');setTimeout(function(){m.remove();},500);}
function add(d){
  if(!d||!d.text&&!d.amount)return;
  var name=d.author||'';
  var m=el('div','msg'+(d.kind==='super'?' super':''));
  var c=d.role==='owner'?'#ffcc33':d.role==='mod'?'#5ab0ff':colorOf(name);
  m.style.setProperty('--c',c);
  var av=el('div','av');if(d.avatar)av.style.backgroundImage='url("'+d.avatar.replace(/"/g,'')+'")';
  var box=el('div','box');
  if(d.amount)box.appendChild(el('span','amount',d.amount));
  var nm=el('span','name');
  if(d.role==='owner')nm.appendChild(el('span','badge b-owner','LIVE'));
  else if(d.role==='mod')nm.appendChild(el('span','badge b-mod','MOD'));
  else if(d.role==='member')nm.appendChild(el('span','badge b-member','MEMBER'));
  nm.appendChild(document.createTextNode(name));nm.style.color=c;
  box.appendChild(nm);
  if(d.text)box.appendChild(el('span','text',d.text));
  m.appendChild(av);m.appendChild(box);
  list.appendChild(m);
  var live=list.querySelectorAll('.msg:not(.out)');
  for(var i=0;i<live.length-max;i++)removeMsg(live[i]);
  if(hold>0)setTimeout(function(){removeMsg(m);},hold*1000);
}
window.addEventListener('goyoChat',function(e){add(e.detail);});
if(q.get('demo')==='1'){
  var demo=[{author:'GOYO',role:'owner',text:'채팅 오버레이 미리 보기입니다'},{author:'시청자1',text:'안녕하세요! 👋'},
    {author:'매니저',role:'mod',text:'채팅 규칙을 지켜 주세요'},{author:'멤버님',role:'member',text:'오늘 방송도 화이팅'},
    {author:'후원자',kind:'super',amount:'₩10,000',text:'항상 잘 보고 있어요!'},{author:'Viewer',text:'Hello from YouTube chat'}];
  var k=0;add(demo[k++]);setInterval(function(){add(demo[k++%demo.length]);},1800);
}
</script></body></html>
)HTML";

std::string encodePath(const std::string &path)
{
	static const char *hex = "0123456789ABCDEF";
	std::string out;
	for (unsigned char c : path) {
		if (c == '\\')
			c = '/';
		if (std::isalnum(c) || c == '/' || c == ':' || c == '-' || c == '_' || c == '.' || c == '~') {
			out += char(c);
		} else {
			out += '%';
			out += hex[c >> 4];
			out += hex[c & 15];
		}
	}
	return out;
}

bool validId(const std::string &id)
{
	if (id.size() != 11)
		return false;
	for (char c : id)
		if (!std::isalnum(static_cast<unsigned char>(c)) && c != '-' && c != '_')
			return false;
	return true;
}

} // namespace

std::string sourceOf(const std::string &url)
{
	const QUrlQuery query(QUrl(QString::fromStdString(url)).query());
	const QString src = query.queryItemValue(QStringLiteral("src"));
	// Original 디자인은 유튜브 채팅 창을 그대로 연다 (D-109)
	if (query.queryItemValue(QStringLiteral("style")) == QLatin1String("original"))
		return "page";
	if (src == QLatin1String("api") || src == QLatin1String("public"))
		return src.toStdString();
	return "page";
}

bool parse(const std::string &url, std::string &videoId, bool *api)
{
	if (url.rfind(kScheme, 0) != 0)
		return false;
	const QUrlQuery query(QUrl(QString::fromStdString(url)).query());
	videoId = query.queryItemValue(QStringLiteral("v")).toStdString();
	if (!validId(videoId))
		videoId.clear();
	if (api) // 앱이 메시지를 넣는 방식 (api · public). 아니면 유튜브 채팅 창 + CSS (page)
		*api = sourceOf(url) != "page";
	return true;
}

// 키 없는 방식 (기본): 유튜브 공식 팝업 채팅 페이지를 열고 우리 템플릿을 CSS로 입힌다
std::string pageCss(const std::string &url)
{
	std::string id;
	bool api = false;
	if (!parse(url, id, &api) || id.empty() || api)
		return {};
	const QUrlQuery q(QUrl(QString::fromStdString(url)).query());
	const QString style = q.queryItemValue(QStringLiteral("style"));
	const int size = std::clamp(q.queryItemValue(QStringLiteral("size")).toInt(), 0, 200);
	const int max = std::clamp(q.queryItemValue(QStringLiteral("max")).toInt(), 0, 100);
	const int hold = std::clamp(q.queryItemValue(QStringLiteral("hold")).toInt(), 0, 3600);
	const bool right = q.queryItemValue(QStringLiteral("align")) == QLatin1String("right");
	const bool avatar = q.queryItemValue(QStringLiteral("avatar")) != QLatin1String("0");
	// 채팅 상자 위치 · 크기 (화면 대비 %)
	const auto pct = [&q](const char *k, double def) {
		bool ok = false;
		const double v = q.queryItemValue(QString::fromLatin1(k)).toDouble(&ok);
		return QString::number(ok ? std::clamp(v, 0.0, 100.0) : def);
	};
	// Original: 꾸미지 않은 유튜브 채팅 창 그대로 (위치 · 크기만, 글 쓰는 칸은 숨김)
	if (style == QLatin1String("original"))
		return QStringLiteral("yt-live-chat-app{position:fixed!important;left:%1%!important;top:%2%!important;width:%3%!important;"
				      "height:%4%!important;min-width:0!important;min-height:0!important}\n"
				      "#input-panel,yt-live-chat-message-input-renderer{display:none!important}\n")
			.arg(pct("x", 2), pct("y", 35), pct("w", 40), pct("h", 60))
			.toStdString();

	QString css = QStringLiteral(R"CSS(
/* GOYO 채팅 템플릿 (유튜브 공식 채팅 창 위에) */
:root{--goyo-size:%1px}
html,body,yt-live-chat-app,yt-live-chat-renderer,yt-live-chat-item-list-renderer,#item-list,#item-scroller,#items,#contents,#chat,#item-offset{background:transparent!important;overflow:hidden!important}
yt-live-chat-header-renderer,#panel-pages,#input-panel,yt-live-chat-ticker-renderer,#ticker,yt-live-chat-banner-manager,#separator,
yt-live-chat-viewer-engagement-message-renderer,yt-live-chat-mode-change-message-renderer,yt-live-chat-restricted-participation-renderer,
#show-more,#menu,#inline-action-button-container,#timestamp,yt-live-chat-placeholder-item-renderer,#reaction-control-panel-overlay,
yt-reaction-control-panel-overlay-view-model,tp-yt-paper-tooltip{display:none!important}
yt-live-chat-app{position:fixed!important;left:%4%!important;top:%5%!important;width:%6%!important;height:%7%!important;min-width:0!important;min-height:0!important}
#item-scroller{padding:0!important}
yt-live-chat-text-message-renderer{font-size:var(--goyo-size)!important;line-height:1.3!important;padding:calc(var(--goyo-size)*.2) 0!important;
  align-items:flex-start!important;animation:goyo-in .35s cubic-bezier(.2,.9,.3,1.2) both%2}
@keyframes goyo-in{from{opacity:0;transform:translateY(18px) scale(.96)}to{opacity:1;transform:none}}
@keyframes goyo-out{to{opacity:0;transform:translateY(-12px)}}
yt-live-chat-text-message-renderer #author-photo{width:calc(var(--goyo-size)*1.5)!important;height:calc(var(--goyo-size)*1.5)!important;
  margin-right:calc(var(--goyo-size)*.45)!important;flex:none!important;box-shadow:0 2px 6px rgba(0,0,0,.4);border-radius:50%;%3}
yt-live-chat-text-message-renderer #author-photo img{width:100%!important;height:100%!important;border-radius:50%}
yt-live-chat-text-message-renderer #content{overflow:visible!important;max-width:100%}
yt-live-chat-text-message-renderer #author-name,yt-live-chat-text-message-renderer #message{font-size:inherit!important;line-height:1.3!important}
yt-live-chat-text-message-renderer #author-name{font-weight:800!important;color:#4dabf7!important;margin-right:.45em}
yt-live-chat-text-message-renderer[author-type="owner"] #author-name{color:#ffcc33!important;background:none!important}
yt-live-chat-text-message-renderer[author-type="moderator"] #author-name{color:#5ab0ff!important}
yt-live-chat-text-message-renderer[author-type="member"] #author-name{color:#3ddc84!important}
yt-live-chat-text-message-renderer #chat-badges img,yt-live-chat-text-message-renderer #chat-badges yt-icon{width:.8em!important;height:.8em!important}
yt-live-chat-text-message-renderer #message img.emoji{width:1.2em!important;height:1.2em!important;vertical-align:middle}
yt-live-chat-paid-message-renderer,yt-live-chat-membership-item-renderer,yt-live-chat-paid-sticker-renderer{font-size:calc(var(--goyo-size)*.8)!important;
  margin:calc(var(--goyo-size)*.2) 0!important;animation:goyo-in .35s both%2}
yt-live-chat-paid-message-renderer #card,yt-live-chat-membership-item-renderer #card{border-radius:.6em!important;box-shadow:0 4px 14px rgba(0,0,0,.35)}
yt-live-chat-paid-message-renderer #message,yt-live-chat-paid-message-renderer #author-name,yt-live-chat-paid-message-renderer #purchase-amount{font-size:inherit!important}
)CSS")
				      .arg(size > 0 ? size : 28)
				      .arg(hold > 0 ? QStringLiteral(",goyo-out .5s ease %1s forwards").arg(hold) : QString())
				      .arg(avatar ? QString() : QStringLiteral("display:none!important"))
				      .arg(pct("x", 2))
				      .arg(pct("y", 35))
				      .arg(pct("w", 40))
				      .arg(pct("h", 60));

	if (style == QLatin1String("plain")) {
		css += QStringLiteral(R"CSS(
yt-live-chat-text-message-renderer #message,yt-live-chat-text-message-renderer #author-name{text-shadow:0 0 3px #000,0 0 3px #000,2px 2px 2px #000}
yt-live-chat-text-message-renderer #message{color:#fff!important}
)CSS");
	} else if (style == QLatin1String("card")) {
		css += QStringLiteral(R"CSS(
yt-live-chat-text-message-renderer #content{background:rgba(255,255,255,.94);color:#1b1d24;padding:.4em .8em;border-radius:.4em;
  border-left:.3em solid #4dabf7;box-shadow:0 4px 14px rgba(0,0,0,.25)}
yt-live-chat-text-message-renderer[author-type="owner"] #content{border-left-color:#ffcc33}
yt-live-chat-text-message-renderer[author-type="moderator"] #content{border-left-color:#5ab0ff}
yt-live-chat-text-message-renderer[author-type="member"] #content{border-left-color:#3ddc84}
yt-live-chat-text-message-renderer #author-chip{display:block!important;font-size:.72em}
yt-live-chat-text-message-renderer #message{display:block!important;color:#1b1d24!important}
)CSS");
	} else { // bubble
		css += QStringLiteral(R"CSS(
yt-live-chat-text-message-renderer #content{background:rgba(18,20,28,.78);padding:.4em .75em;border-radius:1em;border-top-left-radius:.25em;
  box-shadow:0 4px 14px rgba(0,0,0,.35)}
yt-live-chat-text-message-renderer #author-chip{display:block!important;font-size:.75em}
yt-live-chat-text-message-renderer #message{display:block!important;color:#fff!important}
)CSS");
	}
	if (right) // 사진을 오른쪽으로, 줄을 오른쪽에 붙여서
		css += QStringLiteral(R"CSS(
yt-live-chat-text-message-renderer{flex-direction:row-reverse!important;justify-content:flex-start!important}
yt-live-chat-text-message-renderer #author-photo{margin-right:0!important;margin-left:calc(var(--goyo-size)*.45)!important}
yt-live-chat-text-message-renderer #content{margin-left:auto;text-align:right}
)CSS");
	if (max > 0) // 최근 max개만 (예전 것은 숨김)
		css += QStringLiteral("#items > *:nth-last-child(n+%1){display:none!important}\n").arg(max + 1);
	return css.toStdString();
}

std::string pageUrl(const std::string &url)
{
	std::string id;
	bool api = false;
	parse(url, id, &api);
	if (!id.empty() && !api)
		return "https://www.youtube.com/live_chat?is_popout=1&v=" + id;

	const std::string dir = logging::configDir() + "/browser";
	const std::string path = dir + "/chat-overlay.html";
	std::string current;
	{
		std::ifstream in(path, std::ios::binary);
		std::stringstream ss;
		ss << in.rdbuf();
		current = ss.str();
	}
	if (current != kOverlayHtml) {
		os_mkdirs(dir.c_str());
		std::ofstream out(path, std::ios::binary | std::ios::trunc);
		out << kOverlayHtml;
		if (!out)
			blog(LOG_WARNING, "[채팅] 오버레이 페이지를 쓰지 못함: %s", path.c_str());
	}
	// 모양 설정만 넘긴다 (영상 ID 대신 demo)
	QUrlQuery in(QUrl(QString::fromStdString(url)).query());
	QUrlQuery out;
	for (const char *k : {"style", "size", "max", "hold", "align", "avatar", "x", "y", "w", "h", "demo"}) {
		const QString key = QString::fromLatin1(k);
		if (in.hasQueryItem(key))
			out.addQueryItem(key, in.queryItemValue(key));
	}
	if (id.empty())
		out.addQueryItem(QStringLiteral("demo"), QStringLiteral("1"));
	const std::string query = out.toString(QUrl::FullyEncoded).toStdString();
	return "http://absolute/" + encodePath(path.front() == '/' ? path.substr(1) : path) + (query.empty() ? "" : "?" + query);
}

std::string videoIdFrom(const std::string &text)
{
	std::string t = text;
	while (!t.empty() && std::isspace(static_cast<unsigned char>(t.back())))
		t.pop_back();
	while (!t.empty() && std::isspace(static_cast<unsigned char>(t.front())))
		t.erase(t.begin());
	if (validId(t))
		return t;
	std::string id;
	int start = 0;
	if (browser_player::parseYouTube(t, id, start))
		return id;
	if (t.find("://") == std::string::npos && browser_player::parseYouTube("https://" + t, id, start))
		return id;
	return {};
}

} // namespace chat_overlay

namespace {

constexpr const char *kApi = "https://www.googleapis.com/youtube/v3/";

QString apiError(const QByteArray &body, QNetworkReply *reply)
{
	const QJsonObject err = QJsonDocument::fromJson(body).object().value(QStringLiteral("error")).toObject();
	const QString message = err.value(QStringLiteral("message")).toString();
	// errorString()에는 API 키가 든 주소가 들어 있어 로그에 쓰지 않는다
	if (!message.isEmpty())
		return message;
	return QStringLiteral("HTTP %1 (오류 %2)").arg(reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt()).arg(int(reply->error()));
}

} // namespace

YouTubeChat::YouTubeChat(QNetworkAccessManager *net, std::string videoId, YouTubeAuth *auth, QObject *parent)
	: ChatSource(parent),
	  net_(net ? net : new QNetworkAccessManager(this)),
	  auth_(auth),
	  videoId_(std::move(videoId))
{
	blog(LOG_INFO, "[채팅] 유튜브 채팅 받기 시작: %s (%s)", videoId_.empty() ? "내 방송" : videoId_.c_str(), auth ? "로그인" : "API 키");
	QTimer::singleShot(0, this, [this]() { findChat(); });
}

YouTubeChat::~YouTubeChat()
{
	if (reply_) {
		reply_->disconnect(this);
		reply_->abort();
		reply_->deleteLater();
	}
	blog(LOG_INFO, "[채팅] 유튜브 채팅 받기 끝: %s", videoId_.c_str());
}

std::vector<std::string> YouTubeChat::take()
{
	std::vector<std::string> out(queue_.begin(), queue_.end());
	queue_.clear();
	return out;
}

std::string YouTubeChat::key() const
{
	std::string value, error;
	secret::load(chat_overlay::kApiKeySecret, value, error);
	return value;
}

void YouTubeChat::retryLater(const char *what, const QString &detail, int ms)
{
	blog(LOG_WARNING, "[채팅] %s (%s): %s — %d초 뒤 다시", what, videoId_.c_str(), qUtf8Printable(detail), ms / 1000);
	QTimer::singleShot(ms, this, [this]() {
		if (chatId_.empty())
			findChat();
		else
			poll();
	});
}

// 요청 보내기: 로그인이면 접근 토큰을, 아니면 API 키를 붙인다
void YouTubeChat::send(QUrl url, std::function<void(QNetworkReply *)> handle)
{
	const auto go = [this, handle](const QNetworkRequest &req) {
		reply_ = net_->get(req);
		connect(reply_, &QNetworkReply::finished, this, [this, handle]() {
			QNetworkReply *r = reply_;
			reply_ = nullptr;
			r->deleteLater();
			handle(r);
		});
	};
	if (!auth_) {
		const std::string k = key();
		if (k.empty()) {
			retryLater("API 키가 없음", QStringLiteral("입력 추가 › YouTube Chat에서 API 키를 넣으세요"), 30000);
			return;
		}
		QUrlQuery q(url);
		q.addQueryItem(QStringLiteral("key"), QString::fromStdString(k));
		url.setQuery(q);
		go(QNetworkRequest(url));
		return;
	}
	QPointer<YouTubeChat> self(this);
	auth_->accessToken([self, url, go](const std::string &token, const QString &error) {
		if (!self)
			return;
		if (token.empty()) {
			self->retryLater("로그인 토큰 없음", error, 30000);
			return;
		}
		QNetworkRequest req(url);
		req.setRawHeader("Authorization", QByteArray("Bearer ") + QByteArray::fromStdString(token));
		go(req);
	});
}

// 라이브 채팅 ID: 영상 ID가 있으면 그 영상(videos.list), 없으면 로그인한 계정의 지금 방송(liveBroadcasts.list)
void YouTubeChat::findChat()
{
	const bool mine = videoId_.empty();
	if (mine && !auth_)
		return;
	QUrl url(QString::fromLatin1(kApi) + (mine ? QStringLiteral("liveBroadcasts") : QStringLiteral("videos")));
	QUrlQuery q;
	if (mine) {
		q.addQueryItem(QStringLiteral("part"), QStringLiteral("snippet"));
		q.addQueryItem(QStringLiteral("broadcastStatus"), QStringLiteral("active"));
		q.addQueryItem(QStringLiteral("broadcastType"), QStringLiteral("all"));
	} else {
		q.addQueryItem(QStringLiteral("part"), QStringLiteral("liveStreamingDetails"));
		q.addQueryItem(QStringLiteral("id"), QString::fromStdString(videoId_));
	}
	url.setQuery(q);
	send(url, [this, mine](QNetworkReply *r) {
		const QByteArray body = r->readAll();
		if (r->error() != QNetworkReply::NoError) {
			retryLater("채팅 찾기 실패", apiError(body, r), 30000);
			return;
		}
		const QJsonArray items = QJsonDocument::fromJson(body).object().value(QStringLiteral("items")).toArray();
		const QJsonObject first = items.isEmpty() ? QJsonObject() : items.first().toObject();
		const QString chat = mine ? first.value(QStringLiteral("snippet")).toObject().value(QStringLiteral("liveChatId")).toString()
					  : first.value(QStringLiteral("liveStreamingDetails")).toObject().value(QStringLiteral("activeLiveChatId")).toString();
		if (chat.isEmpty()) {
			retryLater("라이브 채팅이 없음", QStringLiteral("방송 중인 영상인지, 채팅이 켜져 있는지 확인"), 30000);
			return;
		}
		chatId_ = chat.toStdString();
		pageToken_.clear();
		first_ = true;
		blog(LOG_INFO, "[채팅] 라이브 채팅 연결: %s", videoId_.c_str());
		poll();
	});
}

// 새 메시지 (liveChatMessages.list). 유튜브가 알려 주는 간격(pollingIntervalMillis)대로 부른다
void YouTubeChat::poll()
{
	QUrl url(QString::fromLatin1(kApi) + QStringLiteral("liveChat/messages"));
	QUrlQuery q;
	q.addQueryItem(QStringLiteral("liveChatId"), QString::fromStdString(chatId_));
	q.addQueryItem(QStringLiteral("part"), QStringLiteral("snippet,authorDetails"));
	q.addQueryItem(QStringLiteral("maxResults"), QStringLiteral("200"));
	if (!pageToken_.empty())
		q.addQueryItem(QStringLiteral("pageToken"), QString::fromStdString(pageToken_));
	url.setQuery(q);
	send(url, [this](QNetworkReply *r) {
		const QByteArray body = r->readAll();
		const int status = r->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
		if (r->error() != QNetworkReply::NoError) {
			if (status == 403 || status == 404) { // 방송이 끝났거나 채팅이 닫힘: 처음부터 다시 찾는다
				chatId_.clear();
				retryLater("채팅 받기 멈춤", apiError(body, r), 60000);
			} else {
				retryLater("채팅 받기 실패", apiError(body, r), 10000);
			}
			return;
		}
		const QJsonObject root = QJsonDocument::fromJson(body).object();
		pageToken_ = root.value(QStringLiteral("nextPageToken")).toString().toStdString();
		const QJsonArray items = root.value(QStringLiteral("items")).toArray();
		// 처음 연결했을 때는 지난 메시지 중 마지막 5개만
		const int skip = first_ ? std::max(0, int(items.size()) - 5) : 0;
		first_ = false;
		for (int i = skip; i < items.size(); ++i) {
			const QJsonObject item = items[i].toObject();
			const QJsonObject s = item.value(QStringLiteral("snippet")).toObject();
			const QJsonObject a = item.value(QStringLiteral("authorDetails")).toObject();
			const QString type = s.value(QStringLiteral("type")).toString();
			QJsonObject m;
			m[QStringLiteral("id")] = item.value(QStringLiteral("id")).toString();
			m[QStringLiteral("author")] = a.value(QStringLiteral("displayName")).toString();
			m[QStringLiteral("avatar")] = a.value(QStringLiteral("profileImageUrl")).toString();
			m[QStringLiteral("text")] = s.value(QStringLiteral("displayMessage")).toString();
			m[QStringLiteral("role")] = a.value(QStringLiteral("isChatOwner")).toBool()       ? QStringLiteral("owner")
						    : a.value(QStringLiteral("isChatModerator")).toBool() ? QStringLiteral("mod")
						    : a.value(QStringLiteral("isChatSponsor")).toBool()   ? QStringLiteral("member")
													  : QString();
			if (type == QLatin1String("superChatEvent")) {
				const QJsonObject d = s.value(QStringLiteral("superChatDetails")).toObject();
				m[QStringLiteral("kind")] = QStringLiteral("super");
				m[QStringLiteral("amount")] = d.value(QStringLiteral("amountDisplayString")).toString();
				m[QStringLiteral("text")] = d.value(QStringLiteral("userComment")).toString();
			} else if (type == QLatin1String("superStickerEvent")) {
				const QJsonObject d = s.value(QStringLiteral("superStickerDetails")).toObject();
				m[QStringLiteral("kind")] = QStringLiteral("super");
				m[QStringLiteral("amount")] = d.value(QStringLiteral("amountDisplayString")).toString();
			} else if (type != QLatin1String("textMessageEvent") && type != QLatin1String("newSponsorEvent") &&
				   type != QLatin1String("memberMilestoneChatEvent")) {
				continue; // 삭제 · 차단 · 투표 같은 알림은 그리지 않는다
			}
			queue_.push_back(QJsonDocument(m).toJson(QJsonDocument::Compact).toStdString());
		}
		while (queue_.size() > 200)
			queue_.pop_front();
		const int wait = std::clamp(root.value(QStringLiteral("pollingIntervalMillis")).toInt(5000), 2000, 30000);
		QTimer::singleShot(wait, this, [this]() { poll(); });
	});
}

ChatFeeds::ChatFeeds(QObject *parent) : QObject(parent), net_(new QNetworkAccessManager(this)) {}

ChatFeeds::~ChatFeeds() = default;

void ChatFeeds::restart()
{
	chats_.clear();
}

void ChatFeeds::sync(const std::vector<std::unique_ptr<Input>> &inputs, const std::vector<std::pair<std::string, obs_source_t *>> &extra)
{
	// "방식|영상 ID"별로 이번에 받은 메시지
	std::map<std::string, std::vector<std::string>> fresh;
	for (auto &[key, chat] : chats_)
		fresh[key] = chat->take();
	std::set<std::string> wanted;
	for (const auto &in : inputs) {
		std::string id;
		bool fed = false;
		const std::string url = in->userUrl();
		if (!chat_overlay::parse(url, id, &fed) || id.empty() || !fed)
			continue; // page 방식은 유튜브 채팅 창이 직접 받는다
		const std::string key = chat_overlay::sourceOf(url) + "|" + id;
		wanted.insert(key);
		if (auto it = fresh.find(key); it != fresh.end())
			for (const std::string &json : it->second)
				in->sendPageEvent("goyoChat", json);
	}
	for (const auto &[url, src] : extra) {
		std::string id;
		bool fed = false;
		if (!src || !chat_overlay::parse(url, id, &fed) || id.empty() || !fed)
			continue;
		const std::string key = chat_overlay::sourceOf(url) + "|" + id;
		wanted.insert(key);
		proc_handler_t *ph = obs_source_get_proc_handler(src);
		if (auto it = fresh.find(key); ph && it != fresh.end())
			for (const std::string &json : it->second) {
				calldata_t cd = {};
				calldata_set_string(&cd, "eventName", "goyoChat");
				calldata_set_string(&cd, "jsonString", json.c_str());
				proc_handler_call(ph, "javascript_event", &cd);
				calldata_free(&cd);
			}
	}
	// 없어진 입력의 받기는 멈추고, 새 입력은 받기 시작
	for (auto it = chats_.begin(); it != chats_.end();)
		it = wanted.count(it->first) ? std::next(it) : chats_.erase(it);
	for (const std::string &key : wanted) {
		if (chats_.count(key))
			continue;
		const std::string id = key.substr(key.find('|') + 1);
		if (key.rfind("api|", 0) == 0)
			chats_[key] = std::make_unique<YouTubeChat>(net_, id, nullptr, this);
		else
			chats_[key] = std::make_unique<YouTubePublicChat>(id, this);
	}
}

// ---- 키 · 로그인 없이 읽기 (D-108) ----

namespace {

constexpr const char *kUserAgent = "Mozilla/5.0 (Windows NT 10.0; Win64; x64) AppleWebKit/537.36 (KHTML, like Gecko) Chrome/131.0 Safari/537.36";

QNetworkRequest browserRequest(const QUrl &url)
{
	QNetworkRequest req(url);
	req.setRawHeader("User-Agent", kUserAgent);
	req.setRawHeader("Accept-Language", "ko-KR,ko;q=0.9,en;q=0.8");
	return req;
}

QString runsText(const QJsonObject &message)
{
	if (message.contains(QStringLiteral("simpleText")))
		return message.value(QStringLiteral("simpleText")).toString();
	QString out;
	for (const QJsonValue &v : message.value(QStringLiteral("runs")).toArray()) {
		const QJsonObject run = v.toObject();
		if (run.contains(QStringLiteral("text"))) {
			out += run.value(QStringLiteral("text")).toString();
		} else if (run.contains(QStringLiteral("emoji"))) {
			const QJsonObject e = run.value(QStringLiteral("emoji")).toObject();
			const QJsonArray shortcuts = e.value(QStringLiteral("shortcuts")).toArray();
			out += e.value(QStringLiteral("isCustomEmoji")).toBool() && !shortcuts.isEmpty() ? shortcuts.first().toString()
													 : e.value(QStringLiteral("emojiId")).toString();
		}
	}
	return out;
}

// 이어받기 토큰과 다음 요청까지 기다릴 시간
QString continuationOf(const QJsonArray &continuations, int *timeoutMs)
{
	for (const QJsonValue &v : continuations) {
		const QJsonObject c = v.toObject();
		for (const QString &k : c.keys()) {
			const QJsonObject d = c.value(k).toObject();
			const QString token = d.value(QStringLiteral("continuation")).toString();
			if (!token.isEmpty()) {
				if (timeoutMs)
					*timeoutMs = d.value(QStringLiteral("timeoutMs")).toInt(5000);
				return token;
			}
		}
	}
	return {};
}

} // namespace

YouTubePublicChat::YouTubePublicChat(std::string videoId, QObject *parent)
	: ChatSource(parent),
	  net_(new QNetworkAccessManager(this)),
	  videoId_(std::move(videoId))
{
	blog(LOG_INFO, "[채팅] 유튜브 채팅 읽기 시작 (공개 채팅): %s", videoId_.c_str());
	status_ = QStringLiteral("Connecting…");
	QTimer::singleShot(0, this, [this]() { load(); });
}

YouTubePublicChat::~YouTubePublicChat()
{
	if (reply_) {
		reply_->disconnect(this);
		reply_->abort();
		reply_->deleteLater();
	}
	blog(LOG_INFO, "[채팅] 유튜브 채팅 읽기 끝: %s", videoId_.c_str());
}

std::vector<std::string> YouTubePublicChat::take()
{
	std::vector<std::string> out(queue_.begin(), queue_.end());
	queue_.clear();
	return out;
}

void YouTubePublicChat::later(int ms, bool reload, const QString &why)
{
	if (!why.isEmpty()) {
		status_ = why;
		blog(LOG_WARNING, "[채팅] %s (%s) — %d초 뒤 다시", qUtf8Printable(why), videoId_.c_str(), ms / 1000);
	}
	QTimer::singleShot(ms, this, [this, reload]() {
		if (reload || continuation_.isEmpty())
			load();
		else
			poll();
	});
}

// 팝업 채팅 페이지에서 처음 메시지 · 버전 · 이어받기 토큰
void YouTubePublicChat::load()
{
	const QUrl url(QStringLiteral("https://www.youtube.com/live_chat?is_popout=1&v=") + QString::fromStdString(videoId_));
	reply_ = net_->get(browserRequest(url));
	connect(reply_, &QNetworkReply::finished, this, [this]() {
		QNetworkReply *r = reply_;
		reply_ = nullptr;
		r->deleteLater();
		if (r->error() != QNetworkReply::NoError) {
			later(15000, true, QStringLiteral("Could not open the chat (HTTP %1)").arg(r->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt()));
			return;
		}
		const QString html = QString::fromUtf8(r->readAll());
		static const QRegularExpression verRe(QStringLiteral("\"clientVersion\":\"([^\"]+)\""));
		static const QRegularExpression dataRe(QStringLiteral("(?:window\\[\"ytInitialData\"\\]|var ytInitialData)\\s*=\\s*(\\{.+?\\});\\s*</script>"),
						       QRegularExpression::DotMatchesEverythingOption);
		version_ = verRe.match(html).captured(1);
		const QJsonObject data = QJsonDocument::fromJson(dataRe.match(html).captured(1).toUtf8()).object();
		const QJsonObject renderer = data.value(QStringLiteral("contents")).toObject().value(QStringLiteral("liveChatRenderer")).toObject();
		continuation_ = continuationOf(renderer.value(QStringLiteral("continuations")).toArray(), nullptr);
		if (renderer.isEmpty() || continuation_.isEmpty() || version_.isEmpty()) {
			later(30000, true, QStringLiteral("No live chat yet (is the stream live with chat on?)"));
			return;
		}
		status_ = QStringLiteral("Connected");
		// 기본으로 열리는 "주요 채팅"은 일부 댓글을 거른다. 메뉴의 둘째 항목 "실시간 채팅"(모든 댓글)으로 바꿔 읽는다
		const QJsonArray menu = renderer.value(QStringLiteral("header")).toObject().value(QStringLiteral("liveChatHeaderRenderer")).toObject()
						.value(QStringLiteral("viewSelector")).toObject().value(QStringLiteral("sortFilterSubMenuRenderer")).toObject()
						.value(QStringLiteral("subMenuItems")).toArray();
		const QString all = menu.size() >= 2 ? menu[1].toObject().value(QStringLiteral("continuation")).toObject()
							      .value(QStringLiteral("reloadContinuationData")).toObject()
							      .value(QStringLiteral("continuation")).toString()
						     : QString();
		if (!all.isEmpty()) {
			continuation_ = all;
			firstPoll_ = true; // 처음 받는 묶음은 지난 댓글: 마지막 5개만
			blog(LOG_INFO, "[채팅] 공개 채팅 연결 (실시간 채팅): %s", videoId_.c_str());
			later(200, false, {});
			return;
		}
		blog(LOG_INFO, "[채팅] 공개 채팅 연결: %s", videoId_.c_str());
		addActions(renderer.value(QStringLiteral("actions")).toArray(), true);
		later(1500, false, {});
	});
}

void YouTubePublicChat::poll()
{
	QJsonObject client;
	client[QStringLiteral("clientName")] = QStringLiteral("WEB");
	client[QStringLiteral("clientVersion")] = version_;
	QJsonObject context;
	context[QStringLiteral("client")] = client;
	QJsonObject body;
	body[QStringLiteral("context")] = context;
	body[QStringLiteral("continuation")] = continuation_;
	QNetworkRequest req = browserRequest(QUrl(QStringLiteral("https://www.youtube.com/youtubei/v1/live_chat/get_live_chat?prettyPrint=false")));
	req.setHeader(QNetworkRequest::ContentTypeHeader, QStringLiteral("application/json"));
	reply_ = net_->post(req, QJsonDocument(body).toJson(QJsonDocument::Compact));
	connect(reply_, &QNetworkReply::finished, this, [this]() {
		QNetworkReply *r = reply_;
		reply_ = nullptr;
		r->deleteLater();
		if (r->error() != QNetworkReply::NoError) {
			later(10000, true, QStringLiteral("Chat read failed (HTTP %1)").arg(r->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt()));
			return;
		}
		const QJsonObject lc = QJsonDocument::fromJson(r->readAll()).object().value(QStringLiteral("continuationContents")).toObject()
					       .value(QStringLiteral("liveChatContinuation")).toObject();
		int timeout = 5000;
		const QString next = continuationOf(lc.value(QStringLiteral("continuations")).toArray(), &timeout);
		if (next.isEmpty()) { // 방송이 끝났거나 채팅이 닫힘
			continuation_.clear();
			later(30000, true, QStringLiteral("Live chat ended or closed"));
			return;
		}
		continuation_ = next;
		status_ = QStringLiteral("Connected");
		addActions(lc.value(QStringLiteral("actions")).toArray(), firstPoll_);
		firstPoll_ = false;
		later(std::clamp(timeout, 1500, 10000), false, {});
	});
}

void YouTubePublicChat::addActions(const QJsonArray &actions, bool initial)
{
	std::vector<QJsonObject> found;
	for (const QJsonValue &v : actions) {
		const QJsonObject item = v.toObject().value(QStringLiteral("addChatItemAction")).toObject().value(QStringLiteral("item")).toObject();
		if (item.isEmpty())
			continue;
		const QString type = item.keys().value(0);
		const QJsonObject x = item.value(type).toObject();
		const QString id = x.value(QStringLiteral("id")).toString();
		if (id.isEmpty() || std::find(seen_.begin(), seen_.end(), id) != seen_.end())
			continue;
		QJsonObject m;
		m[QStringLiteral("id")] = id;
		m[QStringLiteral("author")] = x.value(QStringLiteral("authorName")).toObject().value(QStringLiteral("simpleText")).toString();
		const QJsonArray photos = x.value(QStringLiteral("authorPhoto")).toObject().value(QStringLiteral("thumbnails")).toArray();
		if (!photos.isEmpty())
			m[QStringLiteral("avatar")] = photos.last().toObject().value(QStringLiteral("url")).toString();
		QString role;
		for (const QJsonValue &b : x.value(QStringLiteral("authorBadges")).toArray()) {
			const QJsonObject badge = b.toObject().value(QStringLiteral("liveChatAuthorBadgeRenderer")).toObject();
			const QString icon = badge.value(QStringLiteral("icon")).toObject().value(QStringLiteral("iconType")).toString();
			if (icon == QLatin1String("OWNER"))
				role = QStringLiteral("owner");
			else if (icon == QLatin1String("MODERATOR") && role.isEmpty())
				role = QStringLiteral("mod");
			else if (badge.contains(QStringLiteral("customThumbnail")) && role.isEmpty())
				role = QStringLiteral("member");
		}
		if (!role.isEmpty())
			m[QStringLiteral("role")] = role;
		if (type == QLatin1String("liveChatTextMessageRenderer")) {
			m[QStringLiteral("text")] = runsText(x.value(QStringLiteral("message")).toObject());
		} else if (type == QLatin1String("liveChatPaidMessageRenderer") || type == QLatin1String("liveChatPaidStickerRenderer")) {
			m[QStringLiteral("kind")] = QStringLiteral("super");
			m[QStringLiteral("amount")] = x.value(QStringLiteral("purchaseAmountText")).toObject().value(QStringLiteral("simpleText")).toString();
			m[QStringLiteral("text")] = runsText(x.value(QStringLiteral("message")).toObject());
		} else if (type == QLatin1String("liveChatMembershipItemRenderer")) {
			m[QStringLiteral("role")] = QStringLiteral("member");
			QString text = runsText(x.value(QStringLiteral("headerSubtext")).toObject());
			if (const QString msg = runsText(x.value(QStringLiteral("message")).toObject()); !msg.isEmpty())
				text += QStringLiteral(" · ") + msg;
			m[QStringLiteral("text")] = text;
		} else {
			continue; // 알림 · 배너 등은 그리지 않는다
		}
		seen_.push_back(id);
		found.push_back(m);
	}
	while (seen_.size() > 2000)
		seen_.pop_front();
	// 처음 연결했을 때는 지난 메시지 중 마지막 5개만
	const size_t skip = initial && found.size() > 5 ? found.size() - 5 : 0;
	for (size_t i = skip; i < found.size(); ++i)
		queue_.push_back(QJsonDocument(found[i]).toJson(QJsonDocument::Compact).toStdString());
	while (queue_.size() > 300)
		queue_.pop_front();
}
} // namespace goyo::core
