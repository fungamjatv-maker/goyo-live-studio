// SPDX-License-Identifier: GPL-2.0-or-later
// 유튜브 라이브 채팅 오버레이 (D-106).
// 웹 브라우저 입력의 주소가 goyo-chat://youtube?v=영상ID&style=… 이면 앱이 만든 오버레이 페이지를 띄우고,
// 앱이 YouTube Data API(liveChatMessages.list, API 키)로 채팅을 받아 페이지에 goyoChat 이벤트로 넣는다.
// API 키는 비밀값 저장소(자격 증명 관리자 · 키체인)에만 둔다. 페이지 주소나 프로젝트 파일에는 넣지 않는다.
#pragma once

#include <QObject>

#include <deque>
#include <functional>
#include <map>
#include <memory>
#include <string>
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

// goyo-chat 주소면 true. videoId = 영상 ID (비어 있으면 샘플 메시지로 미리 보기).
// api = 주소에 src=api가 있으면 API 키로 받는 방식, 없으면 키 없는 방식(유튜브 공식 채팅 창 + 템플릿 CSS, 기본)
bool parse(const std::string &url, std::string &videoId, bool *api = nullptr);
// 엔진에 넣을 주소: 키 없는 방식이면 유튜브 팝업 채팅 주소, 아니면 앱이 쓴 오버레이 페이지(http://absolute/…)
std::string pageUrl(const std::string &url);
// 키 없는 방식일 때 채팅 창에 입힐 템플릿 CSS (아니면 빈 문자열)
std::string pageCss(const std::string &url);
// 사용자가 적은 유튜브 주소 · 영상 ID에서 영상 ID (못 찾으면 빈 문자열)
std::string videoIdFrom(const std::string &text);

} // namespace chat_overlay

// 영상 하나의 채팅 받기 (UI 스레드에서만 쓴다). goyo-core는 moc를 쓰지 않아 시그널 없이 람다만 쓴다
class YouTubeChat : public QObject {
public:
	// net이 없으면 따로 만든다. auth가 있으면 로그인한 계정으로 (videoId가 비면 그 계정의 지금 방송), 없으면 API 키로
	YouTubeChat(QNetworkAccessManager *net, std::string videoId, YouTubeAuth *auth = nullptr, QObject *parent = nullptr);
	~YouTubeChat() override;
	const std::string &videoId() const { return videoId_; }
	// 새로 받은 메시지(JSON 글)를 꺼낸다
	std::vector<std::string> take();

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
	void sync(const std::vector<std::unique_ptr<Input>> &inputs);
	// API 키를 바꾼 뒤: 받기를 처음부터 다시
	void restart();

private:
	QNetworkAccessManager *net_;
	std::map<std::string, std::unique_ptr<YouTubeChat>> chats_; // 영상 ID별
};

} // namespace goyo::core
