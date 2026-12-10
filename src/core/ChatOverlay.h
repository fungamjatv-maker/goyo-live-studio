// SPDX-License-Identifier: GPL-2.0-or-later
// 유튜브 라이브 채팅 오버레이 (D-106).
// 웹 브라우저 입력의 주소가 goyo-chat://youtube?v=영상ID&style=… 이면 앱이 만든 오버레이 페이지를 띄우고,
// 앱이 YouTube Data API(liveChatMessages.list, API 키)로 채팅을 받아 페이지에 goyoChat 이벤트로 넣는다.
// API 키는 비밀값 저장소(자격 증명 관리자 · 키체인)에만 둔다. 페이지 주소나 프로젝트 파일에는 넣지 않는다.
#pragma once

#include <QObject>

#include <obs.h>

#include <deque>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <utility>
#include <vector>

class QNetworkAccessManager;
class QNetworkReply;
class QUrl;

namespace goyo::core {

class Input;
class YouTubeAuth;

namespace chat_overlay {

// 비밀값 저장소의 API 키 이름
constexpr const char *kApiKeySecret = "youtube-data-api-key";
// 오버레이 주소의 앞부분
constexpr const char *kScheme = "goyo-chat://youtube";

// 채팅을 받는 방식: "public" = 유튜브 공개 채팅 데이터를 앱이 읽음 (키 · 로그인 없음, 기본),
// "api" = YouTube Data API 키, "page" = 유튜브 채팅 창을 그대로 열고 CSS만 입힘 (src가 없을 때, 처음 방식)
std::string sourceOf(const std::string &url);
// goyo-chat 주소면 true. videoId = 영상 ID (비어 있으면 샘플 메시지로 미리 보기).
// api = 앱이 메시지를 받아 오버레이 페이지에 넣는 방식이면 true (sourceOf가 api · public)
bool parse(const std::string &url, std::string &videoId, bool *api = nullptr);
// 엔진에 넣을 주소: 키 없는 방식이면 유튜브 팝업 채팅 주소, 아니면 앱이 쓴 오버레이 페이지(http://absolute/…)
std::string pageUrl(const std::string &url);
// 키 없는 방식일 때 채팅 창에 입힐 템플릿 CSS (아니면 빈 문자열)
std::string pageCss(const std::string &url);
// 사용자가 적은 유튜브 주소 · 영상 ID에서 영상 ID (못 찾으면 빈 문자열)
std::string videoIdFrom(const std::string &text);

} // namespace chat_overlay

// 채팅 받기 공통 (UI 스레드에서만 쓴다). goyo-core는 moc를 쓰지 않아 시그널 없이 람다만 쓴다.
// 메시지 JSON: id · author · avatar · text · role(owner · mod · member) · kind(super) · amount
class ChatSource : public QObject {
public:
	using QObject::QObject;
	// 새로 받은 메시지(JSON 글)를 꺼낸다
	virtual std::vector<std::string> take() = 0;
	// 지금 상태 한 줄 (화면 표시용)
	const QString &status() const { return status_; }

protected:
	QString status_;
};

// 키 · 로그인 없이: 유튜브 팝업 채팅 창이 쓰는 공개 채팅 데이터(youtubei live_chat)를 직접 읽는다 (D-108).
// 공식 API가 아니어서 유튜브가 바꾸면 고쳐야 한다
class YouTubePublicChat : public ChatSource {
public:
	YouTubePublicChat(std::string videoId, QObject *parent = nullptr);
	~YouTubePublicChat() override;
	std::vector<std::string> take() override;

private:
	void load();
	void poll();
	void later(int ms, bool reload, const QString &why);
	void addActions(const class QJsonArray &actions, bool initial);

	QNetworkAccessManager *net_;
	std::string videoId_;
	QString version_, continuation_;
	bool firstPoll_ = false;
	std::deque<std::string> queue_;
	std::deque<QString> seen_;
	QNetworkReply *reply_ = nullptr;
};

// 영상 하나의 채팅 받기 (YouTube Data API: API 키 또는 로그인)
class YouTubeChat : public ChatSource {
public:
	// net이 없으면 따로 만든다. auth가 있으면 로그인한 계정으로 (videoId가 비면 그 계정의 지금 방송), 없으면 API 키로
	YouTubeChat(QNetworkAccessManager *net, std::string videoId, YouTubeAuth *auth = nullptr, QObject *parent = nullptr);
	~YouTubeChat() override;
	const std::string &videoId() const { return videoId_; }
	std::vector<std::string> take() override;

private:
	void send(QUrl url, std::function<void(QNetworkReply *)> handle);
	void findChat();
	void poll();
	void retryLater(const char *what, const QString &detail, int ms);
	std::string key() const;

	QNetworkAccessManager *net_;
	YouTubeAuth *auth_ = nullptr;
	std::string videoId_;
	std::string chatId_;
	std::string pageToken_;
	bool first_ = true;
	std::deque<std::string> queue_;
	QNetworkReply *reply_ = nullptr;
};

// 채팅 오버레이 입력마다 받은 채팅을 페이지에 넣는다. 1초마다 sync를 부른다
class ChatFeeds : public QObject {
public:
	explicit ChatFeeds(QObject *parent = nullptr);
	~ChatFeeds() override;
	// extra: 입력이 아닌 채팅 페이지 (채팅 입력 주소, 브라우저 소스). 세로 화면의 채팅 (D-113)
	void sync(const std::vector<std::unique_ptr<Input>> &inputs,
		  const std::vector<std::pair<std::string, obs_source_t *>> &extra = {});
	// API 키를 바꾼 뒤: 받기를 처음부터 다시
	void restart();

private:
	QNetworkAccessManager *net_;
	std::map<std::string, std::unique_ptr<ChatSource>> chats_; // "방식|영상 ID"별
};

} // namespace goyo::core
