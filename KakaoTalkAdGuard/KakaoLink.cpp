#include "framework.h"
#include "KakaoTalkAdGuard.h"
#include "KakaoLink.h"
#include <tlhelp32.h>
#include <ntsecapi.h>
#include <sddl.h>
#include <taskschd.h>
#include <wrl/client.h>
#include <vector>
#pragma comment(lib, "taskschd.lib")

using Microsoft::WRL::ComPtr;

// 카카오톡 연동 동작 방식
// - 시작: 작업 스케줄러 작업이 보안 로그의 4688(프로세스 만들기) 이벤트 중 내 계정이 KakaoTalk.exe를 실행한 것을
//         받아 "KakaoTalkAdGuard --kakao"를 실행. 이 이벤트가 남도록 감사 정책 '프로세스 만들기(성공)'을 켬
// - 종료: KakaoTalkAdGuard가 스스로 KakaoTalk.exe가 남아 있는지 감시하다가 없어지면 종료 (main.cpp)
// 작업 등록과 감사 정책 변경은 관리자 권한이 필요해서, 자신을 관리자 권한으로 한 번 더 실행해 처리함

namespace {

// 감사 정책 '프로세스 만들기' 하위 범주. auditpol의 범주 이름은 Windows 언어마다 달라서 GUID로 지정
const GUID AUDIT_PROCESS_CREATION = {0x0CCE922B, 0x69AE, 0x11D9, {0xBE, 0xD3, 0x50, 0x50, 0x54, 0x50, 0x30, 0x30}};
// 계정마다 하나씩 등록. 계정 이름은 바뀔 수 있어서 SID로 구분
const WCHAR LINK_TASK_PREFIX[] = L"KakaoTalkAdGuard link ";
// 연동을 처음 켜기 전의 감사 정책 값. 마지막 연동 작업을 지울 때 되돌림
// 설치 파일이 업데이트하면서 HKLM\Software\KakaoTalkAdGuard를 지우므로 별도 키에 보관
const WCHAR REG_LINK_CFG[] = L"SOFTWARE\\KakaoTalkAdGuardLink";
const WCHAR REG_AUDIT_BACKUP[] = L"AuditProcessCreationBackup";
const WCHAR KAKAOTALK_EXE[] = L"KakaoTalk.exe";

std::wstring XmlEscape(const std::wstring& s) {
	std::wstring out;
	for (wchar_t c : s) {
		switch (c) {
		case L'&':  out += L"&amp;"; break;
		case L'<':  out += L"&lt;"; break;
		case L'>':  out += L"&gt;"; break;
		case L'"':  out += L"&quot;"; break;
		case L'\'': out += L"&apos;"; break;
		default:    out += c;
		}
	}
	return out;
}

BOOL EndsWithKakaoTalkExe(const std::wstring& path) {
	size_t n = ARRAYSIZE(KAKAOTALK_EXE) - 1;
	if (path.size() <= n || path[path.size() - n - 1] != L'\\') return FALSE;
	return lstrcmpiW(path.c_str() + path.size() - n, KAKAOTALK_EXE) == 0;
}

BOOL IsExistingKakaoTalkExe(const std::wstring& path) {
	DWORD attr = GetFileAttributesW(path.c_str());
	return attr != INVALID_FILE_ATTRIBUTES && !(attr & FILE_ATTRIBUTE_DIRECTORY) && EndsWithKakaoTalkExe(path);
}

// 현재 세션의 KakaoTalk.exe 프로세스 ID 목록. 목록을 못 만들면 FALSE
BOOL GetKakaoTalkPids(std::vector<DWORD>& pids) {
	DWORD mySession = 0;
	ProcessIdToSessionId(GetCurrentProcessId(), &mySession);
	HANDLE hSnap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
	if (hSnap == INVALID_HANDLE_VALUE) return FALSE;
	PROCESSENTRY32W pe = {sizeof(pe)};
	for (BOOL ok = Process32FirstW(hSnap, &pe); ok; ok = Process32NextW(hSnap, &pe)) {
		DWORD session = 0;
		if (lstrcmpiW(pe.szExeFile, KAKAOTALK_EXE) == 0 && ProcessIdToSessionId(pe.th32ProcessID, &session) && session == mySession) {
			pids.push_back(pe.th32ProcessID);
		}
	}
	CloseHandle(hSnap);
	return TRUE;
}

BOOL GetCurrentUserSid(std::wstring& sid) {
	HANDLE hToken;
	if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &hToken)) return FALSE;
	DWORD len = 0;
	GetTokenInformation(hToken, TokenUser, NULL, 0, &len);
	std::vector<BYTE> buf(len);
	BOOL ok = len > 0 && GetTokenInformation(hToken, TokenUser, buf.data(), len, &len);
	CloseHandle(hToken);
	LPWSTR szSid = NULL;
	if (!ok || !ConvertSidToStringSidW(((TOKEN_USER*) buf.data())->User.Sid, &szSid)) return FALSE;
	sid = szSid;
	LocalFree(szSid);
	return TRUE;
}

