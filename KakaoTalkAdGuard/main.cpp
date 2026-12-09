#include "framework.h"
#include "KakaoTalkAdGuard.h"
#include "KakaoLink.h"
#include "Updater.h"
#include <commctrl.h>
#include <commdlg.h>
#include <string>
#include <vector>
#include <chrono>
#pragma comment(lib, "version.lib") // VerQueryValueW
#pragma comment(lib, "comctl32.lib")
#pragma comment(lib, "comdlg32.lib")
// 환경 설정 창의 컨트롤에 비주얼 스타일 적용
#pragma comment(linker, "/manifestdependency:\"type='win32' name='Microsoft.Windows.Common-Controls' version='6.0.0.0' processorArchitecture='*' publicKeyToken='6595b64144ccf1df' language='*'\"")

// Global variables
HINSTANCE       g_hInst;
HWND            g_hWnd = NULL;
LPWSTR          g_szCmdLine = 0;
WCHAR           g_szTitle[MAX_LOADSTRING];
WCHAR           g_szWindowClass[MAX_LOADSTRING];
UINT            g_iCheckInterval = 100;
BOOL            g_bAutoStartup = false;
BOOL            g_bHideTrayIcon = false;
BOOL            g_bUpdateBannerAdRegistry = false;
BOOL            g_bShowUpdateBalloon = true;
BOOL            g_bOpenUpdatePage = true;
BOOL            g_bNoticeAutoClose = false;                // 새 버전 알림 창 자동으로 닫기
UINT            g_iNoticeCloseSec = NOTICECLOSE_DEFAULT;   // 초
UINT            g_iNoticeOpacity = NOTICEOPACITY_MAX;      // %
BOOL            g_bLinkKakaoTalk = false;    // 카카오톡과 함께 실행/종료
BOOL            g_bLaunchedByKakao = false;  // 카카오톡 시작으로 실행됨 (--kakao)
BOOL            g_bLaunchedAtStartup = false; // 시스템 시작 시 자동 실행됨 (--startup)
#ifdef _DEBUG
// 디버그 빌드 전용 트레이 메뉴 (리소스 편집기가 쓰는 번호와 겹치지 않게 큰 값 사용)
UINT const      IDM_DEBUG_TEST_NOTICE = 39001;
UINT const      IDM_DEBUG_TEST_UPDATE = 39002;
#endif
NOTIFYICONDATA  g_stNID = {sizeof(g_stNID)};
HWND            g_hSettingsDlg = NULL;

// Forward-declaration
ATOM             MyRegisterClass(HINSTANCE hInstance);
BOOL             InitInstance(HINSTANCE, int);
BOOL             CheckMultipleExecution(HINSTANCE hInst, HWND hWnd, WCHAR szWindowClass[MAX_LOADSTRING]);
BOOL             HideTrayIcon(HINSTANCE hInst, HWND hWnd, NOTIFYICONDATA nid);
BOOL             SetStartup(BOOL bEnable);
BOOL             WriteConfigBool(LPCWSTR szName, BOOL bValue);
VOID             ShowSettingsDialog(HWND hWnd);
INT_PTR CALLBACK SettingsDlgProc(HWND, UINT, WPARAM, LPARAM);
BOOL             CheckStartup(HINSTANCE hInst, HWND hWnd);
BOOL             CreateTrayIcon(HWND hWnd, NOTIFYICONDATA* nid);
BOOL             DeleteTrayIcon(NOTIFYICONDATA nid);
VOID             ShowContextMenu(HWND hwnd, POINT pt);
BOOL             ShowNewUpdateBalloon(LPCWSTR title, LPCWSTR msg);
VOID             SetLUDForAllSubkeys();
VOID             StartKakaoWatch(HWND hWnd, BOOL bKakaoSeen);
VOID             SyncKakaoLinkState();
static HWND      s_hKakaoWatchWnd = NULL; // 카카오톡 종료 감시를 하는 창 (중복 실행이면 NULL)
LRESULT CALLBACK WndProc(HWND, UINT, WPARAM, LPARAM);
VOID CALLBACK    TimerProc(HWND hwnd, UINT message, UINT idEvent, DWORD dwTimer);
// 스레드에서 실행될 함수
DWORD WINAPI GitHubCheckThread(LPVOID lpParam);

int APIENTRY wWinMain(_In_ HINSTANCE hInstance, _In_opt_ HINSTANCE, _In_ LPWSTR lpCmdLine, _In_ int nCmdShow) {
	// Parse command-line
	if (lpCmdLine != L"") {
		g_szCmdLine = lpCmdLine;
	}
	int argc = 0;
	LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc);
	if (argv) {
		// 관리자 권한으로 다시 실행된 경우: 카카오톡 연동 작업만 등록/해제하고 끝냄
		DWORD dwExitCode;
		if (HandleKakaoLinkCommand(argc, argv, &dwExitCode)) {
			LocalFree(argv);
			return (int) dwExitCode;
		}
		// 임시 폴더에 복사된 자신으로 실행된 경우: 설치 파일로 업데이트하고 새 버전을 실행한 뒤 끝냄
		if (HandleUpdateCommand(argc, argv, &dwExitCode)) {
			LocalFree(argv);
			return (int) dwExitCode;
		}
		// --after-update면 이전 프로세스가 끝나기를 기다린 뒤 업데이트 결과를 알리고 실행할지 물어봄
		if (!CleanupAfterUpdate(argc, argv)) {
			LocalFree(argv);
			return 0;
		}
		for (int i = 1; i < argc; ++i) {
			if (lstrcmpiW(argv[i], LINK_ARG_KAKAO) == 0) g_bLaunchedByKakao = TRUE;
			if (lstrcmpiW(argv[i], STARTUP_ARG) == 0) g_bLaunchedAtStartup = TRUE;
		}
		LocalFree(argv);
	}

	// Load resources
	LoadStringW(hInstance, IDS_APP_TITLE, g_szTitle, MAX_LOADSTRING);
	if (lstrcmpW(g_szCmdLine, L"--restore_tray") == 0) {
		LoadStringW(hInstance, IDC_KAKAOTALKADGUARD_RESTORETRAY, g_szWindowClass, MAX_LOADSTRING);
	} else {
		LoadStringW(hInstance, IDC_KAKAOTALKADGUARD, g_szWindowClass, MAX_LOADSTRING);
	}

	// Initialize Window
	MyRegisterClass(hInstance);
	if (!InitInstance(hInstance, nCmdShow)) { return FALSE; }

	// Message loop
	MSG msg; while (GetMessage(&msg, nullptr, 0, 0)) { // Wait for new message
		TranslateMessage(&msg); // Translate WM_KEYDOWN to WM_CHAR
		DispatchMessage(&msg); // Dispatch to WndProc
	} return (int) msg.wParam;
}

