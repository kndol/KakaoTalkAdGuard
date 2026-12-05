#pragma once

// 새 버전 확인과 업데이트
// - GitHub 릴리스 목록에서 현재보다 새 버전을 찾아 풍선 알림 / 업데이트 내역 창을 띄움
// - 업데이트 내역 창에서 '지금 설치'를 누르면 파일을 받아 SHA-256을 확인한 뒤
//   포터블은 실행 파일을 바꿔 다시 실행하고, 설치 버전은 설치 파일을 조용히(/S) 실행

// 설치 버전 업데이트: 임시 폴더에 복사한 자신을 이 인수로 실행해 설치 파일 실행 → 설정 복원 → 다시 실행
WCHAR const UPDATE_ARG_INSTALL[] = L"--install-update";
// 업데이트 뒤 새 버전 실행: 이전 프로세스(PID)가 끝날 때까지 기다린 뒤 남은 파일 정리
WCHAR const UPDATE_ARG_AFTER[] = L"--after-update";

// 새 버전 확인 (작업 스레드에서 호출). 새 버전이 있으면 TRUE
BOOL CheckForUpdate(HWND hWnd);
// 업데이트 내역 창이 열려 있거나 업데이트를 진행 중인지
BOOL IsUpdateInProgress();
// --install-update 로 실행됐을 때의 처리. 해당 인수가 아니면 FALSE
BOOL HandleUpdateCommand(int argc, LPWSTR* argv, DWORD* pExitCode);
// 일반 실행 시: --after-update 처리와 지난 업데이트에서 남은 파일 정리
VOID CleanupAfterUpdate(int argc, LPWSTR* argv);
