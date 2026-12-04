#!/usr/bin/env bash
# 장시간 테스트 (6단계, D-026): 로컬 RTMP 수신기 2개를 띄우고 앱을 --soak 모드로 실행한다.
# 입력 8개 + 송출 2개 + 녹화를 정해진 시간 동안 돌리며 1분마다 CSV를 남기고, 끝나면 앱이 스스로 종료한다.
#
# 사용법: scripts/soak-test.sh [시간(예: 30m, 2h)] [기록 간격(예: 60s)] [미디어 파일(선택)]
# 결과: ~/Library/Application Support/GOYO Live Studio/soak/soak-*.csv  (Windows: %APPDATA%\GOYO Live Studio\soak)
# 환경 변수 SOAK_SEGMENT_MIN: 녹화 조각 길이(분, 기본 10)
# 필요: ffmpeg (수신기 역할)
set -euo pipefail

DURATION="${1:-1h}"
INTERVAL="${2:-60s}"
MEDIA="${3:-}"
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
APP="$ROOT/build/app/GoyoLiveStudio.app/Contents/MacOS/GoyoLiveStudio"

command -v ffmpeg >/dev/null || { echo "ffmpeg가 필요합니다 (brew install ffmpeg)"; exit 1; }
[ -x "$APP" ] || { echo "앱이 없습니다. 먼저 빌드하세요: cmake --build build/app"; exit 1; }

# 수신기: 연결이 끊겨도(재접속 테스트 등) 다시 받도록 반복. 받은 영상은 버린다(-f null)
receiver() {
	local port="$1"
	while true; do
		ffmpeg -hide_banner -loglevel error -listen 1 -i "rtmp://127.0.0.1:${port}/live/soak" -c copy -f null - || true
		sleep 1
	done
}
receiver 1935 &
R1=$!
receiver 1936 &
R2=$!
cleanup() {
	kill "$R1" "$R2" 2>/dev/null || true
	pkill -f "rtmp://127.0.0.1:193[56]/live/soak" 2>/dev/null || true
}
trap cleanup EXIT
sleep 1

ARGS=(--soak --soak-duration "$DURATION" --soak-interval "$INTERVAL")
[ -n "$MEDIA" ] && ARGS+=(--soak-media "$MEDIA")
# 녹화 조각 길이(분). 기본 10분
[ -n "${SOAK_SEGMENT_MIN:-}" ] && ARGS+=(--soak-segment-min "$SOAK_SEGMENT_MIN")
echo "장시간 테스트 시작: ${DURATION}, 기록 간격 ${INTERVAL}"
"$APP" "${ARGS[@]}"
CODE=$?
echo "앱 종료 코드: $CODE"
ls -t "$HOME/Library/Application Support/GOYO Live Studio/soak/"soak-*.csv 2>/dev/null | head -1
exit $CODE