ATOM MyRegisterClass(HINSTANCE hInstance) {
	WNDCLASSEXW wcex;
	wcex.cbSize = sizeof(WNDCLASSEX);
	wcex.style = CS_HREDRAW | CS_VREDRAW;
	wcex.lpfnWndProc = WndProc;
	wcex.cbClsExtra = 0;
	wcex.cbWndExtra = 0;
	wcex.hInstance = hInstance;
	wcex.hIcon = LoadIcon(hInstance, MAKEINTRESOURCE(IDI_LOGO));
	wcex.hCursor = LoadCursor(nullptr, IDC_ARROW);
	wcex.hbrBackground = (HBRUSH) (COLOR_WINDOW + 1);
	wcex.lpszMenuName = nullptr;
	wcex.lpszClassName = g_szWindowClass;
	wcex.hIconSm = LoadIcon(wcex.hInstance, MAKEINTRESOURCE(IDI_LOGO));
	return RegisterClassExW(&wcex);
}

BOOL InitInstance(HINSTANCE hInstance, int nCmdShow) {
	g_hInst = hInstance;
	g_hWnd = CreateWindowW(g_szWindowClass, g_szTitle, WS_OVERLAPPEDWINDOW, CW_USEDEFAULT, 0, CW_USEDEFAULT, 0, nullptr, nullptr, hInstance, nullptr);
	if (!g_hWnd) { return FALSE; }
	/*ShowWindow(hWnd, nCmdShow);
	UpdateWindow(hWnd);*/
	return TRUE;
}

LRESULT CALLBACK WndProc(HWND hWnd, UINT message, WPARAM wParam, LPARAM lParam) { // Called by kernel
	static HANDLE hTimer;
	static WCHAR appName[64];
	BOOL bClose = FALSE;
	BOOL bRestoretray = FALSE;

	switch (message) {
	case WM_CREATE:
		// Preprocess arguments
		if (lstrcmpW(g_szCmdLine, L"--restore_tray") == 0) {
			bRestoretray = TRUE;
			HKEY key; DWORD dwDisp;
			if (RegCreateKeyEx(HKEY_CURRENT_USER, REG_CFG, 0, NULL, REG_OPTION_NON_VOLATILE, KEY_WRITE, NULL, &key, &dwDisp) == ERROR_SUCCESS) {
				DWORD value = 0;
				RegSetValueExW(key, REG_HIDETRAYICON, 0, REG_DWORD, (const BYTE*) &value, sizeof(value));
			}
			RegCloseKey(key);
			HWND hKakaoTalkAdGuardMain = FindWindow(L"KakaoTalkAdGuard", NULL);
			if (hKakaoTalkAdGuardMain) {
				SendMessage(hKakaoTalkAdGuardMain, WM_RECHECK, NULL, NULL);
			}
			PostQuitMessage(0);
		}

		bClose = CheckMultipleExecution(g_hInst, hWnd, g_szWindowClass);
		CheckStartup(g_hInst, hWnd); // 저장된 광고 검사 주기를 읽은 뒤 타이머 시작
		hTimer = (HANDLE) SetTimer(hWnd, 1, g_iCheckInterval, (TIMERPROC) TimerProc);
		if (!bClose && !bRestoretray) {
			s_hKakaoWatchWnd = hWnd; // 이후 작업 스케줄러 상태에 맞춰 연동 설정이 바뀌면 감시도 함께 켜고 끔
			if (g_bLinkKakaoTalk) {
				// 카카오톡 시작으로 실행됐으면 카카오톡이 이미 떠 있는 것으로 봄
				StartKakaoWatch(hWnd, g_bLaunchedByKakao);
			}
		}
		if (!g_bHideTrayIcon && !bClose && !bRestoretray) {
			CreateTrayIcon(hWnd, &g_stNID);
		}
		if (!bClose && (g_bShowUpdateBalloon || g_bOpenUpdatePage)) // 곧 끝날 중복 실행은 업데이트 확인 안 함
			CreateThread(NULL, 0, GitHubCheckThread, (LPVOID)hWnd, 0, NULL);
		break;
	case WM_NOTIFYCALLBACK:
		switch (LOWORD(lParam)) {
		case NIN_SELECT:
		case WM_CONTEXTMENU:
		{
			POINT const pt = {LOWORD(wParam), HIWORD(wParam)};
			ShowContextMenu(hWnd, pt);
		}
		break;
		}
		break;
	case WM_RECHECK:
		CheckStartup(g_hInst, hWnd);
		if (!g_bHideTrayIcon) {
			if (CreateTrayIcon(hWnd, &g_stNID))
			{
				WCHAR msgboxHideTray[MAX_LOADSTRING];
				WCHAR msgboxTitle[MAX_LOADSTRING];
				LoadStringW(g_hInst, IDS_MSGBOX_RESTORETRAY, msgboxHideTray, MAX_LOADSTRING);
				LoadStringW(g_hInst, IDS_APP_NAME, msgboxTitle, MAX_LOADSTRING);
				MessageBox(hWnd, msgboxHideTray, msgboxTitle, MB_ICONINFORMATION);
			}
		}
		break;
	case WM_COMMAND:
	{
		switch (LOWORD(wParam)) {
		case IDM_SETTINGS:
			ShowSettingsDialog(hWnd);
			break;
		case IDM_EXIT:
			DestroyWindow(hWnd);
			break;
#ifdef _DEBUG
		case IDM_DEBUG_TEST_NOTICE:
			TestUpdateUI(TRUE);
			break;
		case IDM_DEBUG_TEST_UPDATE:
			TestUpdateUI(FALSE);
			break;
#endif
		default:
			return DefWindowProc(hWnd, message, wParam, lParam);
		}
	}
	break;
	case WM_DESTROY:
		// 프로그램 종료 시 배너 광고 막기 시도
		SetLUDForAllSubkeys();
		KillTimer(hWnd, 1);
		KillTimer(hWnd, TIMER_KAKAOWATCH);
		DeleteTrayIcon(g_stNID);
		PostQuitMessage(0);
		break;
	case WM_ENDSESSION:
		// 윈도우 종료 시 배너 광고 막기 시도
		SetLUDForAllSubkeys();
		break;
	default:
		return DefWindowProc(hWnd, message, wParam, lParam);
	}
	return 0;
}

