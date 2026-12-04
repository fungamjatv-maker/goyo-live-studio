# 빌드 후 단계: libobs, 그래픽 모듈, OBS 플러그인, 의존 dylib, Qt를 .app 번들 안에 넣는다.
# OBS 바이너리들은 rpath가 @executable_path/../Frameworks 로 고정되어 있고,
# libobs는 코어 모듈을 <앱>/Contents/PlugIns/<이름>.plugin 에서 찾으므로 이 배치를 따른다.
#
# 필요한 변수: APP_BUNDLE, OBS_BUILD_DIR, OBS_CONFIG, OBS_DEPS_DIR, QT_DEPS_DIR, QT_CONF

cmake_minimum_required(VERSION 3.28)

foreach(_var APP_BUNDLE OBS_BUILD_DIR OBS_CONFIG OBS_DEPS_DIR QT_DEPS_DIR QT_CONF)
  if(NOT DEFINED ${_var})
    message(FATAL_ERROR "BundleObs.cmake: ${_var} 가 필요합니다")
  endif()
endforeach()

set(_contents "${APP_BUNDLE}/Contents")
set(_frameworks "${_contents}/Frameworks")
set(_plugins "${_contents}/PlugIns")
set(_resources "${_contents}/Resources")
file(MAKE_DIRECTORY "${_frameworks}" "${_plugins}" "${_resources}")

# rsync -a: 심볼릭 링크를 보존하고 바뀐 파일만 복사한다
function(_sync src dst)
  execute_process(
    COMMAND rsync -a --exclude=Headers --exclude=*.dSYM --exclude=*.prl "${src}" "${dst}"
    RESULT_VARIABLE _rc
  )
  if(NOT _rc EQUAL 0)
    message(FATAL_ERROR "복사 실패: ${src} -> ${dst}")
  endif()
endfunction()

# 1) libobs 와 그래픽 모듈 (OpenGL, Metal)
_sync("${OBS_BUILD_DIR}/libobs/${OBS_CONFIG}/libobs.framework" "${_frameworks}/")
_sync("${OBS_BUILD_DIR}/libobs-opengl/${OBS_CONFIG}/libobs-opengl.dylib" "${_frameworks}/")
if(EXISTS "${OBS_BUILD_DIR}/libobs-metal/${OBS_CONFIG}/libobs-metal.dylib")
  _sync("${OBS_BUILD_DIR}/libobs-metal/${OBS_CONFIG}/libobs-metal.dylib" "${_frameworks}/")
endif()
# frontend-tools(코어 모듈 목록에 포함, 로드는 하지 않음)가 링크하는 라이브러리
if(EXISTS "${OBS_BUILD_DIR}/frontend/api/${OBS_CONFIG}/obs-frontend-api.dylib")
  _sync("${OBS_BUILD_DIR}/frontend/api/${OBS_CONFIG}/obs-frontend-api.dylib" "${_frameworks}/")
endif()

# 2) OBS 플러그인 (코어 모듈)
file(GLOB _obs_plugins LIST_DIRECTORIES true "${OBS_BUILD_DIR}/plugins/*/${OBS_CONFIG}/*.plugin")
foreach(_p IN LISTS _obs_plugins)
  _sync("${_p}" "${_plugins}/")
endforeach()

# 2-1) MKV 녹화(ffmpeg_muxer)가 띄우는 도우미 프로그램: libobs는 실행 파일과 같은 폴더(Contents/MacOS)에서 찾는다
if(EXISTS "${OBS_BUILD_DIR}/plugins/obs-ffmpeg/ffmpeg-mux/${OBS_CONFIG}/obs-ffmpeg-mux")
  _sync("${OBS_BUILD_DIR}/plugins/obs-ffmpeg/ffmpeg-mux/${OBS_CONFIG}/obs-ffmpeg-mux" "${_contents}/MacOS/")
else()
  message(WARNING "obs-ffmpeg-mux 없음: MKV 녹화가 동작하지 않음")
endif()

# 2-2) 브라우저 입력 (obs-browser, D-050): CEF 프레임워크와 도우미 앱 4개.
# CEF는 도우미를 "Contents/Frameworks/<실행 파일 이름> Helper.app/Contents/MacOS/<실행 파일 이름> Helper" 에서 찾는다
# (cef_types.h browser_subprocess_path 설명). OBS가 만든 "OBS Helper…" 앱을 복사하면서 이름을 우리 실행 파일 이름으로 바꾼다.
# 도우미는 CEF 프레임워크를 ../../.. (= Contents/Frameworks) 에서 불러오므로 이름과 상관없다.
get_filename_component(_deps_root "${OBS_DEPS_DIR}" DIRECTORY)
file(GLOB _cef_dirs LIST_DIRECTORIES true "${_deps_root}/cef_binary_*_macos_arm64")
set(_cef_fw "")
if(_cef_dirs)
  list(GET _cef_dirs 0 _cef_dir)
  set(_cef_fw "${_cef_dir}/Release/Chromium Embedded Framework.framework")