BOOL IsProcessElevated() {
	HANDLE hToken;
	if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &hToken)) return FALSE;
	TOKEN_ELEVATION elevation = {};
	DWORD size = sizeof(elevation);
	BOOL ok = GetTokenInformation(hToken, TokenElevation, &elevation, size, &size);
	CloseHandle(hToken);
	return ok && elevation.TokenIsElevated;
}

std::wstring ModulePath() {
	WCHAR szExe[MAX_PATH] = L"";
	GetModuleFileNameW(NULL, szExe, MAX_PATH);
	return szExe;
}

struct ComInit {
	HRESULT hr;
	ComInit() { hr = CoInitializeEx(NULL, COINIT_APARTMENTTHREADED); }
	~ComInit() { if (SUCCEEDED(hr)) CoUninitialize(); }
};

BOOL IsValidSidString(LPCWSTR szSid) {
	PSID pSid = NULL;
	if (!ConvertStringSidToSidW(szSid, &pSid)) return FALSE;
	LocalFree(pSid);
	return TRUE;
}

// ---- 감사 정책 ----

BOOL EnableSecurityPrivilege() {
	HANDLE hToken;
	if (!OpenProcessToken(GetCurrentProcess(), TOKEN_ADJUST_PRIVILEGES | TOKEN_QUERY, &hToken)) return FALSE;
	TOKEN_PRIVILEGES tp = {1};
	tp.Privileges[0].Attributes = SE_PRIVILEGE_ENABLED;
	BOOL ok = LookupPrivilegeValueW(NULL, SE_SECURITY_NAME, &tp.Privileges[0].Luid)
		&& AdjustTokenPrivileges(hToken, FALSE, &tp, 0, NULL, NULL)
		&& GetLastError() == ERROR_SUCCESS; // ERROR_NOT_ALL_ASSIGNED면 권한 없음
	CloseHandle(hToken);
	return ok;
}

BOOL QueryAuditProcessCreation(ULONG* pInfo) {
	PAUDIT_POLICY_INFORMATION pPolicy = NULL;
	if (!AuditQuerySystemPolicy(&AUDIT_PROCESS_CREATION, 1, &pPolicy)) return FALSE;
	*pInfo = pPolicy->AuditingInformation;
	AuditFree(pPolicy);
	return TRUE;
}

BOOL SetAuditProcessCreation(ULONG info) {
	AUDIT_POLICY_INFORMATION policy = {};
	policy.AuditSubCategoryGuid = AUDIT_PROCESS_CREATION;
	policy.AuditingInformation = info;
	return AuditSetSystemPolicy(&policy, 1);
}