BOOL CheckStartup(HINSTANCE hInst, HWND hWnd) {
	// Check autoStartup
	HKEY key; DWORD dwDisp;
	RegCreateKeyEx(HKEY_CURRENT_USER, REG_RUN, 0, NULL, REG_OPTION_NON_VOLATILE, KEY_ALL_ACCESS, NULL, &key, &dwDisp);

	g_bAutoStartup = (RegQueryValueExW(key, L"KakaoTalkAdGuard", 0, NULL, 0, NULL) == NO_ERROR);
	RegCloseKey(key);

	// Check HideTrayIcon
	RegCreateKeyEx(HKEY_CURRENT_USER, REG_CFG, 0, NULL, REG_OPTION_NON_VOLATILE, KEY_READ, NULL, &key, &dwDisp);
	DWORD dwType = REG_DWORD;
	DWORD dwValue = 0;
	DWORD dwDataSize = sizeof(DWORD);

	g_bHideTrayIcon = (RegQueryValueExW(key, REG_HIDETRAYICON, 0, &dwType, (LPBYTE)&dwValue, &dwDataSize) == ERROR_SUCCESS && dwValue != 0);

	dwValue = 1;
	g_bShowUpdateBalloon = (RegQueryValueExW(key, REG_SHOWUPDATEBALLOON, 0, &dwType, (LPBYTE)&dwValue, &dwDataSize) == ERROR_SUCCESS && dwValue != 0);

	dwValue = 1;
	g_bOpenUpdatePage = (RegQueryValueExW(key, REG_OPENUPDATEPAGE, 0, &dwType, (LPBYTE)&dwValue, &dwDataSize) == ERROR_SUCCESS && dwValue != 0);

	dwValue = 1;
	g_bUpdateBannerAdRegistry = (RegQueryValueExW(key, REG_UPDATEBANNARADREG, 0, &dwType, (LPBYTE)&dwValue, &dwDataSize) == ERROR_SUCCESS && dwValue != 0);

	// 광고 검사 주기(ms): 값이 없거나 범위를 벗어나면 현재 값 유지
	dwValue = g_iCheckInterval;
	dwDataSize = sizeof(DWORD);
	LSTATUS status = RegQueryValueExW(key, REG_CHECKINTERVAL, 0, &dwType, (LPBYTE)&dwValue, &dwDataSize);
	if (status == ERROR_SUCCESS && dwValue >= CHECKINTERVAL_MIN && dwValue <= CHECKINTERVAL_MAX) {
		g_iCheckInterval = dwValue;
	} else if (status == ERROR_FILE_NOT_FOUND) {
		// 1.1.0.1까지는 UpdateRate라는 이름으로 저장했으므로 한 번 옮겨 둠
		dwDataSize = sizeof(DWORD);
		if (RegQueryValueExW(key, REG_CHECKINTERVAL_OLD, 0, &dwType, (LPBYTE)&dwValue, &dwDataSize) == ERROR_SUCCESS
			&& dwType == REG_DWORD && dwValue >= CHECKINTERVAL_MIN && dwValue <= CHECKINTERVAL_MAX) {
			g_iCheckInterval = dwValue;
			HKEY hWrite;
			if (RegOpenKeyExW(HKEY_CURRENT_USER, REG_CFG, 0, KEY_SET_VALUE, &hWrite) == ERROR_SUCCESS) {
				if (RegSetValueExW(hWrite, REG_CHECKINTERVAL, 0, REG_DWORD, (const BYTE*) &dwValue, sizeof(DWORD)) == ERROR_SUCCESS)
					RegDeleteValueW(hWrite, REG_CHECKINTERVAL_OLD);
				RegCloseKey(hWrite);
			}
		}
	}

	dwValue = 0;
	dwDataSize = sizeof(DWORD);
	g_bLinkKakaoTalk = (RegQueryValueExW(key, REG_LINKKAKAOTALK, 0, &dwType, (LPBYTE)&dwValue, &dwDataSize) == ERROR_SUCCESS && dwValue != 0);

	// 새 버전 알림 창: 자동으로 닫기, 닫을 시간(초), 불투명도(%). 값이 없거나 범위를 벗어나면 현재 값 유지
	dwValue = 0;
	dwDataSize = sizeof(DWORD);
	if (RegQueryValueExW(key, REG_NOTICEAUTOCLOSE, 0, &dwType, (LPBYTE)&dwValue, &dwDataSize) == ERROR_SUCCESS)
		g_bNoticeAutoClose = (dwValue != 0);
	dwDataSize = sizeof(DWORD);
	if (RegQueryValueExW(key, REG_NOTICECLOSESEC, 0, &dwType, (LPBYTE)&dwValue, &dwDataSize) == ERROR_SUCCESS && dwValue >= NOTICECLOSE_MIN && dwValue <= NOTICECLOSE_MAX)
		g_iNoticeCloseSec = dwValue;
	dwDataSize = sizeof(DWORD);
	if (RegQueryValueExW(key, REG_NOTICEOPACITY, 0, &dwType, (LPBYTE)&dwValue, &dwDataSize) == ERROR_SUCCESS && dwValue >= NOTICEOPACITY_MIN && dwValue <= NOTICEOPACITY_MAX)
		g_iNoticeOpacity = dwValue;

	RegCloseKey(key);

	// 작업 스케줄러에서 연동 작업을 직접 지우거나 만든 경우 설정을 실제 상태에 맞춤
	SyncKakaoLinkState();

	// 배너 광고 막기
	SetLUDForAllSubkeys();

	return 0;
}

BOOL SetStartup(BOOL bEnable) {
	HKEY key; DWORD dwDisp;
	if (RegCreateKeyEx(HKEY_CURRENT_USER, REG_RUN, 0, NULL, REG_OPTION_NON_VOLATILE, KEY_ALL_ACCESS, NULL, &key, &dwDisp) != ERROR_SUCCESS) {
		return FALSE;
	}

	BOOL bResult;
	if (bEnable) {
		WCHAR szFileName[MAX_PATH];
		WCHAR szFileNameFinal[MAX_PATH + 16] = L"\"";
		GetModuleFileName(NULL, szFileName, MAX_PATH);
		lstrcatW(szFileNameFinal, szFileName);
		lstrcatW(szFileNameFinal, L"\"");
		lstrcatW(szFileNameFinal, L" ");
		lstrcatW(szFileNameFinal, STARTUP_ARG);
		bResult = (RegSetValueExW(key, L"KakaoTalkAdGuard", 0, REG_SZ, (LPBYTE) szFileNameFinal, (lstrlenW(szFileNameFinal) + 1) * sizeof(WCHAR)) == ERROR_SUCCESS);
	} else {
		LSTATUS status = RegDeleteValueW(key, L"KakaoTalkAdGuard");
		bResult = (status == ERROR_SUCCESS || status == ERROR_FILE_NOT_FOUND);
	}
	RegCloseKey(key);
	if (bResult) {
		g_bAutoStartup = bEnable;
	}
	return bResult;
}

static BOOL WriteConfigDword(LPCWSTR szName, DWORD value) {
	HKEY key; DWORD dwDisp;
	if (RegCreateKeyEx(HKEY_CURRENT_USER, REG_CFG, 0, NULL, REG_OPTION_NON_VOLATILE, KEY_WRITE, NULL, &key, &dwDisp) != ERROR_SUCCESS) {
		return FALSE;
	}
	BOOL bResult = (RegSetValueExW(key, szName, 0, REG_DWORD, (const BYTE*)&value, sizeof(value)) == ERROR_SUCCESS);
	RegCloseKey(key);
	return bResult;
}

BOOL WriteConfigBool(LPCWSTR szName, BOOL bValue) {
	return WriteConfigDword(szName, bValue ? 1 : 0);
}

// 환경 설정 창 열기 (이미 열려 있으면 앞으로 가져오기)
VOID ShowSettingsDialog(HWND hWnd) {
	if (g_hSettingsDlg != NULL) {
		SetForegroundWindow(g_hSettingsDlg);
		return;
	}
	INITCOMMONCONTROLSEX icc = {sizeof(icc), ICC_STANDARD_CLASSES | ICC_UPDOWN_CLASS | ICC_BAR_CLASSES};
	InitCommonControlsEx(&icc);
	DialogBoxW(g_hInst, MAKEINTRESOURCE(IDD_SETTINGS), hWnd, SettingsDlgProc);
}