endif()
get_filename_component(_exe_name "${APP_BUNDLE}" NAME_WE)
if(EXISTS "${_plugins}/obs-browser.plugin" AND EXISTS "${_cef_fw}")
  _sync("${_cef_fw}" "${_frameworks}/")
  foreach(_suffix "" " (GPU)" " (Plugin)" " (Renderer)")
    set(_src "${OBS_BUILD_DIR}/plugins/obs-browser/${OBS_CONFIG}/OBS Helper${_suffix}.app")
    set(_name "${_exe_name} Helper${_suffix}")
    set(_dst "${_frameworks}/${_name}.app")
    if(NOT EXISTS "${_src}")
      message(WARNING "도우미 없음: ${_src} (scripts/build-obs-macos.sh 로 다시 빌드)")
      continue()
    endif()
    file(REMOVE_RECURSE "${_dst}")
    execute_process(COMMAND ditto "${_src}" "${_dst}" RESULT_VARIABLE _rc)
    if(NOT _rc EQUAL 0)
      message(FATAL_ERROR "도우미 복사 실패: ${_src}")
    endif()
    file(RENAME "${_dst}/Contents/MacOS/OBS Helper${_suffix}" "${_dst}/Contents/MacOS/${_name}")
    string(TOLOWER "${_suffix}" _id)
    string(REGEX REPLACE "[^a-z]" "" _id "${_id}")
    set(_bundle_id "studio.goyo.live.helper")
    if(_id)
      set(_bundle_id "${_bundle_id}.${_id}")
    endif()
    foreach(_kv "CFBundleExecutable:${_name}" "CFBundleName:${_name}" "CFBundleDisplayName:${_name}"
                "CFBundleIdentifier:${_bundle_id}")
      string(FIND "${_kv}" ":" _colon)
      string(SUBSTRING "${_kv}" 0 ${_colon} _key)
      math(EXPR _colon "${_colon} + 1")
      string(SUBSTRING "${_kv}" ${_colon} -1 _value)
      execute_process(COMMAND /usr/libexec/PlistBuddy -c "Set :${_key} ${_value}" "${_dst}/Contents/Info.plist"
                      OUTPUT_QUIET ERROR_QUIET RESULT_VARIABLE _rc)
      if(NOT _rc EQUAL 0)
        execute_process(COMMAND /usr/libexec/PlistBuddy -c "Add :${_key} string ${_value}" "${_dst}/Contents/Info.plist"
                        OUTPUT_QUIET ERROR_QUIET)
      endif()
    endforeach()
  endforeach()
else()
  message(STATUS "브라우저 입력 없음 (obs-browser 또는 CEF 없음)")
endif()

# 3) obs-deps 의 dylib (FFmpeg, x264, mbedTLS, SRT, RIST, FreeType 등)
file(GLOB _dylibs "${OBS_DEPS_DIR}/lib/*.dylib")
foreach(_d IN LISTS _dylibs)
  _sync("${_d}" "${_frameworks}/")
endforeach()

# 4) Qt 프레임워크와 플랫폼 플러그인
foreach(_fw QtCore QtGui QtWidgets QtDBus QtSvg QtMultimedia QtNetwork QtConcurrent)
  if(EXISTS "${QT_DEPS_DIR}/lib/${_fw}.framework")
    _sync("${QT_DEPS_DIR}/lib/${_fw}.framework" "${_frameworks}/")
  endif()
endforeach()
file(MAKE_DIRECTORY "${_plugins}/platforms" "${_plugins}/styles" "${_plugins}/imageformats" "${_plugins}/iconengines")
_sync("${QT_DEPS_DIR}/plugins/iconengines/libqsvgicon.dylib" "${_plugins}/iconengines/")
_sync("${QT_DEPS_DIR}/plugins/platforms/libqcocoa.dylib" "${_plugins}/platforms/")
_sync("${QT_DEPS_DIR}/plugins/styles/libqmacstyle.dylib" "${_plugins}/styles/")
# Qt Multimedia 백엔드 (BUS A·B 장치 출력, D-038)
file(MAKE_DIRECTORY "${_plugins}/multimedia")
_sync("${QT_DEPS_DIR}/plugins/multimedia/libdarwinmediaplugin.dylib" "${_plugins}/multimedia/")
# https 업데이트 확인용 TLS (macOS 기본 보안 프레임워크 사용, D-046)
file(MAKE_DIRECTORY "${_plugins}/tls")
_sync("${QT_DEPS_DIR}/plugins/tls/libqsecuretransportbackend.dylib" "${_plugins}/tls/")
foreach(_img libqsvg libqjpeg libqgif)
  if(EXISTS "${QT_DEPS_DIR}/plugins/imageformats/${_img}.dylib")
    _sync("${QT_DEPS_DIR}/plugins/imageformats/${_img}.dylib" "${_plugins}/imageformats/")
  endif()
endforeach()
configure_file("${QT_CONF}" "${_resources}/qt.conf" COPYONLY)

# 5) 번들 전체를 ad-hoc 서명 (개발용. 배포 서명은 이후 단계)
execute_process(
  COMMAND codesign --force --deep --sign - "${APP_BUNDLE}"
  RESULT_VARIABLE _rc
  OUTPUT_QUIET ERROR_QUIET
)
if(NOT _rc EQUAL 0)
  message(WARNING "ad-hoc 서명 실패 (실행은 될 수 있음)")
endif()