HKEY OpenMachineConfig() {
	HKEY hKey = NULL;
	// x86/x64 빌드가 같은 값을 보도록 64비트 레지스트리 보기 사용 (32비트 Windows에서는 무시됨)
	if (RegCreateKeyExW(HKEY_LOCAL_MACHINE, REG_LINK_CFG, 0, NULL, REG_OPTION_NON_VOLATILE, KEY_READ | KEY_WRITE | KEY_WOW64_64KEY, NULL, &hKey, NULL) != ERROR_SUCCESS)
		return NULL;
	return hKey;
}

// ---- 작업 스케줄러 ----

struct TaskRoot {
	ComPtr<ITaskService> service;
	ComPtr<ITaskFolder> folder;
};

HRESULT OpenTaskRoot(TaskRoot& root) {
	HRESULT hr = CoCreateInstance(CLSID_TaskScheduler, NULL, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&root.service));
	if (FAILED(hr)) return hr;
	VARIANT empty; VariantInit(&empty);
	hr = root.service->Connect(empty, empty, empty, empty);
	if (FAILED(hr)) return hr;
	BSTR path = SysAllocString(L"\\");
	hr = root.service->GetFolder(path, &root.folder);
	SysFreeString(path);
	return hr;
}

HRESULT RegisterLinkTask(const std::wstring& sid, const std::wstring& kakaoPath) {
	WCHAR szExe[MAX_PATH];
	if (!GetModuleFileNameW(NULL, szExe, MAX_PATH)) return HRESULT_FROM_WIN32(GetLastError());

	// XPath 문자열: 경로에 작은따옴표가 있으면 큰따옴표로 감쌈 (Windows 경로에는 큰따옴표가 없음)
	std::wstring lit = (kakaoPath.find(L'\'') != std::wstring::npos) ? L"\"" + kakaoPath + L"\"" : L"'" + kakaoPath + L"'";
	std::wstring cond = L"*[System[EventID=4688]] and *[EventData[Data[@Name='NewProcessName']=" + lit
		+ L"]] and *[EventData[Data[@Name='SubjectUserSid']='" + sid + L"']]";
	// 조건은 QueryList XML 안에서 한 번, 작업 XML 안에서 또 한 번 이스케이프
	std::wstring query = L"<QueryList><Query Id='0' Path='Security'><Select Path='Security'>" + XmlEscape(cond)
		+ L"</Select></Query></QueryList>";
	std::wstring xml =
		L"<?xml version=\"1.0\" encoding=\"UTF-16\"?>\r\n"
		L"<Task version=\"1.2\" xmlns=\"http://schemas.microsoft.com/windows/2004/02/mit/task\">\r\n"
		L"  <RegistrationInfo><Description>카카오톡을 실행할 때 KakaoTalkAdGuard를 실행합니다. KakaoTalkAdGuard 설정 창에서 이 작업을 끌 수 있습니다..</Description></RegistrationInfo>\r\n"
		L"  <Triggers><EventTrigger><Subscription>" + XmlEscape(query) + L"</Subscription></EventTrigger></Triggers>\r\n"
		L"  <Principals><Principal id=\"Author\"><UserId>" + XmlEscape(sid) + L"</UserId>"
		L"<LogonType>InteractiveToken</LogonType><RunLevel>LeastPrivilege</RunLevel></Principal></Principals>\r\n"
		L"  <Settings>"
		L"<MultipleInstancesPolicy>IgnoreNew</MultipleInstancesPolicy><Priority>5</Priority>"
		L"<DisallowStartIfOnBatteries>false</DisallowStartIfOnBatteries><StopIfGoingOnBatteries>false</StopIfGoingOnBatteries>"
		L"<ExecutionTimeLimit>PT0S</ExecutionTimeLimit></Settings>\r\n"
		L"  <Actions Context=\"Author\"><Exec><Command>" + XmlEscape(szExe) + L"</Command><Arguments>" + LINK_ARG_KAKAO + L"</Arguments></Exec></Actions>\r\n"
		L"</Task>\r\n";

	TaskRoot root;
	HRESULT hr = OpenTaskRoot(root);
	if (FAILED(hr)) return hr;
	VARIANT empty; VariantInit(&empty);
	// 관리자·SYSTEM은 모든 권한, 작업 주인(사용자)은 읽기·실행: 일반 권한의 KakaoTalkAdGuard가 작업이 있는지 확인할 수 있게
	std::wstring sddl = L"D:(A;;FA;;;BA)(A;;FA;;;SY)(A;;FRFX;;;" + sid + L")";
	VARIANT varSddl; VariantInit(&varSddl);
	varSddl.vt = VT_BSTR;
	varSddl.bstrVal = SysAllocString(sddl.c_str());
	BSTR bstrName = SysAllocString((LINK_TASK_PREFIX + sid).c_str());
	BSTR bstrXml = SysAllocString(xml.c_str());
	ComPtr<IRegisteredTask> task;
	hr = root.folder->RegisterTask(bstrName, bstrXml, TASK_CREATE_OR_UPDATE, empty, empty, TASK_LOGON_INTERACTIVE_TOKEN, varSddl, &task);
	SysFreeString(bstrXml);
	SysFreeString(bstrName);
	VariantClear(&varSddl);
	return hr;
}