// 카카오톡 종료 감시 시작. bKakaoSeen이 FALSE면 카카오톡이 한 번 보인 뒤부터 종료를 감시
static BOOL      s_bKakaoSeen = FALSE;
static ULONGLONG s_ullKakaoGoneSince = 0; // 카카오톡이 없어진 것을 처음 본 시각 (0이면 실행 중)
VOID StartKakaoWatch(HWND hWnd, BOOL bKakaoSeen) {
	s_bKakaoSeen = bKakaoSeen;
	s_ullKakaoGoneSince = 0;
	SetTimer(hWnd, TIMER_KAKAOWATCH, KAKAOWATCH_INTERVAL, (TIMERPROC) TimerProc);
}

// 연동 설정(레지스트리)을 작업 스케줄러에 연동 작업이 있는지에 맞춤
// 작업을 확인하지 못하면(권한 부족 등) 설정을 그대로 둠
VOID SyncKakaoLinkState() {
	LinkTaskState state = QueryKakaoLinkTask(TRUE); // '사용 안 함'으로 바꾼 작업은 꺼진 것으로 봄
	if (state == LINK_TASK_UNKNOWN) return;
	BOOL bTaskExists = (state == LINK_TASK_PRESENT);
	if (bTaskExists == g_bLinkKakaoTalk) return;

	WriteConfigBool(REG_LINKKAKAOTALK, bTaskExists);
	g_bLinkKakaoTalk = bTaskExists;
	if (s_hKakaoWatchWnd == NULL) return; // 프로그램 시작 중이면 WM_CREATE에서 감시 시작 여부를 정함
	if (bTaskExists) {
		StartKakaoWatch(s_hKakaoWatchWnd, FALSE);
	} else {
		KillTimer(s_hKakaoWatchWnd, TIMER_KAKAOWATCH);
	}
}

// 카카오톡 연동 켜기/끄기 (관리자 권한으로 작업 등록/해제). 실패하거나 취소하면 설정을 바꾸지 않음
static VOID ChangeKakaoLink(HWND hDlg, BOOL bEnable) {
	std::wstring kakaoPath;
	if (bEnable && !FindKakaoTalkPath(kakaoPath)) {
		// 실행 중인 카카오톡도, 설치 정보도 없으면 직접 고르게 함
		WCHAR szFile[MAX_PATH] = L"KakaoTalk.exe";
		WCHAR szTitle[MAX_LOADSTRING];
		LoadStringW(g_hInst, IDS_SELECT_KAKAOTALK, szTitle, MAX_LOADSTRING);
		OPENFILENAMEW ofn = {sizeof(ofn)};
		ofn.hwndOwner = hDlg;
		ofn.lpstrFilter = L"KakaoTalk.exe\0KakaoTalk.exe\0";
		ofn.lpstrFile = szFile;
		ofn.nMaxFile = MAX_PATH;
		ofn.lpstrTitle = szTitle;
		ofn.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;
		if (!GetOpenFileNameW(&ofn)) return;
		kakaoPath = szFile;
	}

	DWORD dwResult = RequestKakaoLink(hDlg, bEnable, kakaoPath.c_str());
	if (dwResult == ERROR_CANCELLED) return; // UAC 창에서 취소
	if (dwResult != ERROR_SUCCESS) {
		WCHAR szFormat[MAX_LOADSTRING];
		WCHAR szMsg[MAX_LOADSTRING + 16];
		WCHAR szTitle[MAX_LOADSTRING];
		LoadStringW(g_hInst, IDS_MSGBOX_LINK_FAILED, szFormat, MAX_LOADSTRING);
		LoadStringW(g_hInst, IDS_APP_NAME, szTitle, MAX_LOADSTRING);
		swprintf_s(szMsg, szFormat, dwResult);
		MessageBox(hDlg, szMsg, szTitle, MB_ICONWARNING);
		return;
	}

	WriteConfigBool(REG_LINKKAKAOTALK, bEnable);
	g_bLinkKakaoTalk = bEnable;
	if (bEnable) {
		StartKakaoWatch(g_hWnd, FALSE);
	} else {
		KillTimer(g_hWnd, TIMER_KAKAOWATCH);
	}
}

// 환경 설정 창에서 '확인'을 눌렀을 때 바뀐 항목만 반영
static VOID ApplySettings(HWND hDlg) {
	BOOL bAutoStartup = (IsDlgButtonChecked(hDlg, IDC_CHK_AUTOSTARTUP) == BST_CHECKED);
	BOOL bHideTrayIcon = (IsDlgButtonChecked(hDlg, IDC_CHK_HIDETRAYICON) == BST_CHECKED);
	BOOL bUpdateBannerAdRegistry = (IsDlgButtonChecked(hDlg, IDC_CHK_UPDATEBANNERADREGISTRY) == BST_CHECKED);
	BOOL bShowUpdateBalloon = (IsDlgButtonChecked(hDlg, IDC_CHK_SHOWUPDATEBALLOON) == BST_CHECKED);
	BOOL bOpenUpdatePage = (IsDlgButtonChecked(hDlg, IDC_CHK_OPENNEWVERSIONPAGE) == BST_CHECKED);

	if (bAutoStartup != g_bAutoStartup) {
		SetStartup(bAutoStartup);
	}
	if (bUpdateBannerAdRegistry != g_bUpdateBannerAdRegistry && WriteConfigBool(REG_UPDATEBANNARADREG, bUpdateBannerAdRegistry)) {
		g_bUpdateBannerAdRegistry = bUpdateBannerAdRegistry;
		SetLUDForAllSubkeys(); // 켠 즉시 한 번 적용
	}
	if (bShowUpdateBalloon != g_bShowUpdateBalloon && WriteConfigBool(REG_SHOWUPDATEBALLOON, bShowUpdateBalloon)) {
		g_bShowUpdateBalloon = bShowUpdateBalloon;
	}
	if (bOpenUpdatePage != g_bOpenUpdatePage && WriteConfigBool(REG_OPENUPDATEPAGE, bOpenUpdatePage)) {
		g_bOpenUpdatePage = bOpenUpdatePage;
	}
	// 새 버전 알림 창: 닫을 시간의 범위 검사는 IDOK 처리에서 이미 끝난 상태
	BOOL bNoticeAutoClose = (IsDlgButtonChecked(hDlg, IDC_CHK_NOTICEAUTOCLOSE) == BST_CHECKED);
	if (bNoticeAutoClose != g_bNoticeAutoClose && WriteConfigBool(REG_NOTICEAUTOCLOSE, bNoticeAutoClose)) {
		g_bNoticeAutoClose = bNoticeAutoClose;
	}
	UINT iNoticeCloseSec = GetDlgItemInt(hDlg, IDC_EDIT_NOTICECLOSE, NULL, FALSE);
	if (iNoticeCloseSec != g_iNoticeCloseSec && WriteConfigDword(REG_NOTICECLOSESEC, iNoticeCloseSec)) {
		g_iNoticeCloseSec = iNoticeCloseSec;
	}
	UINT iNoticeOpacity = (UINT) SendDlgItemMessage(hDlg, IDC_SLIDER_NOTICEOPACITY, TBM_GETPOS, 0, 0);
	if (iNoticeOpacity != g_iNoticeOpacity && WriteConfigDword(REG_NOTICEOPACITY, iNoticeOpacity)) {
		g_iNoticeOpacity = iNoticeOpacity;
	}
	// 광고 검사 주기: 범위 검사는 IDOK 처리에서 이미 끝난 상태
	UINT iCheckInterval = GetDlgItemInt(hDlg, IDC_EDIT_CHECKINTERVAL, NULL, FALSE);
	if (iCheckInterval != g_iCheckInterval && WriteConfigDword(REG_CHECKINTERVAL, iCheckInterval)) {
		g_iCheckInterval = iCheckInterval;
		SetTimer(g_hWnd, 1, g_iCheckInterval, (TIMERPROC) TimerProc); // 같은 ID로 다시 걸면 주기만 바뀜
	}
	BOOL bLinkKakaoTalk = (IsDlgButtonChecked(hDlg, IDC_CHK_LINKKAKAOTALK) == BST_CHECKED);
	if (bLinkKakaoTalk != g_bLinkKakaoTalk) {
		ChangeKakaoLink(hDlg, bLinkKakaoTalk);
	}
	// 트레이 아이콘을 숨기면 이 창을 다시 열 수 없으므로 마지막에 안내 메시지와 함께 처리
	if (bHideTrayIcon && !g_bHideTrayIcon) {
		HideTrayIcon(g_hInst, hDlg, g_stNID);
	}
}

