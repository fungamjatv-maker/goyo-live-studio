// SPDX-License-Identifier: GPL-2.0-or-later
// 입력 선택 창 (vMix "Input Select"와 같은 배치, D-061)
// 왼쪽 = 종류 목록(아이콘), 오른쪽 = 고른 종류의 칸, 아래 = 번호 · 확인 · 취소.
// 창은 고른 내용(Request)만 돌려주고, 입력을 만드는 일은 MainWindow가 한다.
#pragma once

#include "core/Input.h"

#include <obs.hpp>

#include <QColor>
#include <QDialog>
#include <QStringList>

#include <functional>
#include <vector>

class QComboBox;
class QListWidget;
class QPushButton;
class QStackedWidget;

namespace goyo::ui {

class AddInputDialog : public QDialog {
	Q_OBJECT

public:
	struct Request {
		core::Input::Kind kind = core::Input::Kind::Media;
		QStringList files; // 비디오·이미지·오디오·PowerPoint 파일, 사진 폴더 (각각 입력 하나)
		OBSData settings;  // files가 비어 있을 때: 만들 설정 (없으면 기본값)
		QString name;      // 비어 있으면 종류별 기본 이름
		bool interlaced = false; // 영상: 줄무늬 제거를 켠다
		int number = 1;    // 넣을 번호 (1부터)
		bool ready = false; // 자막: 글자를 이미 넣었으므로 편집 창을 열지 않는다
	};

	// nextNumber: 새 입력이 받을 번호 (= 지금 입력 수 + 1)
	// List 입력 설정 창도 같은 칸을 쓴다 (files를 고친다)
	static bool editList(QStringList &files, bool &shuffle, QWidget *parent);
	// 종류별 최근 파일 (Add Input ▾ 메뉴)
	static QStringList recentFiles(const QString &key);
	explicit AddInputDialog(int nextNumber, QWidget *parent = nullptr);

	Request request() const { return request_; }

protected:
	void accept() override;

private:
	// 페이지가 채우는 함수: 고른 내용이 모자라면 안내할 문장을 돌려준다 (빈 문자열 = 완료)
	using Collect = std::function<QString(Request &)>;
	struct FileSpec {
		core::Input::Kind kind;
		const char *key; // 최근 파일 저장 키
		QString header;
		QString filter; // 비어 있으면 폴더를 고른다
		int location;   // QStandardPaths::StandardLocation
	};

	void addPage(const QString &icon, const QString &label, QWidget *page, Collect collect);
	void addFilePage(const QString &icon, const QString &label, const FileSpec &spec);
	void addCameraPage();
	Collect ndiPage(QStackedWidget *stack); // NDI / Desktop Capture의 Network
	void addScreenPage();
	void addListPage();
	void addSequencePage();
	void addStreamPage();
	void addColorPage();
	void addAudioInputPage();
	void addTitlePage();
	void addBrowserPage();
	void addChatPage(); // 유튜브 채팅 오버레이 (D-106)

	QListWidget *list_ = nullptr;
	QStackedWidget *pages_ = nullptr;
	QComboBox *number_ = nullptr;
	std::vector<Collect> collect_;
	Request request_;
	QColor color_ = QColor(0x1e, 0x2a, 0x3a);
};

} // namespace goyo::ui
