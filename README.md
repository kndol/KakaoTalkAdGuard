# ![](Docs/KakaoTalkAdGuard.png) KakaoTalk AdGuard

Ad removal tool for Windows KakaoTalk

## Features

* No framework libraries required
* Support Windows and Windows Server including all language versions
* Support Autorun on system startup (installation version only)
* Support Installer and Uninstaller
* Launch and exit together with KakaoTalk (optional, administrator rights required to turn on or off)
* Show release notes of a new version and install it after confirmation

## Command Line Arguments

* \--restore\_tray: Show the hidden tray icon

## Download

* Before or after installation, Specify the installation directory path (default: `%appdata%\KakaoTalkAdGuard`) as an exception path in your antivirus software settings. Because this binary file is not well known, antivirus software may detect it as malware.
* [Go to Release page to download](https://github.com/kndol/KakaoTalkAdGuard/releases)

## Known issues

* On Windows with HiDPI, the trayicon menu is displayed in an abnormal position.

## Preview

![Highlights](Docs/Highlights.png)

## Release notes

### 1.1.0.2

<sup>2026년 12월 9일</sup>

* 업데이트 개선
  * 환경 설정에서 '새 버전 자동 업데이트'와 '새 버전 알림 창 보여주기'를 모두 끄면 [업데이트 확인] 버튼이 나타납니다. 새 버전이 있으면 업데이트 창을 띄우고, 없으면 최신 버전이라고 알립니다.
  * 새 버전 알림을 풍선 알림 대신 화면 오른쪽 아래의 알림 창으로 보여 줍니다.
    * 자동 업데이트를 끈 경우: 알림 창에서 [자동 업데이트하기]를 누르면 바로 내려받아 설치하고, [다운로드 페이지 방문]을 누르면 릴리스 페이지를 엽니다.
    * 자동 업데이트를 켠 경우: 업데이트 창이 함께 뜨므로 알림 창에는 버튼 없이 버전만 보여 줍니다.
  * 알림 창 설정 추가
    * 자동으로 닫기: 1초에서 300초(5분) 사이로 정한 시간이 지나면 알림 창이 저절로 닫힙니다.
    * 불투명도: 20%에서 100% 사이로 조절합니다.

* 디버그 빌드에서 업데이트 알림 창과 업데이트 창을 시험할 수 있게 함
  * 트레이 메뉴의 [디버그] 항목으로 현재 버전을 0.0.0.0으로 보고 창을 띄웁니다.
  * 디버그 빌드는 내려받은 파일을 확인하는 데까지만 하고 설치하지 않습니다.

### 1.1.0.1

<sup>2026년 12월 6일</sup>

* 업데이트 개선
  * 업데이트가 끝나면 결과를 알리고 바로 실행할지 묻습니다.
  * 설치에 실패하면 오류 코드를 알리고 이전 버전을 실행합니다.
  * 새 릴리스에 프로그램 파일이 아직 올라오지 않았으면 업데이트 알림을 띄우지 않습니다.

* 설치할 때 시작 메뉴 폴더를 고를 수 있게 함
  * 설치 제거할 때는 시작 메뉴 폴더 전체가 아닌 KakaoTalk AdGuard 바로 가기만 지웁니다.

* 시스템 시작 시 자동 실행과 카카오톡 연동을 함께 켜 두면 '이미 실행 중' 메시지가 뜨던 문제 수정

### 1.1.0.0

<sup>2026년 12월 6일</sup>

* 카카오톡 연동 옵션 추가
  * 카카오톡을 실행하면 KakaoTalk AdGuard가 함께 실행되고, 카카오톡을 끝내면 함께 종료됩니다.
  * Windows 작업 스케줄러에 작업을 등록하는 방식이라 옵션을 켜고 끌 때 관리자 권한이 필요합니다.
  * 카카오톡 실행을 알아채기 위해 감사 정책의 '프로세스 만들기(성공)' 항목을 켭니다. 연동을 끄면 원래 설정으로 되돌립니다.
  * 작업 스케줄러에서 작업을 직접 지우면 환경 설정에서도 연동이 꺼진 것으로 표시됩니다.

* 새 버전 업데이트 기능 추가
  * 새 버전이 있으면 업데이트 내역을 보여 주고 설치할지 묻습니다.
  * 내려받은 파일의 SHA-256 값을 확인한 뒤 설치합니다.
  * 설치 버전은 설치 파일로, 독립 실행 버전은 실행 파일을 바꿔서 업데이트하며 설정은 그대로 남습니다.

* 설치 제거 개선
  * 설치 제거할 때 프로그램 설정도 지울지 묻습니다.
  * 카카오톡 연동을 켜 둔 경우 작업 스케줄러의 연동 작업도 함께 지웁니다.

### 1.0.2.0

<sup>2026년 11월 16일</sup>

* 환경 설정 창 추가\
  ![TrayMenu 1.0.2.0](./Docs/TrayMenu_1.0.2.0.png)
  ![Setup](./Docs/Setup.png)

* 광고 검사 주기 설정 추가 (기본값 100ms)
  * 10~10,000ms까지 설정 가능

* \--startup 실행 파라메터 삭제
  * 이제 독립 실행 버전이나 설치 버전 모두 동일한 메뉴가 보입니다.

### 1.0.1.0

<sup>2026년 8월 31일</sup>

* 배너 광고 노출 최소화\
  ![TrayMenu 1.0.1.0](./Docs/TrayMenu_1.0.1.0.png)

* 변수 이름 정리
* 설치할 때 전체 사용자용 설치와 현재 사용자용 설치를 선택할 수 있게 설치 스크립트 개선

### 1.0.0.15

<sup>2025년 9월 27일</sup>

* 설치 버전의 경우 업데이트 알림 사용 여부를 트레이 메뉴에서 선택할 수 있게 함
* 업데이트 알림을 풍선 알림으로 표시하기 추가

![image](Docs/TrayMenu.png)

![image](Docs/UpdateBalloon.png)

![image](Docs/UpdateMsgBox.png)

### 1.0.0.14

<sup>2025년 9월 25일</sup>

* 메뉴 및 메시지 한글화
* 새 버전 검사 기능 추가

### 1.0.0.13

<sup>Mar. 20, 2025</sup>

* Fixed an issue where traces of the ad area could be visible at the bottom of the main window after removing an ad
* Prevents the ad area in the main window from appearing even after exiting KakaoTalk AdGuard
* Optimize internal logic

### 1.0.0.12

<sup>Mar. 09, 2025</sup>

* Fixed an issue where the chromium browser window disappears when KakaoTalk is not running but KakaoTalkAdGuard is running
* Fixed an issue where KakaoTalk disappeared when opening the notification window of KakaoTalk.
* Fixed by KnDol

### 1.0.0.11

<sup>Dec. 19, 2024</sup>

* Fixed an issue with ADs appearing in version 4.3.0.4263

### 1.0.0.10

<sup>May 9, 2024</sup>

* Fixed an issue where ads were not blocked when opening a KakaoTalk window and message notification windows were open at the same time

### 1.0.0.9

<sup>May 4, 2024</sup>

* Fixed an issue that updated profiles disappeared

### 1.0.0.8

<sup>Apr. 27, 2024</sup>

* Hotfix for the lockdown setting window not appearing issue

### 1.0.0.7

<sup>Apr. 27, 2024</sup>

* Support for multilingual versions of KakaoTalk
* Changed banner ad blocking criteria
* Removed white box at lockdown mode
* Code refactoring

### 1.0.0.6

<sup>Apr. 22, 2024</sup>

* Hotfix for the profile window not appearing issue

### 1.0.0.5

<sup>Apr. 22, 2024</sup>

* Support KakaoTalk version 4

### 1.0.0.4

<sup>Apr. 20, 2024</sup>

* Hotfix for KakaoTalk version 4 (experimental)

### 1.0.0.3

<sup>Jun. 23, 2023</sup>

* Support 32-bit architecture
* Support portable version trayicon context menu
* Changed restoring trayicon mechanism

### 1.0.0.2

<sup>Jun. 1, 2023</sup>

* Improved stability of trayicon
* Improved stability for popup ad removal mechanism
* Changed context menu items for trayicon
* Fixed an issue that a registry key was not deleted when uninstalling
* Update icon for uninstallation
* Minimized Windows UAC permissions
* Changed installation mechanism to close running processes
* Added version attributes and uninstall information

### 1.0.0.1

<sup>May 30, 2023</sup>

* Fixed issue where the send button was removed when sending files in chat room.

### 1.0.0.0

<sup>May 29, 2023</sup>

* Initial release