// 업데이트 설정 컨트롤 상태 맞추기
// - 시작 시 업데이트 확인을 모두 끄면 [업데이트 확인] 버튼으로 직접 확인할 수 있게 함
// - 알림 창 설정은 알림 창을 켰을 때만, 닫을 시간은 자동으로 닫기를 켰을 때만 바꿀 수 있음
static VOID UpdateCheckButtonVisibility(HWND hDlg) {
	BOOL bNotice = IsDlgButtonChecked(hDlg, IDC_CHK_SHOWUPDATEBALLOON) == BST_CHECKED;
	BOOL bOff = !bNotice && IsDlgButtonChecked(hDlg, IDC_CHK_OPENNEWVERSIONPAGE) != BST_CHECKED;
	ShowWindow(GetDlgItem(hDlg, IDC_BTN_CHECKUPDATE), bOff ? SW_SHOW : SW_HIDE);

	BOOL bAutoClose = bNotice && IsDlgButtonChecked(hDlg, IDC_CHK_NOTICEAUTOCLOSE) == BST_CHECKED;
	EnableWindow(GetDlgItem(hDlg, IDC_CHK_NOTICEAUTOCLOSE), bNotice);
	EnableWindow(GetDlgItem(hDlg, IDC_EDIT_NOTICECLOSE), bAutoClose);
	EnableWindow(GetDlgItem(hDlg, IDC_SPIN_NOTICECLOSE), bAutoClose);
	EnableWindow(GetDlgItem(hDlg, IDC_SLIDER_NOTICEOPACITY), bNotice);
}

static VOID ShowNoticeOpacity(HWND hDlg) {
	WCHAR szText[16];
	swprintf_s(szText, L"%u%%", (UINT) SendDlgItemMessage(hDlg, IDC_SLIDER_NOTICEOPACITY, TBM_GETPOS, 0, 0));
	SetDlgItemTextW(hDlg, IDC_STATIC_NOTICEOPACITY, szText);
}

