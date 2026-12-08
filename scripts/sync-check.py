#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
# 오디오·비디오 싱크 측정 (6단계, D-026).
# "싱크 테스트 (플래시·비프)" 입력을 프로그램에 올려 녹화한 파일(또는 송출을 받은 파일)을 넣으면
# 화면이 번쩍이기 시작한 시각과 비프가 시작한 시각을 찾아, 짝마다 차이(소리 - 영상)를 ms로 보여준다.
#   양수 = 소리가 늦음, 음수 = 소리가 빠름. 한 프레임(30fps) = 33 ms
# 사용법: scripts/sync-check.py <파일>
# 필요: ffmpeg (영상 밝기·소리를 뽑는 데 사용)
import array
import statistics
import subprocess
import sys

W, H = 32, 18
RATE = 8000


def run(cmd):
    return subprocess.run(cmd, check=True, stdout=subprocess.PIPE, stderr=subprocess.DEVNULL).stdout


def video_flashes(path):
    """번쩍임이 시작하는 시각(초) 목록. 프레임 시각은 ffmpeg showinfo 대신 프레임 번호 / fps로 계산"""
    fps_text = run(["ffprobe", "-v", "error", "-select_streams", "v:0", "-show_entries", "stream=avg_frame_rate",
                    "-of", "default=nw=1:nk=1", path]).decode().strip()
    num, den = (fps_text.split("/") + ["1"])[:2]
    fps = float(num) / float(den or 1)
    raw = run(["ffmpeg", "-i", path, "-vf", f"scale={W}:{H},format=gray", "-f", "rawvideo", "-"])
    frame = W * H
    onsets, prev = [], True  # 파일이 번쩍이는 도중에 시작하면 그것은 시작이 아니다
    for i in range(len(raw) // frame):
        luma = sum(raw[i * frame:(i + 1) * frame]) / frame
        bright = luma > 128
        if bright and not prev:
            onsets.append(i / fps)
        prev = bright
    return onsets, fps


def audio_beeps(path):
    """비프가 시작하는 시각(초) 목록: 5 ms 창의 최대 진폭이 문턱을 넘는 첫 지점 (그 전 200 ms는 조용해야 함)"""
    raw = run(["ffmpeg", "-i", path, "-vn", "-ac", "1", "-ar", str(RATE), "-f", "s16le", "-"])
    samples = array.array("h", raw)
    win = RATE // 200
    quiet_needed = int(0.2 * RATE / win)
    onsets, quiet = [], 0
    for w in range(len(samples) // win):
        peak = max(abs(x) for x in samples[w * win:(w + 1) * win])
        if peak > 3000:
            if quiet >= quiet_needed:
                # 창 안에서 문턱을 처음 넘는 샘플까지 좁힌다
                for k in range(win):
                    if abs(samples[w * win + k]) > 3000:
                        onsets.append((w * win + k) / RATE)
                        break
            quiet = 0
        else:
            quiet += 1
    return onsets


def main():
    if len(sys.argv) != 2:
        print(__doc__ or "사용법: sync-check.py <파일>")
        return 2
    path = sys.argv[1]
    flashes, fps = video_flashes(path)
    beeps = audio_beeps(path)
    print(f"영상 {fps:.2f} fps · 번쩍임 {len(flashes)}번 · 비프 {len(beeps)}번")
    diffs = []
    for f in flashes:
        near = min(beeps, key=lambda b: abs(b - f), default=None)
        if near is not None and abs(near - f) < 0.5:
            diffs.append((near - f) * 1000.0)
    if not diffs:
        print("짝을 찾지 못했습니다. 싱크 테스트 입력이 프로그램 화면 전체에 나오고 소리가 들어갔는지 확인하세요.")
        return 1
    print("짝별 차이(ms, 소리-영상): " + ", ".join(f"{d:+.0f}" for d in diffs))
    mean = statistics.mean(diffs)
    spread = statistics.pstdev(diffs) if len(diffs) > 1 else 0.0
    print(f"평균 {mean:+.1f} ms · 흔들림(표준편차) {spread:.1f} ms · 프레임 하나 {1000.0 / fps:.1f} ms")
    verdict = "정상 (±1프레임 이내)" if abs(mean) <= 1000.0 / fps else "확인 필요 (1프레임 넘게 어긋남)"
    print("판정: " + verdict)
    return 0


if __name__ == "__main__":
    sys.exit(main())