HRESULT DeleteLinkTask(const std::wstring& sid) {
	TaskRoot root;
	HRESULT hr = OpenTaskRoot(root);
	if (FAILED(hr)) return hr;
	BSTR bstrName = SysAllocString((LINK_TASK_PREFIX + sid).c_str());
	hr = root.folder->DeleteTask(bstrName, 0);
	SysFreeString(bstrName);
	if (hr == HRESULT_FROM_WIN32(ERROR_FILE_NOT_FOUND)) hr = S_OK; // 이미 없음
	return hr;
}

// 남아 있는 연동 작업 수 (다른 계정 것 포함). 실패하면 -1
int CountLinkTasks() {
	TaskRoot root;
	if (FAILED(OpenTaskRoot(root))) return -1;
	ComPtr<IRegisteredTaskCollection> tasks;
	LONG count = 0;
	if (FAILED(root.folder->GetTasks(TASK_ENUM_HIDDEN, &tasks)) || FAILED(tasks->get_Count(&count))) return -1;
	int found = 0;
	size_t prefixLen = ARRAYSIZE(LINK_TASK_PREFIX) - 1;
	for (LONG i = 1; i <= count; ++i) { // 1부터 시작
		VARIANT index; VariantInit(&index);
		index.vt = VT_I4;
		index.lVal = i;
		ComPtr<IRegisteredTask> task;
		BSTR bstrName = NULL;
		if (SUCCEEDED(tasks->get_Item(index, &task)) && SUCCEEDED(task->get_Name(&bstrName)) && bstrName) {
			if (wcsncmp(bstrName, LINK_TASK_PREFIX, prefixLen) == 0) ++found;
			SysFreeString(bstrName);
		}
	}
	return found;
}

// ---- 관리자 권한으로 실행됐을 때의 처리 ----

DWORD EnableLink(LPCWSTR szSid, LPCWSTR szKakaoPath) {
	if (!IsValidSidString(szSid) || !IsExistingKakaoTalkExe(szKakaoPath)) return ERROR_INVALID_PARAMETER;
	if (!EnableSecurityPrivilege()) return ERROR_PRIVILEGE_NOT_HELD;
	ULONG before = 0;
	if (!QueryAuditProcessCreation(&before)) return GetLastError();

	HRESULT hr = RegisterLinkTask(szSid, szKakaoPath);
	if (FAILED(hr)) return (DWORD) hr;

	if (!(before & POLICY_AUDIT_EVENT_SUCCESS)) {
		// 처음 켤 때의 값만 백업 (다른 계정이 먼저 켰다면 그때 백업한 값을 유지)
		HKEY hKey = OpenMachineConfig();
		if (hKey) {
			if (RegQueryValueExW(hKey, REG_AUDIT_BACKUP, NULL, NULL, NULL, NULL) != ERROR_SUCCESS) {
				DWORD value = before;
				RegSetValueExW(hKey, REG_AUDIT_BACKUP, 0, REG_DWORD, (const BYTE*) &value, sizeof(value));
			}
			RegCloseKey(hKey);
		}
		if (!SetAuditProcessCreation(before | POLICY_AUDIT_EVENT_SUCCESS)) {
			DWORD err = GetLastError();
			DeleteLinkTask(szSid);
			return err ? err : ERROR_GEN_FAILURE;
		}
	}
	return ERROR_SUCCESS;
}