INT_PTR CALLBACK SettingsDlgProc(HWND hDlg, UINT message, WPARAM wParam, LPARAM lParam) {
	switch (message) {
	case WM_UPDATE_CHECK_DONE:
		EnableWindow(GetDlgItem(hDlg, IDC_BTN_CHECKUPDATE), TRUE);
		return TRUE;
	case WM_HSCROLL:
		if ((HWND) lParam == GetDlgItem(hDlg, IDC_SLIDER_NOTICEOPACITY)) ShowNoticeOpacity(hDlg);
		return TRUE;
	case WM_INITDIALOG:
	{
		g_hSettingsDlg = hDlg;
		HICON hIcon = LoadIcon(g_hInst, MAKEINTRESOURCE(IDI_LOGO));
		SendMessage(hDlg, WM_SETICON, ICON_BIG, (LPARAM) hIcon);
		SendMessage(hDlg, WM_SETICON, ICON_SMALL, (LPARAM) hIcon);

		SyncKakaoLinkState(); // 실행 중에 작업 스케줄러에서 작업을 지웠을 수 있음
		CheckDlgButton(hDlg, IDC_CHK_AUTOSTARTUP, g_bAutoStartup ? BST_CHECKED : BST_UNCHECKED);
		CheckDlgButton(hDlg, IDC_CHK_HIDETRAYICON, g_bHideTrayIcon ? BST_CHECKED : BST_UNCHECKED);
		CheckDlgButton(hDlg, IDC_CHK_LINKKAKAOTALK, g_bLinkKakaoTalk ? BST_CHECKED : BST_UNCHECKED);
		CheckDlgButton(hDlg, IDC_CHK_UPDATEBANNERADREGISTRY, g_bUpdateBannerAdRegistry ? BST_CHECKED : BST_UNCHECKED);
		CheckDlgButton(hDlg, IDC_CHK_SHOWUPDATEBALLOON, g_bShowUpdateBalloon ? BST_CHECKED : BST_UNCHECKED);
		CheckDlgButton(hDlg, IDC_CHK_OPENNEWVERSIONPAGE, g_bOpenUpdatePage ? BST_CHECKED : BST_UNCHECKED);
		CheckDlgButton(hDlg, IDC_CHK_NOTICEAUTOCLOSE, g_bNoticeAutoClose ? BST_CHECKED : BST_UNCHECKED);
		SendDlgItemMessage(hDlg, IDC_EDIT_NOTICECLOSE, EM_SETLIMITTEXT, 3, 0);
		SendDlgItemMessage(hDlg, IDC_SPIN_NOTICECLOSE, UDM_SETRANGE32, NOTICECLOSE_MIN, NOTICECLOSE_MAX);
		SetDlgItemInt(hDlg, IDC_EDIT_NOTICECLOSE, g_iNoticeCloseSec, FALSE);
		SendDlgItemMessage(hDlg, IDC_SLIDER_NOTICEOPACITY, TBM_SETRANGE, FALSE, MAKELPARAM(NOTICEOPACITY_MIN, NOTICEOPACITY_MAX));
		SendDlgItemMessage(hDlg, IDC_SLIDER_NOTICEOPACITY, TBM_SETPAGESIZE, 0, 10);
		SendDlgItemMessage(hDlg, IDC_SLIDER_NOTICEOPACITY, TBM_SETPOS, TRUE, g_iNoticeOpacity);
		ShowNoticeOpacity(hDlg);
		UpdateCheckButtonVisibility(hDlg);

		// 광고 검사 주기: 10 ~ 10000ms, 화살표를 누르고 있으면 증감 폭이 커짐
		UDACCEL accel[] = {{0, 10}, {2, 100}, {5, 1000}};
		SendDlgItemMessage(hDlg, IDC_EDIT_CHECKINTERVAL, EM_SETLIMITTEXT, 5, 0);
		SendDlgItemMessage(hDlg, IDC_SPIN_CHECKINTERVAL, UDM_SETRANGE32, CHECKINTERVAL_MIN, CHECKINTERVAL_MAX);
		SendDlgItemMessage(hDlg, IDC_SPIN_CHECKINTERVAL, UDM_SETACCEL, ARRAYSIZE(accel), (LPARAM) accel);
		SetDlgItemInt(hDlg, IDC_EDIT_CHECKINTERVAL, g_iCheckInterval, FALSE);

		SetForegroundWindow(hDlg);
		return TRUE;
	}
	case WM_COMMAND:
		switch (LOWORD(wParam)) {
		case IDOK:
		{
			BOOL bTranslated = FALSE;
			UINT iCheckInterval = GetDlgItemInt(hDlg, IDC_EDIT_CHECKINTERVAL, &bTranslated, FALSE);
			if (!bTranslated || iCheckInterval < CHECKINTERVAL_MIN || iCheckInterval > CHECKINTERVAL_MAX) {
				WCHAR msgboxRange[MAX_LOADSTRING];
				WCHAR msgboxTitle[MAX_LOADSTRING];
				LoadStringW(g_hInst, IDS_MSGBOX_CHECKINTERVAL_RANGE, msgboxRange, MAX_LOADSTRING);
				LoadStringW(g_hInst, IDS_APP_NAME, msgboxTitle, MAX_LOADSTRING);
				MessageBox(hDlg, msgboxRange, msgboxTitle, MB_ICONWARNING);
				SetFocus(GetDlgItem(hDlg, IDC_EDIT_CHECKINTERVAL));
				SendDlgItemMessage(hDlg, IDC_EDIT_CHECKINTERVAL, EM_SETSEL, 0, -1);
				return TRUE;
			}
			// 알림 창을 닫을 시간: 1 ~ 300초 (입력할 수 있을 때만 검사)
			UINT iNoticeCloseSec = GetDlgItemInt(hDlg, IDC_EDIT_NOTICECLOSE, &bTranslated, FALSE);
			if (IsWindowEnabled(GetDlgItem(hDlg, IDC_EDIT_NOTICECLOSE))
				&& (!bTranslated || iNoticeCloseSec < NOTICECLOSE_MIN || iNoticeCloseSec > NOTICECLOSE_MAX)) {
				WCHAR msgboxRange[MAX_LOADSTRING];
				WCHAR msgboxTitle[MAX_LOADSTRING];
				LoadStringW(g_hInst, IDS_MSGBOX_NOTICECLOSE_RANGE, msgboxRange, MAX_LOADSTRING);
				LoadStringW(g_hInst, IDS_APP_NAME, msgboxTitle, MAX_LOADSTRING);
				MessageBox(hDlg, msgboxRange, msgboxTitle, MB_ICONWARNING);
				SetFocus(GetDlgItem(hDlg, IDC_EDIT_NOTICECLOSE));
				SendDlgItemMessage(hDlg, IDC_EDIT_NOTICECLOSE, EM_SETSEL, 0, -1);
				return TRUE;
			}
			if (!bTranslated || iNoticeCloseSec < NOTICECLOSE_MIN || iNoticeCloseSec > NOTICECLOSE_MAX) {
				SetDlgItemInt(hDlg, IDC_EDIT_NOTICECLOSE, g_iNoticeCloseSec, FALSE); // 꺼져 있어 못 고친 잘못된 값은 저장하지 않음
			}
			ApplySettings(hDlg);
			EndDialog(hDlg, IDOK);
			return TRUE;
		}
		case IDCANCEL:
			EndDialog(hDlg, IDCANCEL);
			return TRUE;
		case IDC_CHK_SHOWUPDATEBALLOON:
		case IDC_CHK_OPENNEWVERSIONPAGE:
		case IDC_CHK_NOTICEAUTOCLOSE:
			if (HIWORD(wParam) == BN_CLICKED) UpdateCheckButtonVisibility(hDlg);
			return TRUE;
		case IDC_BTN_CHECKUPDATE:
			// 확인하는 동안 버튼을 막아 두고, 끝나면 WM_UPDATE_CHECK_DONE으로 다시 풂
			EnableWindow(GetDlgItem(hDlg, IDC_BTN_CHECKUPDATE), FALSE);
			CheckForUpdateManually(hDlg);
			return TRUE;
		}
		break;
	case WM_DESTROY:
		g_hSettingsDlg = NULL;
		break;
	}
	return FALSE;
}

BOOL HideTrayIcon(HINSTANCE hInst, HWND hWnd, NOTIFYICONDATA nid) {
	WCHAR msgboxHideTray[MAX_LOADSTRING];
	WCHAR msgboxTitle[MAX_LOADSTRING];
	LoadStringW(hInst, IDS_MSGBOX_HIDETRAY, msgboxHideTray, MAX_LOADSTRING);
	LoadStringW(g_hInst, IDS_APP_NAME, msgboxTitle, MAX_LOADSTRING);
	MessageBox(hWnd, msgboxHideTray, msgboxTitle, MB_ICONWARNING);

	WriteConfigBool(REG_HIDETRAYICON, TRUE);
	g_bHideTrayIcon = true;
	DeleteTrayIcon(nid);
	return 0;
}

BOOL CheckMultipleExecution(HINSTANCE hInst, HWND hWnd, WCHAR szWindowClass[MAX_LOADSTRING]) {
	CreateMutex(NULL, TRUE, szWindowClass);
	if (GetLastError() == ERROR_ALREADY_EXISTS) {
		// 카카오톡 시작이나 시스템 시작으로 자동 실행된 경우에는 이미 실행 중이어도 알리지 않고 조용히 끝냄
		// (카카오톡 연동과 자동 실행을 함께 켜 두면 로그인할 때 둘이 거의 동시에 실행됨)
		if (!g_bLaunchedByKakao && !g_bLaunchedAtStartup) {
			WCHAR msgboxIsRunning[MAX_LOADSTRING];
			WCHAR msgboxTitle[MAX_LOADSTRING];
			LoadStringW(hInst, IDS_MSGBOX_ISRUNNING, msgboxIsRunning, MAX_LOADSTRING);
			LoadStringW(g_hInst, IDS_APP_NAME, msgboxTitle, MAX_LOADSTRING);
			MessageBox(hWnd, msgboxIsRunning, msgboxTitle, MB_ICONWARNING);
		}
		PostQuitMessage(0);
		return 1;
	}
	return 0;
}

