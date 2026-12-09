// SPDX-License-Identifier: GPL-2.0-or-later
#include "core/BrowserPlayer.h"

#include "core/Logging.h"

#include <util/base.h>
#include <util/platform.h>

#include <cctype>
#include <cstdio>
#include <fstream>
#include <sstream>

namespace goyo::core::browser_player {

namespace {

// 재생 페이지. obs-browser가 보내는 obsSourceActiveChanged(장면이 출력에 올라감/내려감)와
// 앱이 1초마다 보내는 goyoActive(처음 상태 맞추기)를 받아, 출력에 올라가면 재생, 내려가면 일시정지한다.
// 상태가 바뀔 때만 움직이므로 방송 중에 화면을 눌러 멈춘 것은 그대로 둔다.
constexpr const char *kPlayerHtml = R"HTML(<!DOCTYPE html>
<html><head><meta charset="utf-8"><title>GOYO YouTube</title>
<style>html,body{margin:0;height:100%;overflow:hidden;background:#000}#p{position:fixed;inset:0;width:100%;height:100%}</style>
</head><body><div id="p"></div>
<script>
var q = new URLSearchParams(location.search);
var vid = q.get('v') || '';
var start = parseInt(q.get('t') || '0', 10) || 0;
var player = null, ready = false, active = null, wantPlay = false;

function apply() {
  if (!ready) return;
  if (wantPlay) { player.playVideo(); } else { player.pauseVideo(); }
}
function setActive(on) {
  on = !!on;
  if (active === on) return;   // 바뀔 때만
  active = on;
  wantPlay = on;
  apply();
}
window.addEventListener('obsSourceActiveChanged', function (e) { setActive(e.detail && e.detail.active); });
window.addEventListener('goyoActive', function (e) { setActive(e.detail && e.detail.active); });

function onYouTubeIframeAPIReady() {
  player = new YT.Player('p', {
    videoId: vid,
    playerVars: { autoplay: 0, controls: 1, rel: 0, playsinline: 1, fs: 0, iv_load_policy: 3, start: start },
    events: {
      onReady: function () {
        ready = true;
        player.unMute();
        player.setVolume(100);
        if (wantPlay) player.playVideo();
      }
    }
  });
}
</script>
<script src="https://www.youtube.com/iframe_api"></script>
</body></html>
)HTML";

// 1h2m3s / 90 / 90s 형식의 시작 시간
int parseTime(const std::string &t)
{
	int total = 0, num = 0;
	bool any = false;
	for (char c : t) {
		if (std::isdigit(static_cast<unsigned char>(c))) {
			num = num * 10 + (c - '0');
			any = true;
		} else if (c == 'h') {
			total += num * 3600, num = 0;
		} else if (c == 'm') {
			total += num * 60, num = 0;
		} else if (c == 's') {
			total += num, num = 0;
		} else {
			break;
		}
	}
	return any ? total + num : 0;
}

std::string queryValue(const std::string &query, const std::string &key)
{
	std::stringstream ss(query);
	std::string part;
	while (std::getline(ss, part, '&')) {
		const auto eq = part.find('=');
		if (eq != std::string::npos && part.substr(0, eq) == key)
			return part.substr(eq + 1);
	}
	return {};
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

// 경로를 URL에 넣을 수 있게 (obs-browser의 로컬 파일 처리와 같이 '/'는 그대로)
std::string encodePath(const std::string &path)
{
	static const char *hex = "0123456789ABCDEF";
	std::string out;
	for (unsigned char c : path) {
		// 윈도우 경로의 '\'는 '/'로 바꾸고 드라이브의 ':'는 그대로 둔다 (obs-browser가 로컬 파일 주소를 만드는 방식과 같게).
		// http://absolute/ 처리기는 %5C·%2F 같은 경로 구분자를 풀지 않아 그대로 두면 파일을 찾지 못한다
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

} // namespace

bool parseYouTube(const std::string &url, std::string &id, int &start)
{
	std::string u = url;
	for (const char *scheme : {"https://", "http://"})
		if (u.rfind(scheme, 0) == 0)
			u = u.substr(std::string(scheme).size());
	const auto slash = u.find('/');
	if (slash == std::string::npos)
		return false;
	std::string host = u.substr(0, slash);
	for (char &c : host)
		c = char(std::tolower(static_cast<unsigned char>(c)));
	for (const char *prefix : {"www.", "m.", "music."})
		if (host.rfind(prefix, 0) == 0)
			host = host.substr(std::string(prefix).size());

	std::string rest = u.substr(slash + 1);
	std::string query;
	if (const auto qm = rest.find('?'); qm != std::string::npos) {
		query = rest.substr(qm + 1);
		rest = rest.substr(0, qm);
	}
	if (const auto hash = query.find('#'); hash != std::string::npos)
		query = query.substr(0, hash);

	std::string candidate;
	if (host == "youtu.be") {
		candidate = rest.substr(0, rest.find('/'));
	} else if (host == "youtube.com" || host == "youtube-nocookie.com") {
		if (rest == "watch") {
			candidate = queryValue(query, "v");
		} else {
			for (const char *p : {"shorts/", "live/", "embed/", "v/"}) {
				if (rest.rfind(p, 0) == 0) {
					candidate = rest.substr(std::string(p).size());
					candidate = candidate.substr(0, candidate.find('/'));
				}
			}
		}
	}
	if (!validId(candidate))
		return false;
	id = candidate;
	std::string t = queryValue(query, "t");
	if (t.empty())
		t = queryValue(query, "start");
	start = parseTime(t);
	return true;
}

std::string playerUrl(const std::string &id, int start)
{
	const std::string dir = logging::configDir() + "/browser";
	const std::string path = dir + "/youtube-player.html";
	// 앱이 바뀌어 내용이 달라졌을 수 있으니 매번 같은 내용인지 보고 다르면 새로 쓴다
	std::string current;
	{
		std::ifstream in(path, std::ios::binary);
		std::stringstream ss;
		ss << in.rdbuf();
		current = ss.str();
	}
	if (current != kPlayerHtml) {
		os_mkdirs(dir.c_str());
		std::ofstream out(path, std::ios::binary | std::ios::trunc);
		out << kPlayerHtml;
		if (!out)
			blog(LOG_WARNING, "[브라우저] 유튜브 재생 페이지를 쓰지 못함: %s", path.c_str());
	}
	std::string url = "http://absolute/" + encodePath(path.front() == '/' ? path.substr(1) : path) + "?v=" + id;
	if (start > 0)
		url += "&t=" + std::to_string(start);
	return url;
}

} // namespace goyo::core::browser_player
