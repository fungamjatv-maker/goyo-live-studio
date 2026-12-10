# 빌드 후 단계 (Windows): OBS 런타임을 OBS Studio와 같은 폴더 배치로 앱 옆에 놓는다.
#   <배포 폴더>/bin/64bit/GoyoLiveStudio.exe, obs.dll, libobs-d3d11.dll, FFmpeg·Qt DLL, Qt 플러그인 폴더
#   <배포 폴더>/core/<모듈>/<모듈>.dll (+ data)   ← libobs가 작업 폴더 기준 ../../core 에서 찾는다
#   <배포 폴더>/data/libobs                         ← libobs 셰이더 (../../data/libobs)
# 작업 폴더는 앱이 시작할 때 실행 파일 폴더로 맞춘다 (ObsCore::startup).
#
# 필요한 변수: DIST_DIR, OBS_BUILD_DIR, OBS_CONFIG, OBS_DEPS_DIR, QT_DEPS_DIR, LICENSE_DIR

cmake_minimum_required(VERSION 3.28)

foreach(_var DIST_DIR OBS_BUILD_DIR OBS_CONFIG OBS_DEPS_DIR QT_DEPS_DIR LICENSE_DIR)
  if(NOT DEFINED ${_var})
    message(FATAL_ERROR "BundleObs.cmake: ${_var} 가 필요합니다")
  endif()
endforeach()

set(_bin "${DIST_DIR}/bin/64bit")
set(_rundir "${OBS_BUILD_DIR}/rundir/${OBS_CONFIG}")
if(NOT EXISTS "${_rundir}/bin/64bit/obs.dll")
  message(FATAL_ERROR "OBS 빌드 결과가 없습니다: ${_rundir} (scripts/build-obs-windows.ps1 을 먼저 실행)")
endif()

# 바뀐 파일만 복사한다 (디버그 기호 .pdb 는 배포하지 않음)
function(_copy_tree src dst)
  file(GLOB_RECURSE _files RELATIVE "${src}" "${src}/*")
  foreach(_f IN LISTS _files)
    if(_f MATCHES "\\.pdb$")
      continue()
    endif()
    get_filename_component(_dir "${dst}/${_f}" DIRECTORY)
    file(MAKE_DIRECTORY "${_dir}")
    file(COPY_FILE "${src}/${_f}" "${dst}/${_f}" ONLY_IF_DIFFERENT)
  endforeach()
endfunction()

# 1) libobs, 그래픽 모듈, 도우미 프로그램 (obs-ffmpeg-mux 등), 코어 모듈, libobs 데이터
_copy_tree("${_rundir}/bin" "${DIST_DIR}/bin")
_copy_tree("${_rundir}/core" "${DIST_DIR}/core")
_copy_tree("${_rundir}/data" "${DIST_DIR}/data")
# frontend-tools는 OBS Studio UI 전용이라 로드하지 않지만(ObsCore.cpp kCoreModules) 파일은 둔다:
# libobs는 코어 모듈 목록 중 하나라도 파일이 없으면 그 뒤 모듈을 모두 건너뛴다 (obs-core-modules-loader-win.c)
if(NOT EXISTS "${DIST_DIR}/core/obs-browser/obs-browser-page.exe")
  message(WARNING "obs-browser-page.exe 없음: 브라우저 입력이 동작하지 않음 (scripts/build-obs-windows.ps1 로 다시 빌드)")
endif()

# 2) obs-deps 의 DLL (FFmpeg, x264, SRT, RIST, curl 등)
file(GLOB _dlls "${OBS_DEPS_DIR}/bin/*.dll")
foreach(_d IN LISTS _dlls)
  get_filename_component(_n "${_d}" NAME)
  file(COPY_FILE "${_d}" "${_bin}/${_n}" ONLY_IF_DIFFERENT)
endforeach()

# 3) Qt DLL과 플러그인. Qt는 플러그인을 실행 파일 폴더의 platforms, styles 등에서 찾는다.
#    같은 폴더에 들어 있는 디버그판(<이름>d.dll)은 빼고 복사한다
foreach(_m Core Gui Widgets Svg Network Multimedia Concurrent)
  file(COPY_FILE "${QT_DEPS_DIR}/bin/Qt6${_m}.dll" "${_bin}/Qt6${_m}.dll" ONLY_IF_DIFFERENT)
endforeach()
foreach(_dir platforms styles imageformats iconengines multimedia tls networkinformation)
  file(GLOB _plugins "${QT_DEPS_DIR}/plugins/${_dir}/*.dll")
  foreach(_p IN LISTS _plugins)
    get_filename_component(_n "${_p}" NAME_WE)
    if(_n MATCHES "d$")
      string(REGEX REPLACE "d$" "" _release "${_n}")
      if(EXISTS "${QT_DEPS_DIR}/plugins/${_dir}/${_release}.dll")
        continue()
      endif()
    endif()
    file(MAKE_DIRECTORY "${_bin}/${_dir}")
    file(COPY_FILE "${_p}" "${_bin}/${_dir}/${_n}.dll" ONLY_IF_DIFFERENT)
  endforeach()
endforeach()

# 4) 함께 배포하는 라이선스 문구 (VST3 SDK, D-073)
_copy_tree("${LICENSE_DIR}" "${DIST_DIR}/licenses")

# 5) 사용 설명서 PDF (Settings › 사용 설명서, D-101)
# PDF만 복사한다 (원본 HTML · 그림이 든 source 폴더는 빼고)
if(DEFINED MANUAL_DIR AND EXISTS "${MANUAL_DIR}")
  file(GLOB _manual_pdfs "${MANUAL_DIR}/*.pdf")
  file(MAKE_DIRECTORY "${DIST_DIR}/manual")
  foreach(_pdf IN LISTS _manual_pdfs)
    file(COPY "${_pdf}" DESTINATION "${DIST_DIR}/manual")
  endforeach()
endif()
