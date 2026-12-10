// SPDX-License-Identifier: GPL-2.0-or-later
#include "core/ChatOverlay.h"

#include "core/BrowserPlayer.h"
#include "core/Input.h"
#include "core/Logging.h"
#include "core/SecretStore.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QPointer>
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
#list{position:fixed;left:40px;right:40px;bottom:40px;display:flex;flex-direction:column;align-items:flex-start;gap:calc(var(--size)*0.4)}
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
/* 슈퍼챗 */
.super .box{background:linear-gradient(135deg,#ff8a00,#e52e71)!important;color:#fff!important;text-shadow:none}
.super .name{color:#fff!important}
.plain .super .box{padding:.3em .7em;border-radius:.5em}
</style></head>
<body><div id="list"></div>
<script>
var q=new URLSearchParams(location.search);
var style=q.get('style')||'bubble', max=parseInt(q.get('max')||'8',10)||8, hold=parseFloat(q.get('hold')||'0')||0;
document.documentElement.style.setProperty('--size',(parseInt(q.get('size')||'28',10)||28)+'px');
document.body.classList.add(style);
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

bool parse(const std::string &url, std::string &videoId)
{
	if (url.rfind(kScheme, 0) != 0)
		return false;
	const QUrlQuery query(QUrl(QString::fromStdString(url)).query());
	videoId = query.queryItemValue(QStringLiteral("v")).toStdString();
	if (!validId(videoId))
		videoId.clear();
	return true;
}

std::string pageUrl(const std::string &url)
{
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
	for (const char *k : {"style", "size", "max", "hold", "align", "avatar"}) {
		const QString key = QString::fromLatin1(k);
		if (in.hasQueryItem(key))
			out.addQueryItem(key, in.queryItemValue(key));
	}
	std::string id;
	parse(url, id);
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

YouTubeChat::YouTubeChat(QNetworkAccessManager *net, std::string videoId, QObject *parent)
	: QObject(parent),
	  net_(net),
	  videoId_(std::move(videoId))
{
	blog(LOG_INFO, "[채팅] 유튜브 채팅 받기 시작: %s", videoId_.c_str());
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

// 영상의 라이브 채팅 ID (videos.list, 1단위)
void YouTubeChat::findChat()
{
	const std::string k = key();
	if (k.empty()) {
		retryLater("API 키가 없음", QStringLiteral("입력 추가 › YouTube Chat에서 API 키를 넣으세요"), 30000);
		return;
	}
	QUrl url(QString::fromLatin1(kApi) + QStringLiteral("videos"));
	QUrlQuery q;
	q.addQueryItem(QStringLiteral("part"), QStringLiteral("liveStreamingDetails"));
	q.addQueryItem(QStringLiteral("id"), QString::fromStdString(videoId_));
	q.addQueryItem(QStringLiteral("key"), QString::fromStdString(k));
	url.setQuery(q);
	reply_ = net_->get(QNetworkRequest(url));
	connect(reply_, &QNetworkReply::finished, this, [this]() {
		QNetworkReply *r = reply_;
		reply_ = nullptr;
		r->deleteLater();
		const QByteArray body = r->readAll();
		if (r->error() != QNetworkReply::NoError) {
			retryLater("채팅 찾기 실패", apiError(body, r), 30000);
			return;
		}
		const QJsonArray items = QJsonDocument::fromJson(body).object().value(QStringLiteral("items")).toArray();
		const QString chat = items.isEmpty() ? QString()
						     : items.first().toObject().value(QStringLiteral("liveStreamingDetails")).toObject()
							       .value(QStringLiteral("activeLiveChatId")).toString();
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
	q.addQueryItem(QStringLiteral("key"), QString::fromStdString(key()));
	url.setQuery(q);
	reply_ = net_->get(QNetworkRequest(url));
	connect(reply_, &QNetworkReply::finished, this, [this]() {
		QNetworkReply *r = reply_;
		reply_ = nullptr;
		r->deleteLater();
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

void ChatFeeds::sync(const std::vector<std::unique_ptr<Input>> &inputs)
{
	// 영상 ID별로 이번에 받은 메시지
	std::map<std::string, std::vector<std::string>> fresh;
	for (auto &[id, chat] : chats_)
		fresh[id] = chat->take();
	std::set<std::string> wanted;
	for (const auto &in : inputs) {
		std::string id;
		if (!chat_overlay::parse(in->userUrl(), id) || id.empty())
			continue;
		wanted.insert(id);
		if (auto it = fresh.find(id); it != fresh.end())
			for (const std::string &json : it->second)
				in->sendPageEvent("goyoChat", json);
	}
	// 없어진 입력의 받기는 멈추고, 새 입력은 받기 시작
	for (auto it = chats_.begin(); it != chats_.end();)
		it = wanted.count(it->first) ? std::next(it) : chats_.erase(it);
	for (const std::string &id : wanted)
		if (!chats_.count(id))
			chats_[id] = std::make_unique<YouTubeChat>(net_, id, this);
}

} // namespace goyo::core
