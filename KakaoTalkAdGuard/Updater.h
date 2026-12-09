#pragma once

// 새 버전 확인과 업데이트
// - GitHub 릴리스 목록에서 현재보다 새 버전을 찾아 풍선 알림 / 업데이트 내역 창을 띄움
// - 업데이트 내역 창에서 '지금 설치'를 누르면 파일을 받아 SHA-256을 확인한 뒤
//   포터블은 실행 파일을 바꿔 다시 실행하고, 설치 버전은 설치 파일을 조용히(/S) 실행

// 설치 버전 업데이트: 임시 폴더에 복사한 자신을 이 인수로 실행해 설치 파일 실행 → 설정 복원 → 다시 실행
WCHAR const UPDATE_ARG_INSTALL[] = L"--install-update";
// 업데이트 뒤 실행: --after-update <이전 PID> <업데이트 결과 코드>
// 이전 프로세스가 끝날 때까지 기다린 뒤 결과를 알리고 남은 파일 정리
WCHAR const UPDATE_ARG_AFTER[] = L"--after-update";

// CheckForUpdateManually가 끝나면 hNotify로 보내는 메시지
UINT const WM_UPDATE_CHECK_DONE = WM_APP + 30;

// 프로그램 시작 시 새 버전 확인 (작업 스레드에서 호출). 새 버전이 있으면 TRUE
// - 자동 업데이트를 켰으면 업데이트 내역 창 (풍선 알림도 켰으면 함께)
// - 풍선 알림만 켰으면 [자동 업데이트하기] [업데이트 페이지 방문] 버튼이 있는 알림 창
BOOL CheckForUpdate(HWND hWnd);
// [업데이트 확인] 버튼: 백그라운드에서 확인해 새 버전이 있으면 업데이트 내역 창, 없으면 최신 버전이라고 알림
// 끝나면 hNotify에 WM_UPDATE_CHECK_DONE을 보냄
VOID CheckForUpdateManually(HWND hNotify);
#ifdef _DEBUG
// 디버그 빌드 전용: 현재 버전을 0.0.0.0으로 보고 알림 창(bNotice) 또는 업데이트 내역 창을 띄움
VOID TestUpdateUI(BOOL bNotice);
#endif
// 업데이트 내역 창이 열려 있거나 업데이트를 진행 중인지
BOOL IsUpdateInProgress();
// --install-update 로 실행됐을 때의 처리. 해당 인수가 아니면 FALSE
BOOL HandleUpdateCommand(int argc, LPWSTR* argv, DWORD* pExitCode);
// 일반 실행 시: --after-update 처리와 지난 업데이트에서 남은 파일 정리
// 업데이트를 마친 뒤 사용자가 지금 실행하지 않겠다고 하면 FALSE (프로그램을 끝내야 함)
BOOL CleanupAfterUpdate(int argc, LPWSTR* argv);