// 연동 작업이 하나도 안 남았을 때만 감사 정책을 켜기 전 상태로 되돌림
VOID RestoreAuditIfNoLinkTasks() {
	if (CountLinkTasks() != 0) return;
	HKEY hKey = OpenMachineConfig();
	if (!hKey) return;
	DWORD backup = 0, size = sizeof(backup), type = 0;
	BOOL bRestored = RegQueryValueExW(hKey, REG_AUDIT_BACKUP, NULL, &type, (LPBYTE) &backup, &size) == ERROR_SUCCESS && type == REG_DWORD
		&& EnableSecurityPrivilege()
		&& SetAuditProcessCreation(POLICY_AUDIT_EVENT_NONE) // 일단 끄고
		&& (backup == 0 || SetAuditProcessCreation(backup)); // 원래 켜져 있던 항목만 다시 켬
	RegCloseKey(hKey);
	if (bRestored) {
		RegDeleteKeyExW(HKEY_LOCAL_MACHINE, REG_LINK_CFG, KEY_WOW64_64KEY, 0); // 백업 값만 있던 키
	}
}

DWORD DisableLink(LPCWSTR szSid) {
	if (!IsValidSidString(szSid)) return ERROR_INVALID_PARAMETER;
	HRESULT hr = DeleteLinkTask(szSid);
	if (FAILED(hr)) return (DWORD) hr;
	RestoreAuditIfNoLinkTasks();
	return ERROR_SUCCESS;
}

// 작업의 첫 번째 실행 동작이 실행하는 파일 경로
std::wstring GetTaskExecPath(IRegisteredTask* task) {
	std::wstring path;
	ComPtr<ITaskDefinition> def;
	ComPtr<IActionCollection> actions;
	ComPtr<IAction> action;
	ComPtr<IExecAction> exec;
	BSTR bstrPath = NULL;
	if (SUCCEEDED(task->get_Definition(&def)) && SUCCEEDED(def->get_Actions(&actions))
		&& SUCCEEDED(actions->get_Item(1, &action)) && SUCCEEDED(action.As(&exec))
		&& SUCCEEDED(exec->get_Path(&bstrPath)) && bstrPath) {
		path = bstrPath;
		SysFreeString(bstrPath);
	}
	return path;
}

// 설치 제거: 이 실행 파일(szExe)을 실행하는 연동 작업을 계정과 상관없이 모두 지움 (관리자 권한 필요)
DWORD PurgeLinkTasks(LPCWSTR szExe) {
	TaskRoot root;
	HRESULT hr = OpenTaskRoot(root);
	if (FAILED(hr)) return (DWORD) hr;
	ComPtr<IRegisteredTaskCollection> tasks;
	LONG count = 0;
	hr = root.folder->GetTasks(TASK_ENUM_HIDDEN, &tasks);
	if (SUCCEEDED(hr)) hr = tasks->get_Count(&count);
	if (FAILED(hr)) return (DWORD) hr;

	std::vector<std::wstring> names;
	size_t prefixLen = ARRAYSIZE(LINK_TASK_PREFIX) - 1;
	for (LONG i = 1; i <= count; ++i) {
		VARIANT index; VariantInit(&index);
		index.vt = VT_I4;
		index.lVal = i;
		ComPtr<IRegisteredTask> task;
		BSTR bstrName = NULL;
		if (SUCCEEDED(tasks->get_Item(index, &task)) && SUCCEEDED(task->get_Name(&bstrName)) && bstrName) {
			if (wcsncmp(bstrName, LINK_TASK_PREFIX, prefixLen) == 0 && lstrcmpiW(GetTaskExecPath(task.Get()).c_str(), szExe) == 0)
				names.push_back(bstrName);
			SysFreeString(bstrName);
		}
	}
	for (auto& name : names) { // 목록을 다 읽은 뒤에 지움
		BSTR bstrName = SysAllocString(name.c_str());
		root.folder->DeleteTask(bstrName, 0);
		SysFreeString(bstrName);
	}
	RestoreAuditIfNoLinkTasks();
	return ERROR_SUCCESS;
}

