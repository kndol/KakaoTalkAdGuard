#pragma once

#include <string>

// 카카오톡 연동: 카카오톡이 시작되면 KakaoTalkAdGuard를 실행하고, 카카오톡이 끝나면 함께 종료

// 작업 스케줄러가 카카오톡 시작 시 KakaoTalkAdGuard를 실행할 때 붙이는 인수
WCHAR const LINK_ARG_KAKAO[] = L"--kakao";
// 관리자 권한으로 다시 실행된 자신이 작업 등록/해제만 하고 끝내도록 하는 인수
WCHAR const LINK_ARG_ENABLE[] = L"--link-enable";
WCHAR const LINK_ARG_DISABLE[] = L"--link-disable";
// 설치 제거 프로그램이 실행: 이 실행 파일을 가리키는 연동 작업을 지움 (필요할 때만 관리자 권한 요청)
WCHAR const LINK_ARG_UNINSTALL[] = L"--link-uninstall";
// --link-uninstall이 관리자 권한으로 다시 실행할 때 쓰는 인수
WCHAR const LINK_ARG_PURGE[] = L"--link-purge";

enum LinkTaskState { LINK_TASK_ABSENT, LINK_TASK_PRESENT, LINK_TASK_UNKNOWN };

// 현재 세션에서 KakaoTalk.exe가 실행 중인지
BOOL  IsKakaoTalkRunning();
// KakaoTalk.exe 전체 경로 찾기: 실행 중인 프로세스 → 설치 정보(레지스트리) 순
BOOL  FindKakaoTalkPath(std::wstring& path);
// 관리자 권한으로 자신을 실행해 연동 작업을 등록(bEnable) 또는 해제. 성공 시 0, UAC 취소 시 ERROR_CANCELLED
DWORD RequestKakaoLink(HWND hWnd, BOOL bEnable, LPCWSTR szKakaoPath);
// 지금 계정의 연동 작업이 작업 스케줄러에 있는지. bEnabledOnly면 '사용 안 함'으로 바뀐 작업은 없는 것으로 봄
// 작업을 읽을 권한이 없거나 확인하지 못하면 LINK_TASK_UNKNOWN
LinkTaskState QueryKakaoLinkTask(BOOL bEnabledOnly);
// --link-enable / --link-disable / --link-uninstall / --link-purge 로 실행됐을 때의 처리. 해당 인수가 아니면 FALSE
BOOL  HandleKakaoLinkCommand(int argc, LPWSTR* argv, DWORD* pExitCode);
