#pragma once

#include "resource.h"

#define MAX_LOADSTRING 100
UINT const      WM_NOTIFYCALLBACK = WM_APP + 1;
UINT const      WM_RECHECK = WM_APP + 2;
WCHAR const     REG_RUN[] = L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\Run";
WCHAR const     STARTUP_ARG[] = L"--startup"; // 시스템 시작 시 자동 실행(REG_RUN)할 때 붙이는 인수
WCHAR const     REG_CFG[] = L"SOFTWARE\\KakaoTalkAdGuard";
WCHAR const		REG_HIDETRAYICON[] = L"HideTrayIcon";
WCHAR const		REG_UPDATEBANNARADREG[] = L"UpdateBannerAdRegistry";
WCHAR const		REG_SHOWUPDATEBALLOON[] = L"ShowUpdateBalloon";
WCHAR const     REG_OPENUPDATEPAGE[] = L"OpenUpdatePage";
WCHAR const     REG_CHECKINTERVAL[] = L"CheckInterval";
WCHAR const     REG_CHECKINTERVAL_OLD[] = L"UpdateRate";    // 1.1.0.1까지 쓰던 이름 (CheckStartup에서 옮김)
WCHAR const     REG_LINKKAKAOTALK[] = L"LinkKakaoTalk";
UINT const      TIMER_KAKAOWATCH = 2;       // 카카오톡 연동: 카카오톡 종료 감시 타이머
UINT const      KAKAOWATCH_INTERVAL = 1000; // ms, 확인 주기
ULONGLONG const KAKAOWATCH_GRACE = 2000;    // ms, 카카오톡이 이 시간 이상 계속 없으면 종료
UINT const      CHECKINTERVAL_MIN = 10;
UINT const      CHECKINTERVAL_MAX = 10000;
// 새 버전 알림 창
WCHAR const     REG_NOTICEAUTOCLOSE[] = L"NoticeAutoClose"; // 0/1
WCHAR const     REG_NOTICECLOSESEC[] = L"NoticeCloseSeconds";
WCHAR const     REG_NOTICEOPACITY[] = L"NoticeOpacity";     // %
UINT const      NOTICECLOSE_MIN = 1;      // 초
UINT const      NOTICECLOSE_MAX = 300;    // 초 (5분)
UINT const      NOTICECLOSE_DEFAULT = 30;
UINT const      NOTICEOPACITY_MIN = 20;   // %, 너무 투명하면 창을 못 찾으므로 하한을 둠
UINT const      NOTICEOPACITY_MAX = 100;

// 버전 리소스의 PRODUCTVERSION을 "1.2.3.4" 형식으로 가져옴. 실패하면 FALSE
BOOL GetAppVersion(LPWSTR szVersion, size_t cchVersion);