// 자신을 관리자 권한으로 실행하고 끝날 때까지 기다림. 끝난 프로세스의 종료 코드를 돌려줌
DWORD RunElevatedSelf(HWND hWnd, const std::wstring& params) {
	std::wstring exe = ModulePath();
	SHELLEXECUTEINFOW sei = {sizeof(sei)};
	sei.fMask = SEE_MASK_NOCLOSEPROCESS | SEE_MASK_NOASYNC;
	sei.hwnd = hWnd;
	sei.lpVerb = L"runas";
	sei.lpFile = exe.c_str();
	sei.lpParameters = params.c_str();
	sei.nShow = SW_HIDE;
	if (!ShellExecuteExW(&sei)) return GetLastError(); // UAC 취소면 ERROR_CANCELLED
	if (!sei.hProcess) return ERROR_GEN_FAILURE;

	DWORD dwExit = ERROR_GEN_FAILURE;
	if (WaitForSingleObject(sei.hProcess, 60000) != WAIT_OBJECT_0) {
		dwExit = WAIT_TIMEOUT;
	} else {
		GetExitCodeProcess(sei.hProcess, &dwExit);
	}
	CloseHandle(sei.hProcess);
	return dwExit;
}

// 설치 제거 프로그램이 실행: 이 실행 파일을 가리키는 연동 작업 정리
DWORD UninstallLink() {
	std::wstring exe = ModulePath();
	if (IsProcessElevated()) return PurgeLinkTasks(exe.c_str());
	// 일반 권한이면 내 연동 작업이 있을 때만 관리자 권한을 요청 (기능을 쓰지 않았다면 UAC 창을 띄우지 않음)
	if (QueryKakaoLinkTask(FALSE) == LINK_TASK_ABSENT) return ERROR_SUCCESS;
	return RunElevatedSelf(NULL, std::wstring(LINK_ARG_PURGE) + L" \"" + exe + L"\"");
}

} // namespace

BOOL IsKakaoTalkRunning() {
	std::vector<DWORD> pids;
	if (!GetKakaoTalkPids(pids)) return TRUE; // 확인 못 하면 실행 중으로 보고 종료하지 않음
	return !pids.empty();
}

BOOL FindKakaoTalkPath(std::wstring& path) {
	// 1. 실행 중인 카카오톡 (작업 스케줄러 이벤트에 남는 경로와 같은 형식)
	std::vector<DWORD> pids;
	GetKakaoTalkPids(pids);
	for (DWORD pid : pids) {
		HANDLE hProcess = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
		if (!hProcess) continue;
		WCHAR szPath[MAX_PATH * 2];
		DWORD size = ARRAYSIZE(szPath);
		BOOL ok = QueryFullProcessImageNameW(hProcess, 0, szPath, &size);
		CloseHandle(hProcess);
		if (ok && IsExistingKakaoTalkExe(szPath)) {
			path = szPath;
			return TRUE;
		}
	}

	// 2. '설치된 앱'에 등록된 카카오톡 정보 (DisplayIcon = "...\KakaoTalk.exe",0 형식)
	struct { HKEY root; DWORD flags; } sources[] = {
		{HKEY_LOCAL_MACHINE, RRF_SUBKEY_WOW6432KEY},
		{HKEY_LOCAL_MACHINE, RRF_SUBKEY_WOW6464KEY},
		{HKEY_CURRENT_USER, 0},
	};
	for (auto& src : sources) {
		WCHAR szIcon[MAX_PATH * 2];
		DWORD size = sizeof(szIcon);
		if (RegGetValueW(src.root, L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\KakaoTalk", L"DisplayIcon",
			RRF_RT_REG_SZ | src.flags, NULL, szIcon, &size) != ERROR_SUCCESS)
			continue;
		std::wstring candidate;
		for (WCHAR* p = szIcon; *p; ++p) {
			if (*p != L'"') candidate += *p;
		}
		size_t comma = candidate.rfind(L',');
		if (comma != std::wstring::npos && comma > candidate.rfind(L'\\')) candidate.resize(comma); // 아이콘 번호 제거
		if (IsExistingKakaoTalkExe(candidate)) {
			path = candidate;
			return TRUE;
		}
	}
	return FALSE;
}