BOOL ShowNewUpdateBalloon(LPCWSTR title, LPCWSTR msg) {
	NOTIFYICONDATA nid = {sizeof(nid)};
	nid.cbSize = sizeof(nid);
	nid.hWnd = g_hWnd;
	nid.uFlags = NIF_MESSAGE | NIF_INFO | NIF_ICON;
	nid.dwInfoFlags = NIIF_INFO;        // 풍선 알림아이콘 종류
	nid.hIcon = LoadIconW(g_hInst, MAKEINTRESOURCE(IDI_LOGO));
	nid.uCallbackMessage = WM_NOTIFYCALLBACK;
	nid.uTimeout = 5000;
	lstrcpyW(nid.szInfo, msg);
	lstrcpyW(nid.szInfoTitle, title);
	return Shell_NotifyIcon(NIM_MODIFY, &nid);
}

BOOL CreateTrayIcon(HWND hWnd, NOTIFYICONDATA* nid) {
	nid->hWnd = hWnd;
	nid->uFlags = NIF_ICON | NIF_TIP | NIF_MESSAGE | NIF_SHOWTIP;
	LoadString(g_hInst, IDS_APP_NAME, nid->szTip, ARRAYSIZE(nid->szTip));
	nid->hIcon = LoadIcon(g_hInst, MAKEINTRESOURCE(IDI_LOGO));
	nid->uCallbackMessage = WM_NOTIFYCALLBACK;
	Shell_NotifyIcon(NIM_ADD, nid);
	nid->uVersion = NOTIFYICON_VERSION_4;
	return Shell_NotifyIcon(NIM_SETVERSION, nid);
}

BOOL DeleteTrayIcon(NOTIFYICONDATA nid) {
	return Shell_NotifyIcon(NIM_DELETE, &nid);
}

BOOL GetAppVersion(LPWSTR szVersion, size_t cchVersion) {
	// 자기 모듈의 버전 리소스를 직접 읽음 (VerQueryValue가 쓸 수 있도록 복사본에서 조회)
	HRSRC hRes = FindResourceW(g_hInst, MAKEINTRESOURCEW(VS_VERSION_INFO), RT_VERSION);
	if (!hRes) return FALSE;
	HGLOBAL hData = LoadResource(g_hInst, hRes);
	DWORD size = SizeofResource(g_hInst, hRes);
	LPVOID pRes = hData ? LockResource(hData) : NULL;
	if (!pRes || size == 0) return FALSE;
	std::vector<BYTE> copy((LPBYTE) pRes, (LPBYTE) pRes + size);

	VS_FIXEDFILEINFO* pInfo = NULL;
	UINT len = 0;
	if (!VerQueryValueW(copy.data(), L"\\", (LPVOID*) &pInfo, &len) || !pInfo || len < sizeof(VS_FIXEDFILEINFO)) return FALSE;
	return swprintf_s(szVersion, cchVersion, L"%u.%u.%u.%u",
		HIWORD(pInfo->dwProductVersionMS), LOWORD(pInfo->dwProductVersionMS),
		HIWORD(pInfo->dwProductVersionLS), LOWORD(pInfo->dwProductVersionLS)) > 0;
}

void ShowContextMenu(HWND hwnd, POINT pt) {
	HMENU hMenu;
	WCHAR szAppName[MAX_LOADSTRING];
	WCHAR szVersion[MAX_LOADSTRING] = L"";
	WCHAR szFullAppName[MAX_LOADSTRING];
	szFullAppName[0] = L'\0';
	LoadStringW(g_hInst, IDS_APP_NAME, szAppName, MAX_LOADSTRING);
	GetAppVersion(szVersion, MAX_LOADSTRING);
	wcscpy_s(szFullAppName, szAppName);
	wcscat_s(szFullAppName, L" ");
	wcscat_s(szFullAppName, szVersion);

	hMenu = LoadMenu(g_hInst, MAKEINTRESOURCE(IDR_TRAY_CONTEXTMENU));
	ModifyMenuW(hMenu, IDM_APP_TITLE, MF_BYCOMMAND | MF_STRING | MF_DISABLED, IDM_APP_TITLE, (LPCWSTR)szFullAppName);
	HMENU hSubMenu = GetSubMenu(hMenu, 0);
#ifdef _DEBUG
	// 디버그 빌드 전용: 현재 버전을 0.0.0.0으로 보고 업데이트 창들을 띄워 봄
	InsertMenuW(hSubMenu, IDM_EXIT, MF_BYCOMMAND | MF_STRING, IDM_DEBUG_TEST_NOTICE, L"[디버그] 새 버전 알림 창 시험");
	InsertMenuW(hSubMenu, IDM_EXIT, MF_BYCOMMAND | MF_STRING, IDM_DEBUG_TEST_UPDATE, L"[디버그] 업데이트 내역 창 시험");
	InsertMenuW(hSubMenu, IDM_EXIT, MF_BYCOMMAND | MF_SEPARATOR, 0, NULL);
#endif
	SetForegroundWindow(hwnd); // our window must be foreground before calling TrackPopupMenu or the menu will not disappear when the user clicks away
	// respect menu drop alignment
	UINT uFlags = TPM_RIGHTBUTTON;
	if (GetSystemMetrics(SM_MENUDROPALIGNMENT) != 0) {
		uFlags |= TPM_RIGHTALIGN;
	} else {
		uFlags |= TPM_LEFTALIGN;
	}
	TrackPopupMenuEx(hSubMenu, uFlags, pt.x, pt.y, hwnd, NULL);
	DestroyMenu(hMenu);
}

HWND hKakaoTalkMain;
HWND hAdFit;
RECT RectKakaoTalkMain;

BOOL CALLBACK EnumChildProcFromMainWin(HWND hwnd, LPARAM lParam) {
	WCHAR className[256] = L"";
	WCHAR windowText[256] = L"";
	GetClassName(hwnd, className, 256);
	GetWindowText(hwnd, windowText, 256);

	if (wcscmp(className, L"EVA_ChildWindow") == 0) {
		HWND parentHandle = GetParent(hwnd);
		if (wcsncmp(windowText, L"OnlineMainView_", 15) == 0) { // Expand chat widget to empty space
			SetWindowPos(hwnd, HWND_TOP, 0, 0, (RectKakaoTalkMain.right - RectKakaoTalkMain.left), (RectKakaoTalkMain.bottom - RectKakaoTalkMain.top - 32), SWP_NOMOVE);
		}
		else if (parentHandle == hKakaoTalkMain) { // 메인 창 광고 컨테이너 숨기기
			ShowWindow(hwnd, SW_HIDE);
			SetWindowPos(hwnd, HWND_BOTTOM, 0, 0, 0, 0, SWP_NOMOVE);
		}
		return TRUE;
	}
	if (wcsncmp(windowText, L"LockModeView_", 13) == 0) { // Expand numpad in Lockdown mode
		HWND hLockdownNumpad = FindWindowEx(hwnd, NULL, L"EVA_ChildWindow", L"");
		if (hLockdownNumpad != NULL)
			SetWindowPos(hwnd, HWND_TOP, 0, 0, (RectKakaoTalkMain.right - RectKakaoTalkMain.left), (RectKakaoTalkMain.bottom - RectKakaoTalkMain.top), SWP_NOMOVE);
	}
	if (wcscmp(className, L"EVA_VH_ListControl_Dblclk") == 0) { // 광고 제거 후 채팅 목록 다시 그리기
		InvalidateRect(hwnd, NULL, TRUE);
		return TRUE;
	}

	return TRUE;
}

BOOL CALLBACK HideAdWindows(HWND hwnd, LPARAM lParam) {
	ShowWindow(hwnd, SW_HIDE);
	SetWindowPos(hwnd, HWND_TOP, 0, 0, 0, 0, SWP_NOMOVE);
	return TRUE;
}

BOOL CALLBACK EnumChildProcFromSubWin(HWND hwnd, LPARAM lParam) {
	WCHAR className[256] = L"";
	WCHAR windowText[256] = L"";
	GetClassName(hwnd, className, 256);
	GetWindowText(hwnd, windowText, 256);

	if (wcscmp(className, L"BannerAdWnd") == 0 || wcscmp(className, L"BannerAdContainer") == 0 || wcscmp(className, L"RichPopWnd") == 0) {
		ShowWindow(hwnd, SW_HIDE);
		return TRUE;
	}
	if (wcscmp(className, L"Chrome_WidgetWin_1") == 0) {
		if (wcscmp(windowText, L"MOMENT 광고") == 0) { // 메인 창 광고 숨기기
			HWND parentHandle = GetParent(hwnd);
			EnumChildWindows(hwnd, HideAdWindows, NULL);
			ShowWindow(hwnd, SW_HIDE);
			ShowWindow(parentHandle, SW_HIDE);
			parentHandle = GetParent(parentHandle);
			ShowWindow(parentHandle, SW_HIDE);
			parentHandle = GetParent(parentHandle);
			ShowWindow(parentHandle, SW_HIDE);
			parentHandle = GetParent(parentHandle);
			ShowWindow(parentHandle, SW_HIDE);
			parentHandle = GetParent(parentHandle);
			ShowWindow(parentHandle, SW_HIDE);
			SetWindowPos(parentHandle, HWND_TOP, 0, 0, 0, 0, SWP_NOMOVE);
		}
	}
	return TRUE;
}

void SetLUDForAllSubkeys() {
	HKEY hParentKey;

	if (!g_bUpdateBannerAdRegistry || RegOpenKeyExW(HKEY_CURRENT_USER, L"SOFTWARE\\Kakao\\AdFit", 0, KEY_READ | KEY_WRITE | KEY_ENUMERATE_SUB_KEYS, &hParentKey) != ERROR_SUCCESS) {
		return;
	}

	DWORD dwIndex = 0;
	wchar_t subkeyName[256];
	DWORD subkeyNameSize = sizeof(subkeyName) / sizeof(wchar_t);
	FILETIME ftLastWritten;

	while (RegEnumKeyExW(hParentKey, dwIndex, subkeyName, &subkeyNameSize, NULL, NULL, NULL, &ftLastWritten) == ERROR_SUCCESS) {

		std::wstring subkeyPath = L"SOFTWARE\\Kakao\\AdFit\\";
		subkeyPath += subkeyName;

		HKEY hSubKey;
		DWORD dwDisp;
		if (RegCreateKeyExW(HKEY_CURRENT_USER, subkeyPath.c_str(), 0, NULL, REG_OPTION_NON_VOLATILE, KEY_WRITE, NULL, &hSubKey, &dwDisp) == ERROR_SUCCESS) {

			auto now = std::chrono::system_clock::now();
			auto posix_time = std::chrono::duration_cast<std::chrono::seconds>(now.time_since_epoch()).count();
			std::wstring str_time = std::to_wstring(posix_time);

			RegSetValueExW(hSubKey, L"LUD", 0, REG_SZ, (const BYTE*)str_time.c_str(), (DWORD)((str_time.length() + 1) * sizeof(wchar_t)));
			RegCloseKey(hSubKey);
		}

		dwIndex++;
		subkeyNameSize = sizeof(subkeyName) / sizeof(wchar_t);
	}
	RegCloseKey(hParentKey);
}

VOID CALLBACK TimerProc(HWND hwnd, UINT message, UINT idEvent, DWORD dwTimer) {
	switch (idEvent) {
		case TIMER_KAKAOWATCH: // 카카오톡 연동: 카카오톡이 끝나면 함께 종료
		{
			if (IsKakaoTalkRunning()) {
				s_bKakaoSeen = TRUE;
				s_ullKakaoGoneSince = 0;
				break;
			}
			if (!s_bKakaoSeen) break;
			// 카카오톡을 다시 실행하면 KakaoTalk.exe가 잠깐 떴다 사라지므로, 
			// 카카오톡이 없어진 뒤 KAKAOWATCH_GRACE(2초)가 지나야 프로그램 종료하게 함
			ULONGLONG ullNow = GetTickCount64();
			if (s_ullKakaoGoneSince == 0) s_ullKakaoGoneSince = ullNow;
			// 환경 설정 창이 열려 있으면 닫힐 때까지 기다림
			if (ullNow - s_ullKakaoGoneSince >= KAKAOWATCH_GRACE && g_hSettingsDlg == NULL && !IsUpdateInProgress()) {
				KillTimer(hwnd, TIMER_KAKAOWATCH);
				DestroyWindow(hwnd);
			}
			break;
		}
		case 1: // Remove KakaoTalk ADs
		{
			// Find main handle
			const WCHAR* kakaoTalkNames[] = {L"카카오톡", L"カカオトーク", L"KakaoTalk"};
			int numNames = sizeof(kakaoTalkNames) / sizeof(kakaoTalkNames[0]);
			for (int i = 0; i < numNames; ++i) {
				hKakaoTalkMain = FindWindow(L"EVA_Window_Dblclk", kakaoTalkNames[i]);
				if (hKakaoTalkMain != NULL)
					break;
			}
			if (hKakaoTalkMain != NULL) // 카카오톡이 실행되어 있지 않으면 진행 안 함
			{
				// 카카오톡 메인 창 광고 막기
				hAdFit = FindWindow(L"EVA_Window_Dblclk", L"");
				if (hAdFit != NULL && IsWindowVisible(hAdFit)) { // 광고 창이 보일 때만 진행
					EnumChildWindows(hAdFit, EnumChildProcFromSubWin, NULL);
				}
				if (IsWindowVisible(hKakaoTalkMain)) { // 카카오톡 메인 창이 보일 때만 진행
					GetWindowRect(hKakaoTalkMain, &RectKakaoTalkMain);
					EnumChildWindows(hKakaoTalkMain, EnumChildProcFromMainWin, NULL);
				}
			}
			break;
		}
	}
}

// 스레드 엔트리 포인트
DWORD WINAPI GitHubCheckThread(LPVOID lpParam) {
	HWND hWnd = (HWND)lpParam;
	CheckForUpdate(hWnd);
	return 0;
}