DWORD RequestKakaoLink(HWND hWnd, BOOL bEnable, LPCWSTR szKakaoPath) {
	// 관리자 권한을 다른 계정으로 받아도 작업은 지금 로그인한 계정으로 등록되도록 SID를 넘김
	std::wstring sid;
	if (!GetCurrentUserSid(sid)) return GetLastError();
	std::wstring params = std::wstring(bEnable ? LINK_ARG_ENABLE : LINK_ARG_DISABLE) + L" " + sid;
	if (bEnable) params += L" \"" + std::wstring(szKakaoPath) + L"\"";
	return RunElevatedSelf(hWnd, params);
}

LinkTaskState QueryKakaoLinkTask(BOOL bEnabledOnly) {
	std::wstring sid;
	if (!GetCurrentUserSid(sid)) return LINK_TASK_UNKNOWN;
	ComInit com;
	TaskRoot root;
	if (FAILED(OpenTaskRoot(root))) return LINK_TASK_UNKNOWN;
	BSTR bstrName = SysAllocString((LINK_TASK_PREFIX + sid).c_str());
	ComPtr<IRegisteredTask> task;
	HRESULT hr = root.folder->GetTask(bstrName, &task);
	SysFreeString(bstrName);
	if (hr == HRESULT_FROM_WIN32(ERROR_FILE_NOT_FOUND) || hr == HRESULT_FROM_WIN32(ERROR_PATH_NOT_FOUND)) return LINK_TASK_ABSENT;
	if (FAILED(hr)) return LINK_TASK_UNKNOWN; // 읽을 권한이 없는 경우 등
	if (bEnabledOnly) {
		VARIANT_BOOL enabled = VARIANT_TRUE;
		if (SUCCEEDED(task->get_Enabled(&enabled)) && enabled == VARIANT_FALSE) return LINK_TASK_ABSENT;
	}
	return LINK_TASK_PRESENT;
}

BOOL HandleKakaoLinkCommand(int argc, LPWSTR* argv, DWORD* pExitCode) {
	if (argc >= 2 && lstrcmpiW(argv[1], LINK_ARG_UNINSTALL) == 0) {
		ComInit com;
		*pExitCode = UninstallLink();
		return TRUE;
	}
	if (argc >= 3 && lstrcmpiW(argv[1], LINK_ARG_PURGE) == 0) {
		ComInit com;
		*pExitCode = PurgeLinkTasks(argv[2]);
		return TRUE;
	}
	if (argc >= 4 && lstrcmpiW(argv[1], LINK_ARG_ENABLE) == 0) {
		ComInit com;
		*pExitCode = EnableLink(argv[2], argv[3]);
		return TRUE;
	}
	if (argc >= 3 && lstrcmpiW(argv[1], LINK_ARG_DISABLE) == 0) {
		ComInit com;
		*pExitCode = DisableLink(argv[2]);
		return TRUE;
	}
	return FALSE;
}
