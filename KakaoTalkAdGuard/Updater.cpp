#include "framework.h"
#include "KakaoTalkAdGuard.h"
#include "Updater.h"
#include <winhttp.h>
#include <commctrl.h>
#include <bcrypt.h>
#include <string>
#include <vector>
#include <utility>
#pragma comment(lib, "winhttp.lib")
#pragma comment(lib, "bcrypt.lib")

// main.cpp
extern HINSTANCE g_hInst;
extern HWND      g_hWnd;
extern BOOL      g_bShowUpdateBalloon;
extern BOOL      g_bOpenUpdatePage;
extern BOOL      g_bNoticeAutoClose;
extern UINT      g_iNoticeCloseSec;
extern UINT      g_iNoticeOpacity;

namespace {

const WCHAR RELEASES_API[] = L"https://api.github.com/repos/kndol/KakaoTalkAdGuard/releases?per_page=20";
const WCHAR RELEASES_PAGE[] = L"https://github.com/kndol/KakaoTalkAdGuard/releases/latest";
const WCHAR UPDATE_TEMP_DIR[] = L"KakaoTalkAdGuard_update";
const WCHAR UPDATER_EXE[] = L"KakaoTalkAdGuard_updater.exe";
#ifdef _WIN64
const WCHAR PORTABLE_ASSET[] = L"KakaoTalkAdGuard.x64.exe";
#else
const WCHAR PORTABLE_ASSET[] = L"KakaoTalkAdGuard.x86.exe";
#endif
const size_t MAX_API_BODY = 8 * 1024 * 1024;

UINT const WM_UPDATE_PROGRESS = WM_APP + 20; // wParam: 받은 비율(%)
UINT const WM_UPDATE_DONE = WM_APP + 21;     // wParam: DownloadResult, lParam: 오류 코드

enum DownloadResult { DOWNLOAD_OK, DOWNLOAD_FAILED, DOWNLOAD_BAD_HASH };
enum InstallKind { INSTALL_PORTABLE, INSTALL_CURRENTUSER, INSTALL_ALLUSERS };

volatile LONG s_lUpdateInProgress = 0;

// ---- 작은 JSON 파서 (GitHub API 응답용) ----

struct Json {
	enum Type { Null, Bool, Number, String, Array, Object } type = Null;
	bool b = false;
	double num = 0;
	std::wstring str;
	std::vector<Json> arr;
	std::vector<std::pair<std::wstring, Json>> obj;

	const Json* Get(const wchar_t* key) const {
		for (auto& kv : obj) {
			if (kv.first == key) return &kv.second;
		}
		return nullptr;
	}
	std::wstring GetStr(const wchar_t* key) const {
		const Json* v = Get(key);
		return (v && v->type == String) ? v->str : std::wstring();
	}
	bool GetBool(const wchar_t* key) const {
		const Json* v = Get(key);
		return v && v->type == Bool && v->b;
	}
};

class JsonParser {
public:
	// 문자열을 복사해 둠: JsonParser parser(Utf8ToWide(body)); 처럼 임시 문자열을 넘겨도 안전하도록
	explicit JsonParser(std::wstring s) : m_s(std::move(s)) {}
	bool Parse(Json& out) {
		if (!Value(out, 0)) return false;
		Ws();
		return m_i == m_s.size();
	}
private:
	const std::wstring m_s;
	size_t m_i = 0;

	void Ws() { while (m_i < m_s.size() && (m_s[m_i] == L' ' || m_s[m_i] == L'\t' || m_s[m_i] == L'\r' || m_s[m_i] == L'\n')) ++m_i; }
	bool Lit(const wchar_t* lit) {
		size_t n = wcslen(lit);
		if (m_s.compare(m_i, n, lit) != 0) return false;
		m_i += n;
		return true;
	}
	static int Hex(wchar_t c) {
		if (c >= L'0' && c <= L'9') return c - L'0';
		if (c >= L'a' && c <= L'f') return c - L'a' + 10;
		if (c >= L'A' && c <= L'F') return c - L'A' + 10;
		return -1;
	}
	bool Str(std::wstring& out) {
		if (m_i >= m_s.size() || m_s[m_i] != L'"') return false;
		++m_i;
		while (m_i < m_s.size()) {
			wchar_t c = m_s[m_i++];
			if (c == L'"') return true;
			if (c != L'\\') { out += c; continue; }
			if (m_i >= m_s.size()) return false;
			wchar_t e = m_s[m_i++];
			switch (e) {
			case L'"': out += L'"'; break;
			case L'\\': out += L'\\'; break;
			case L'/': out += L'/'; break;
			case L'b': out += L'\b'; break;
			case L'f': out += L'\f'; break;
			case L'n': out += L'\n'; break;
			case L'r': out += L'\r'; break;
			case L't': out += L'\t'; break;
			case L'u': {
				if (m_i + 4 > m_s.size()) return false;
				int v = 0;
				for (int k = 0; k < 4; ++k) {
					int h = Hex(m_s[m_i++]);
					if (h < 0) return false;
					v = v * 16 + h;
				}
				out += (wchar_t) v; // 서로게이트 쌍은 두 개의 \u 로 오므로 그대로 이어 붙이면 됨
				break;
			}
			default: return false;
			}
		}
		return false;
	}
	bool Value(Json& v, int depth) {
		if (depth > 64) return false;
		Ws();
		if (m_i >= m_s.size()) return false;
		wchar_t c = m_s[m_i];
		if (c == L'{') {
			v.type = Json::Object;
			++m_i; Ws();
			if (m_i < m_s.size() && m_s[m_i] == L'}') { ++m_i; return true; }
			for (;;) {
				std::wstring key;
				Ws();
				if (!Str(key)) return false;
				Ws();
				if (m_i >= m_s.size() || m_s[m_i] != L':') return false;
				++m_i;
				Json child;
				if (!Value(child, depth + 1)) return false;
				v.obj.emplace_back(std::move(key), std::move(child));
				Ws();
				if (m_i >= m_s.size()) return false;
				if (m_s[m_i] == L',') { ++m_i; continue; }
				if (m_s[m_i] == L'}') { ++m_i; return true; }
				return false;
			}
		}
		if (c == L'[') {
			v.type = Json::Array;
			++m_i; Ws();
			if (m_i < m_s.size() && m_s[m_i] == L']') { ++m_i; return true; }
			for (;;) {
				Json child;
				if (!Value(child, depth + 1)) return false;
				v.arr.push_back(std::move(child));
				Ws();
				if (m_i >= m_s.size()) return false;
				if (m_s[m_i] == L',') { ++m_i; continue; }
				if (m_s[m_i] == L']') { ++m_i; return true; }
				return false;
			}
		}
		if (c == L'"') { v.type = Json::String; return Str(v.str); }
		if (Lit(L"true")) { v.type = Json::Bool; v.b = true; return true; }
		if (Lit(L"false")) { v.type = Json::Bool; v.b = false; return true; }
		if (Lit(L"null")) { v.type = Json::Null; return true; }
		// 숫자
		size_t start = m_i;
		while (m_i < m_s.size() && wcschr(L"+-0123456789.eE", m_s[m_i])) ++m_i;
		if (m_i == start) return false;
		v.type = Json::Number;
		v.num = _wtof(m_s.substr(start, m_i - start).c_str());
		return true;
	}
};

std::wstring Utf8ToWide(const std::string& s) {
	if (s.empty()) return std::wstring();
	int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), (int) s.size(), NULL, 0);
	std::wstring w(n, L'\0');
	MultiByteToWideChar(CP_UTF8, 0, s.data(), (int) s.size(), &w[0], n);
	return w;
}

std::wstring LoadStr(UINT id) {
	WCHAR buf[512] = L"";
	LoadStringW(g_hInst, id, buf, ARRAYSIZE(buf));
	return buf;
}

template <typename... Args>
std::wstring FormatStr(UINT id, Args... args) {
	WCHAR buf[1024] = L"";
	swprintf_s(buf, LoadStr(id).c_str(), args...);
	return buf;
}

// ---- 버전 비교 ----

// "1.2.3.4", "v1.2.3" 등을 숫자 목록으로. 비어 있는 자리는 0
std::vector<int> ParseVersion(const std::wstring& s) {
	std::vector<int> parts;
	size_t i = 0;
	if (i < s.size() && (s[i] == L'v' || s[i] == L'V')) ++i;
	int cur = 0;
	bool any = false;
	for (; i < s.size(); ++i) {
		if (s[i] >= L'0' && s[i] <= L'9') {
			cur = cur * 10 + (s[i] - L'0');
			any = true;
		} else if (s[i] == L'.') {
			parts.push_back(cur);
			cur = 0;
		} else {
			break; // "-beta" 같은 꼬리는 무시
		}
	}
	if (any || !parts.empty()) parts.push_back(cur);
	return parts;
}

// a > b 이면 양수
int CompareVersion(const std::wstring& a, const std::wstring& b) {
	std::vector<int> va = ParseVersion(a), vb = ParseVersion(b);
	size_t n = max(va.size(), vb.size());
	for (size_t i = 0; i < n; ++i) {
		int x = i < va.size() ? va[i] : 0;
		int y = i < vb.size() ? vb[i] : 0;
		if (x != y) return x > y ? 1 : -1;
	}
	return 0;
}

// ---- HTTP ----

// HTTPS GET. pBody에 담거나(API) hFile에 씀(다운로드). hNotify가 있으면 받은 비율을 WM_UPDATE_PROGRESS로 알림
DWORD HttpGet(const std::wstring& url, std::string* pBody, HANDLE hFile, ULONGLONG ullTotal, HWND hNotify) {
	WCHAR szHost[256], szPath[2048], szExtra[2048];
	URL_COMPONENTS uc = {sizeof(uc)};
	uc.lpszHostName = szHost; uc.dwHostNameLength = ARRAYSIZE(szHost);
	uc.lpszUrlPath = szPath; uc.dwUrlPathLength = ARRAYSIZE(szPath);
	uc.lpszExtraInfo = szExtra; uc.dwExtraInfoLength = ARRAYSIZE(szExtra);
	if (!WinHttpCrackUrl(url.c_str(), 0, 0, &uc)) return GetLastError();
	if (uc.nScheme != INTERNET_SCHEME_HTTPS) return ERROR_ACCESS_DENIED; // HTTPS만 허용
	std::wstring object = std::wstring(szPath) + szExtra;

	DWORD dwResult = ERROR_SUCCESS;
	HINTERNET hSession = WinHttpOpen(L"KakaoTalkAdGuard-Agent/1.0", WINHTTP_ACCESS_TYPE_DEFAULT_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
	HINTERNET hConnect = hSession ? WinHttpConnect(hSession, szHost, uc.nPort, 0) : NULL;
	HINTERNET hRequest = hConnect ? WinHttpOpenRequest(hConnect, L"GET", object.c_str(), NULL, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, WINHTTP_FLAG_SECURE) : NULL;
	if (!hRequest) {
		dwResult = GetLastError();
		goto done;
	}
	WinHttpAddRequestHeaders(hRequest, L"User-Agent: KakaoTalkAdGuard\r\n", (ULONG) -1L, WINHTTP_ADDREQ_FLAG_ADD);
	if (pBody) WinHttpAddRequestHeaders(hRequest, L"Accept: application/vnd.github+json\r\n", (ULONG) -1L, WINHTTP_ADDREQ_FLAG_ADD);

	// 릴리스 파일은 objects.githubusercontent.com 으로 리디렉션되며 WinHTTP가 자동으로 따라감
	if (!WinHttpSendRequest(hRequest, WINHTTP_NO_ADDITIONAL_HEADERS, 0, WINHTTP_NO_REQUEST_DATA, 0, 0, 0)
		|| !WinHttpReceiveResponse(hRequest, NULL)) {
		dwResult = GetLastError();
		goto done;
	}
	{
		DWORD dwStatus = 0, dwSize = sizeof(dwStatus);
		WinHttpQueryHeaders(hRequest, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, WINHTTP_HEADER_NAME_BY_INDEX, &dwStatus, &dwSize, WINHTTP_NO_HEADER_INDEX);
		if (dwStatus != 200) {
			dwResult = ERROR_BAD_NET_RESP;
			goto done;
		}

		std::vector<char> buf(64 * 1024);
		ULONGLONG ullReceived = 0;
		int lastPct = -1;
		for (;;) {
			DWORD dwRead = 0;
			if (!WinHttpReadData(hRequest, buf.data(), (DWORD) buf.size(), &dwRead)) {
				dwResult = GetLastError();
				break;
			}
			if (dwRead == 0) break;
			ullReceived += dwRead;
			if (pBody) {
				if (pBody->size() + dwRead > MAX_API_BODY) { dwResult = ERROR_BAD_NET_RESP; break; }
				pBody->append(buf.data(), dwRead);
			}
			if (hFile) {
				DWORD dwWritten = 0;
				if (!WriteFile(hFile, buf.data(), dwRead, &dwWritten, NULL) || dwWritten != dwRead) {
					dwResult = GetLastError();
					break;
				}
			}
			if (hNotify && ullTotal > 0) {
				int pct = (int) min(100, ullReceived * 100 / ullTotal);
				if (pct != lastPct) {
					lastPct = pct;
					PostMessage(hNotify, WM_UPDATE_PROGRESS, pct, 0);
				}
			}
		}
		if (dwResult == ERROR_SUCCESS && ullTotal > 0 && ullReceived != ullTotal) dwResult = ERROR_BAD_NET_RESP;
	}

done:
	if (hRequest) WinHttpCloseHandle(hRequest);
	if (hConnect) WinHttpCloseHandle(hConnect);
	if (hSession) WinHttpCloseHandle(hSession);
	return dwResult;
}

// ---- SHA-256 ----

BOOL Sha256File(const std::wstring& path, std::wstring& hex) {
	HANDLE hFile = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, FILE_FLAG_SEQUENTIAL_SCAN, NULL);
	if (hFile == INVALID_HANDLE_VALUE) return FALSE;
	BCRYPT_ALG_HANDLE hAlg = NULL;
	BCRYPT_HASH_HANDLE hHash = NULL;
	BOOL ok = FALSE;
	UCHAR digest[32];
	if (BCRYPT_SUCCESS(BCryptOpenAlgorithmProvider(&hAlg, BCRYPT_SHA256_ALGORITHM, NULL, 0))
		&& BCRYPT_SUCCESS(BCryptCreateHash(hAlg, &hHash, NULL, 0, NULL, 0, 0))) {
		std::vector<UCHAR> buf(64 * 1024);
		ok = TRUE;
		for (;;) {
			DWORD dwRead = 0;
			if (!ReadFile(hFile, buf.data(), (DWORD) buf.size(), &dwRead, NULL)) { ok = FALSE; break; }
			if (dwRead == 0) break;
			if (!BCRYPT_SUCCESS(BCryptHashData(hHash, buf.data(), dwRead, 0))) { ok = FALSE; break; }
		}
		ok = ok && BCRYPT_SUCCESS(BCryptFinishHash(hHash, digest, sizeof(digest), 0));
	}
	if (hHash) BCryptDestroyHash(hHash);
	if (hAlg) BCryptCloseAlgorithmProvider(hAlg, 0);
	CloseHandle(hFile);
	if (!ok) return FALSE;
	hex.clear();
	const WCHAR* digits = L"0123456789abcdef";
	for (UCHAR c : digest) {
		hex += digits[c >> 4];
		hex += digits[c & 15];
	}
	return TRUE;
}

// ---- 경로 ----

std::wstring ModulePath() {
	WCHAR szExe[MAX_PATH] = L"";
	GetModuleFileNameW(NULL, szExe, MAX_PATH);
	return szExe;
}

std::wstring DirOf(const std::wstring& path) {
	size_t pos = path.rfind(L'\\');
	return pos == std::wstring::npos ? std::wstring() : path.substr(0, pos);
}

std::wstring UpdateTempDir() {
	WCHAR szTemp[MAX_PATH] = L"";
	GetTempPathW(MAX_PATH, szTemp);
	return std::wstring(szTemp) + UPDATE_TEMP_DIR;
}

BOOL SameDir(std::wstring a, std::wstring b) {
	while (!a.empty() && a.back() == L'\\') a.pop_back();
	while (!b.empty() && b.back() == L'\\') b.pop_back();
	return !a.empty() && lstrcmpiW(a.c_str(), b.c_str()) == 0;
}

// 설치 파일(NSIS)이 기록한 설치 위치와 비교해 설치 버전인지 판단
InstallKind DetectInstallKind() {
	std::wstring dir = DirOf(ModulePath());
	const WCHAR* key = L"Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\KakaoTalkAdGuard";
	WCHAR szLoc[MAX_PATH * 2];
	DWORD size = sizeof(szLoc);
	// 설치 파일은 64비트 Windows에서 64비트 레지스트리 보기를 사용
	if (RegGetValueW(HKEY_LOCAL_MACHINE, key, L"InstallLocation", RRF_RT_REG_SZ | RRF_SUBKEY_WOW6464KEY, NULL, szLoc, &size) == ERROR_SUCCESS
		&& SameDir(szLoc, dir))
		return INSTALL_ALLUSERS;
	size = sizeof(szLoc);
	if (RegGetValueW(HKEY_CURRENT_USER, key, L"InstallLocation", RRF_RT_REG_SZ, NULL, szLoc, &size) == ERROR_SUCCESS
		&& SameDir(szLoc, dir))
		return INSTALL_CURRENTUSER;
	return INSTALL_PORTABLE;
}

BOOL LaunchProcess(const std::wstring& exe, const std::wstring& args) {
	std::wstring cmd = L"\"" + exe + L"\" " + args;
	STARTUPINFOW si = {sizeof(si)};
	PROCESS_INFORMATION pi = {};
	if (!CreateProcessW(exe.c_str(), &cmd[0], NULL, NULL, FALSE, 0, NULL, DirOf(exe).c_str(), &si, &pi)) return FALSE;
	CloseHandle(pi.hThread);
	CloseHandle(pi.hProcess);
	return TRUE;
}

VOID WaitForPid(DWORD pid, DWORD dwTimeout) {
	if (pid == 0 || pid == GetCurrentProcessId()) return;
	HANDLE hProcess = OpenProcess(SYNCHRONIZE, FALSE, pid);
	if (!hProcess) return; // 이미 끝남
	WaitForSingleObject(hProcess, dwTimeout);
	CloseHandle(hProcess);
}

// ---- 업데이트 내역 ----

// 마크다운 릴리스 노트를 메모장처럼 읽기 쉬운 글로 바꿈 (이미지, 링크 주소, 태그, 이스케이프 제거)
std::wstring MarkdownToText(const std::wstring& md) {
	std::wstring out;
	size_t pos = 0;
	bool lastBlank = true;
	while (pos <= md.size()) {
		size_t eol = md.find(L'\n', pos);
		if (eol == std::wstring::npos) eol = md.size();
		std::wstring line = md.substr(pos, eol - pos);
		pos = eol + 1;
		if (!line.empty() && line.back() == L'\r') line.pop_back();

		std::wstring t;
		for (size_t i = 0; i < line.size(); ++i) {
			wchar_t c = line[i];
			if (c == L'!' && i + 1 < line.size() && line[i + 1] == L'[') { // ![대체 글](주소) → 제거
				size_t close = line.find(L"](", i);
				size_t end = close == std::wstring::npos ? std::wstring::npos : line.find(L')', close);
				if (end != std::wstring::npos) { i = end; continue; }
			}
			if (c == L'[') { // [글](주소) → 글
				size_t close = line.find(L"](", i);
				size_t end = close == std::wstring::npos ? std::wstring::npos : line.find(L')', close);
				if (end != std::wstring::npos) { t += line.substr(i + 1, close - i - 1); i = end; continue; }
			}
			if (c == L'<') { // <sup> 같은 태그 제거
				size_t end = line.find(L'>', i);
				if (end != std::wstring::npos) { i = end; continue; }
			}
			if (c == L'\\' && i + 1 < line.size()) { t += line[++i]; continue; } // \- 같은 이스케이프
			if (c == L'\\') continue; // 줄 끝의 \ (강제 줄바꿈 표시)
			t += c;
		}

		// 들여쓰기와 목록 기호
		size_t indent = 0;
		while (indent < t.size() && t[indent] == L' ') ++indent;
		std::wstring body = t.substr(indent);
		while (!body.empty() && (body.back() == L' ' || body.back() == L'\t')) body.pop_back();
		if (body.compare(0, 2, L"* ") == 0 || body.compare(0, 2, L"- ") == 0) {
			body = std::wstring(indent / 2 * 3, L' ') + L"\x2022 " + body.substr(2);
		} else {
			size_t h = 0;
			while (h < body.size() && body[h] == L'#') ++h;
			if (h > 0 && h < body.size() && body[h] == L' ') body = body.substr(h + 1);
			else body = std::wstring(indent / 2 * 3, L' ') + body;
		}

		bool blank = body.find_first_not_of(L' ') == std::wstring::npos;
		if (blank) {
			if (!lastBlank) out += L"\r\n";
		} else {
			out += body + L"\r\n";
		}
		lastBlank = blank;
	}
	while (out.size() >= 2 && out.compare(out.size() - 2, 2, L"\r\n") == 0) out.resize(out.size() - 2);
	return out;
}

// ---- 업데이트 정보와 창 ----

struct UpdateInfo {
	std::wstring current;
	std::wstring latest;
	std::wstring pageUrl;
	std::wstring notes;
	InstallKind kind = INSTALL_PORTABLE;
	std::wstring assetName;
	std::wstring assetUrl;
	std::wstring assetSha256;
	ULONGLONG assetSize = 0;
	std::wstring downloadPath;
	HWND hDlg = NULL;
	BOOL bBusy = FALSE;
	BOOL bAutoStart = FALSE; // 창을 열자마자 받기 시작 (알림 창의 [자동 업데이트하기])
};

// 릴리스에서 이 설치 형태(kind)에 맞는 파일을 찾음. 파일과 SHA-256 값이 모두 있어야 TRUE
BOOL FindReleaseAsset(const Json& release, InstallKind kind, UpdateInfo& info) {
	const Json* assets = release.Get(L"assets");
	if (!assets || assets->type != Json::Array) return FALSE;
	for (auto& a : assets->arr) {
		std::wstring name = a.GetStr(L"name");
		bool match;
		if (kind == INSTALL_PORTABLE) {
			match = lstrcmpiW(name.c_str(), PORTABLE_ASSET) == 0;
		} else {
			const WCHAR suffix[] = L".Setup.exe";
			size_t n = ARRAYSIZE(suffix) - 1;
			match = name.size() > n && lstrcmpiW(name.c_str() + name.size() - n, suffix) == 0;
		}
		if (!match) continue;
		std::wstring url = a.GetStr(L"browser_download_url");
		std::wstring digest = a.GetStr(L"digest"); // "sha256:..." (GitHub가 올린 파일마다 계산해 둔 값)
		std::wstring sha256 = digest.compare(0, 7, L"sha256:") == 0 ? digest.substr(7) : L"";
		if (url.empty() || sha256.size() != 64) continue; // 아직 올리는 중이거나 확인할 수 없는 파일
		const Json* size = a.Get(L"size");
		info.assetName = name;
		info.assetUrl = url;
		info.assetSha256 = sha256;
		info.assetSize = (size && size->type == Json::Number) ? (ULONGLONG) size->num : 0;
		return TRUE;
	}
	return FALSE;
}

// 현재보다 새 릴리스 중 이 설치 형태에 맞는 파일이 올라온 가장 새 릴리스를 고르고,
// 현재 버전 다음부터 그 릴리스까지의 업데이트 내역을 만듦
// 파일이 아직 안 올라온 릴리스는 업데이트 준비가 안 된 것으로 보고 건너뜀. 고를 릴리스가 없으면 FALSE
BOOL BuildUpdateInfo(const Json& releases, UpdateInfo& info) {
	if (releases.type != Json::Array) return FALSE;
	std::vector<const Json*> newer;
	for (auto& r : releases.arr) {
		if (r.type != Json::Object || r.GetBool(L"draft") || r.GetBool(L"prerelease")) continue;
		std::wstring tag = r.GetStr(L"tag_name");
		if (ParseVersion(tag).empty() || CompareVersion(tag, info.current) <= 0) continue;
		newer.push_back(&r);
	}

	// 새 버전부터 차례로
	for (size_t i = 1; i < newer.size(); ++i) {
		for (size_t j = i; j > 0 && CompareVersion(newer[j]->GetStr(L"tag_name"), newer[j - 1]->GetStr(L"tag_name")) > 0; --j)
			std::swap(newer[j], newer[j - 1]);
	}

	info.kind = DetectInstallKind();
	size_t first = 0;
	while (first < newer.size() && !FindReleaseAsset(*newer[first], info.kind, info)) ++first;
	if (first == newer.size()) return FALSE;
	const Json* target = newer[first];

	for (size_t i = first; i < newer.size(); ++i) {
		const Json* r = newer[i];
		std::wstring date = r->GetStr(L"published_at").substr(0, 10);
		info.notes += L"\x25A0 " + r->GetStr(L"tag_name") + (date.empty() ? L"" : L"  (" + date + L")") + L"\r\n";
		std::wstring body = MarkdownToText(r->GetStr(L"body"));
		info.notes += (body.empty() ? LoadStr(IDS_UPDATE_NO_NOTES) : body) + L"\r\n\r\n";
	}

	info.latest = target->GetStr(L"tag_name");
	info.pageUrl = target->GetStr(L"html_url");
	if (info.pageUrl.compare(0, 19, L"https://github.com/") != 0) info.pageUrl = RELEASES_PAGE;
	return TRUE;
}

DWORD WINAPI DownloadThread(LPVOID lpParam) {
	UpdateInfo* info = (UpdateInfo*) lpParam;
	DeleteFileW(info->downloadPath.c_str());
	HANDLE hFile = CreateFileW(info->downloadPath.c_str(), GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
	if (hFile == INVALID_HANDLE_VALUE) {
		PostMessage(info->hDlg, WM_UPDATE_DONE, DOWNLOAD_FAILED, GetLastError());
		return 0;
	}
	DWORD dwResult = HttpGet(info->assetUrl, NULL, hFile, info->assetSize, info->hDlg);
	CloseHandle(hFile);
	if (dwResult != ERROR_SUCCESS) {
		DeleteFileW(info->downloadPath.c_str());
		PostMessage(info->hDlg, WM_UPDATE_DONE, DOWNLOAD_FAILED, dwResult);
		return 0;
	}
	PostMessage(info->hDlg, WM_UPDATE_PROGRESS, 101, 0); // 확인 중
	std::wstring hash;
	if (!Sha256File(info->downloadPath, hash) || lstrcmpiW(hash.c_str(), info->assetSha256.c_str()) != 0) {
		DeleteFileW(info->downloadPath.c_str());
		PostMessage(info->hDlg, WM_UPDATE_DONE, DOWNLOAD_BAD_HASH, 0);
		return 0;
	}
	PostMessage(info->hDlg, WM_UPDATE_DONE, DOWNLOAD_OK, 0);
	return 0;
}

// 받은 파일로 업데이트 시작. 성공하면 이 프로그램을 끝내야 함
DWORD StartInstall(UpdateInfo& info) {
	std::wstring exe = ModulePath();
	std::wstring pid = std::to_wstring(GetCurrentProcessId());

	if (info.kind == INSTALL_PORTABLE) {
		// 실행 중인 파일은 덮어쓸 수 없지만 이름은 바꿀 수 있음: 지금 파일 → .old, 받은 파일 → 원래 이름
		std::wstring oldPath = exe + L".old";
		DeleteFileW(oldPath.c_str());
		if (!MoveFileExW(exe.c_str(), oldPath.c_str(), MOVEFILE_REPLACE_EXISTING)) return GetLastError();
		if (!MoveFileExW(info.downloadPath.c_str(), exe.c_str(), MOVEFILE_REPLACE_EXISTING)) {
			DWORD err = GetLastError();
			MoveFileExW(oldPath.c_str(), exe.c_str(), 0);
			return err;
		}
		if (!LaunchProcess(exe, std::wstring(UPDATE_ARG_AFTER) + L" " + pid + L" 0")) { // 0: 업데이트 성공
			DWORD err = GetLastError();
			MoveFileExW(exe.c_str(), info.downloadPath.c_str(), MOVEFILE_REPLACE_EXISTING);
			MoveFileExW(oldPath.c_str(), exe.c_str(), 0);
			return err;
		}
		return ERROR_SUCCESS;
	}

	// 설치 버전: 설치 파일이 이 실행 파일을 지우고 다시 깔기 때문에, 임시 폴더에 복사한 자신이 설치를 맡음
	std::wstring updater = UpdateTempDir() + L"\\" + UPDATER_EXE;
	if (!CopyFileW(exe.c_str(), updater.c_str(), FALSE)) return GetLastError();
	std::wstring args = std::wstring(UPDATE_ARG_INSTALL) + L" " + pid + L" " + (info.kind == INSTALL_ALLUSERS ? L"1" : L"0")
		+ L" \"" + info.downloadPath + L"\" \"" + exe + L"\"";
	if (!LaunchProcess(updater, args)) return GetLastError();
	return ERROR_SUCCESS;
}

VOID SetStatus(HWND hDlg, const std::wstring& text) {
	SetDlgItemTextW(hDlg, IDC_UPDATE_STATUS, text.c_str());
}

VOID SetBusy(UpdateInfo& info, BOOL bBusy) {
	info.bBusy = bBusy;
	EnableWindow(GetDlgItem(info.hDlg, IDOK), !bBusy && !info.assetUrl.empty());
	EnableWindow(GetDlgItem(info.hDlg, IDCANCEL), !bBusy);
	ShowWindow(GetDlgItem(info.hDlg, IDC_UPDATE_PROGRESS), bBusy ? SW_SHOW : SW_HIDE);
}

INT_PTR CALLBACK UpdateDlgProc(HWND hDlg, UINT message, WPARAM wParam, LPARAM lParam) {
	UpdateInfo* info = (UpdateInfo*) GetWindowLongPtr(hDlg, DWLP_USER);
	switch (message) {
	case WM_INITDIALOG:
	{
		info = (UpdateInfo*) lParam;
		info->hDlg = hDlg;
		SetWindowLongPtr(hDlg, DWLP_USER, (LONG_PTR) info);
		HICON hIcon = LoadIcon(g_hInst, MAKEINTRESOURCE(IDI_LOGO));
		SendMessage(hDlg, WM_SETICON, ICON_BIG, (LPARAM) hIcon);
		SendMessage(hDlg, WM_SETICON, ICON_SMALL, (LPARAM) hIcon);

		SetDlgItemTextW(hDlg, IDC_UPDATE_HEADER, FormatStr(IDS_UPDATE_HEADER, info->current.c_str(), info->latest.c_str()).c_str());
		SetDlgItemTextW(hDlg, IDC_UPDATE_NOTES, info->notes.c_str());
		SendDlgItemMessage(hDlg, IDC_UPDATE_PROGRESS, PBM_SETRANGE32, 0, 100);
		// 이 버전에 맞는 파일이나 SHA-256 값이 없으면 자동 설치는 막고 다운로드 페이지만 안내
		if (info->assetUrl.empty() || info->assetSha256.size() != 64) {
			info->assetUrl.clear();
			SetStatus(hDlg, LoadStr(IDS_UPDATE_NO_FILE));
		}
		SetBusy(*info, FALSE);
		SetWindowPos(hDlg, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE);
		SetForegroundWindow(hDlg);
		SetFocus(GetDlgItem(hDlg, info->assetUrl.empty() ? IDC_UPDATE_OPENPAGE : IDOK));
		if (info->bAutoStart && !info->assetUrl.empty()) PostMessage(hDlg, WM_COMMAND, IDOK, 0); // 바로 받기 시작
		return FALSE; // 포커스를 직접 정함
	}
	case WM_UPDATE_PROGRESS:
		if (wParam > 100) {
			SetStatus(hDlg, LoadStr(IDS_UPDATE_VERIFYING));
		} else {
			SendDlgItemMessage(hDlg, IDC_UPDATE_PROGRESS, PBM_SETPOS, wParam, 0);
			SetStatus(hDlg, FormatStr(IDS_UPDATE_DOWNLOADING, (int) wParam));
		}
		return TRUE;
	case WM_UPDATE_DONE:
		if (wParam == DOWNLOAD_OK) {
#ifdef _DEBUG
			// 디버그 빌드는 받기와 확인까지만 시험하고 실행 파일을 바꾸지 않음
			DeleteFileW(info->downloadPath.c_str());
			SetStatus(hDlg, LoadStr(IDS_UPDATE_DEBUG_SKIP));
			SetBusy(*info, FALSE);
			return TRUE;
#else
			DWORD err = StartInstall(*info);
			if (err == ERROR_SUCCESS) {
				SetStatus(hDlg, LoadStr(IDS_UPDATE_INSTALLING));
				PostMessage(g_hWnd, WM_CLOSE, 0, 0); // 정상 종료 (트레이 아이콘 정리)
				EndDialog(hDlg, IDOK);
				return TRUE;
			}
			DeleteFileW(info->downloadPath.c_str());
			SetStatus(hDlg, FormatStr(IDS_UPDATE_FAIL_INSTALL, err));
#endif
		} else if (wParam == DOWNLOAD_BAD_HASH) {
			SetStatus(hDlg, LoadStr(IDS_UPDATE_FAIL_HASH));
		} else {
			SetStatus(hDlg, FormatStr(IDS_UPDATE_FAIL_DOWNLOAD, (DWORD) lParam));
		}
		SetBusy(*info, FALSE);
		return TRUE;
	case WM_COMMAND:
		switch (LOWORD(wParam)) {
		case IDOK:
		{
			if (info->bBusy || info->assetUrl.empty()) return TRUE;
			if (info->kind == INSTALL_PORTABLE) {
				// 실행 파일 옆에 받아야 이름 바꾸기로 교체할 수 있음 (쓰기 권한도 여기서 확인됨)
				info->downloadPath = ModulePath() + L".new";
			} else {
				CreateDirectoryW(UpdateTempDir().c_str(), NULL);
				info->downloadPath = UpdateTempDir() + L"\\" + info->assetName;
			}
			SendDlgItemMessage(hDlg, IDC_UPDATE_PROGRESS, PBM_SETPOS, 0, 0);
			SetStatus(hDlg, FormatStr(IDS_UPDATE_DOWNLOADING, 0));
			SetBusy(*info, TRUE);
			HANDLE hThread = CreateThread(NULL, 0, DownloadThread, info, 0, NULL);
			if (hThread) {
				CloseHandle(hThread);
			} else {
				SetStatus(hDlg, FormatStr(IDS_UPDATE_FAIL_DOWNLOAD, GetLastError()));
				SetBusy(*info, FALSE);
			}
			return TRUE;
		}
		case IDC_UPDATE_OPENPAGE:
			ShellExecuteW(NULL, L"open", info->pageUrl.c_str(), NULL, NULL, SW_SHOWNORMAL);
			if (!info->bBusy) EndDialog(hDlg, IDC_UPDATE_OPENPAGE);
			return TRUE;
		case IDCANCEL:
			if (!info->bBusy) EndDialog(hDlg, IDCANCEL); // 받는 중에는 닫지 않음
			return TRUE;
		}
		break;
	}
	return FALSE;
}

// 새 버전 알림 창: 화면 오른쪽 아래(작업 표시줄 위)에 띄움
// bButtons가 FALSE면(자동 업데이트를 켜서 업데이트 창이 따로 뜨는 경우) 버튼 없이 알림만 보여 줌
struct NoticeParam {
	UpdateInfo* info;
	BOOL bButtons;
};
UINT const NOTICE_TIMER_CLOSE = 1;

INT_PTR CALLBACK NoticeDlgProc(HWND hDlg, UINT message, WPARAM wParam, LPARAM lParam) {
	switch (message) {
	case WM_INITDIALOG:
	{
		NoticeParam* param = (NoticeParam*) lParam;
		HICON hIcon = LoadIcon(g_hInst, MAKEINTRESOURCE(IDI_LOGO));
		SendMessage(hDlg, WM_SETICON, ICON_SMALL, (LPARAM) hIcon);
		SetDlgItemTextW(hDlg, IDC_NOTICE_TEXT, FormatStr(IDS_UPDATE_NOTICE, param->info->current.c_str(), param->info->latest.c_str()).c_str());

		RECT rc;
		GetWindowRect(hDlg, &rc);
		int width = rc.right - rc.left, height = rc.bottom - rc.top;
		if (!param->bButtons) {
			// 버튼 줄을 숨기고 그만큼 창 높이를 줄임
			const int buttons[] = {IDC_NOTICE_UPDATE, IDC_NOTICE_PAGE, IDCANCEL};
			for (int id : buttons) ShowWindow(GetDlgItem(hDlg, id), SW_HIDE);
			RECT text, client, margin = {0, 0, 0, 7};
			GetWindowRect(GetDlgItem(hDlg, IDC_NOTICE_TEXT), &text);
			MapWindowPoints(NULL, hDlg, (LPPOINT) &text, 2);
			GetClientRect(hDlg, &client);
			MapDialogRect(hDlg, &margin);
			height -= client.bottom - (text.bottom + margin.bottom);
		}
		if (g_iNoticeOpacity < NOTICEOPACITY_MAX) {
			SetWindowLongPtr(hDlg, GWL_EXSTYLE, GetWindowLongPtr(hDlg, GWL_EXSTYLE) | WS_EX_LAYERED);
			SetLayeredWindowAttributes(hDlg, 0, (BYTE) (g_iNoticeOpacity * 255 / 100), LWA_ALPHA);
		}
		RECT work;
		SystemParametersInfoW(SPI_GETWORKAREA, 0, &work, 0);
		int gap = GetSystemMetrics(SM_CXSIZEFRAME) * 2;
		// 버튼이 없으면 업데이트 창이 포커스를 갖도록 활성화하지 않음
		SetWindowPos(hDlg, HWND_TOPMOST, work.right - width - gap, work.bottom - height - gap, width, height,
			param->bButtons ? 0 : SWP_NOACTIVATE);
		if (param->bButtons) SetForegroundWindow(hDlg);
		if (g_bNoticeAutoClose) SetTimer(hDlg, NOTICE_TIMER_CLOSE, g_iNoticeCloseSec * 1000, NULL);
		return param->bButtons; // 버튼이 없으면 포커스를 주지 않음
	}
	case WM_TIMER:
		if (wParam == NOTICE_TIMER_CLOSE) {
			KillTimer(hDlg, NOTICE_TIMER_CLOSE);
			EndDialog(hDlg, IDCANCEL);
			return TRUE;
		}
		break;
	case WM_COMMAND:
		switch (LOWORD(wParam)) {
		case IDC_NOTICE_UPDATE:
		case IDC_NOTICE_PAGE:
		case IDCANCEL:
			EndDialog(hDlg, LOWORD(wParam));
			return TRUE;
		}
		break;
	}
	return FALSE;
}

// 새 버전 정보 가져오기. ERROR_SUCCESS면 새 버전 있음, ERROR_NO_MORE_ITEMS면 새 버전 없음, 그 밖은 오류
// szCurrent가 NULL이면 실행 파일의 버전을 현재 버전으로 씀
DWORD FetchUpdateInfo(UpdateInfo& info, LPCWSTR szCurrent) {
	WCHAR szVersion[32];
	if (!szCurrent) {
		if (!GetAppVersion(szVersion, ARRAYSIZE(szVersion))) return ERROR_RESOURCE_NOT_FOUND;
		szCurrent = szVersion;
	}
	info.current = szCurrent;
	if (ParseVersion(info.current).empty()) return ERROR_INVALID_DATA;

	std::string body;
	DWORD err = HttpGet(RELEASES_API, &body, NULL, 0, NULL);
	if (err != ERROR_SUCCESS) return err;
	Json releases;
	JsonParser parser(Utf8ToWide(body));
	if (!parser.Parse(releases)) return ERROR_INVALID_DATA;
	return BuildUpdateInfo(releases, info) ? ERROR_SUCCESS : ERROR_NO_MORE_ITEMS;
}

// 알림 창(bNotice) 또는 업데이트 내역 창을 띄움. 다른 업데이트 창이 떠 있으면 아무것도 안 함
VOID ShowUpdateUI(UpdateInfo& info, BOOL bNotice) {
	if (InterlockedCompareExchange(&s_lUpdateInProgress, 1, 0) != 0) return;
	INITCOMMONCONTROLSEX icc = {sizeof(icc), ICC_STANDARD_CLASSES | ICC_PROGRESS_CLASS};
	InitCommonControlsEx(&icc);
	BOOL bDialog = !bNotice;
	if (bNotice) {
		NoticeParam param = {&info, TRUE};
		INT_PTR choice = DialogBoxParamW(g_hInst, MAKEINTRESOURCE(IDD_UPDATE_NOTICE), NULL, NoticeDlgProc, (LPARAM) &param);
		if (choice == IDC_NOTICE_UPDATE) {
			bDialog = TRUE;
			info.bAutoStart = TRUE;
		} else if (choice == IDC_NOTICE_PAGE) {
			ShellExecuteW(NULL, L"open", info.pageUrl.c_str(), NULL, NULL, SW_SHOWNORMAL);
		}
	}
	if (bDialog) {
		// 작업 스레드에서 띄우는 창이라 주 창을 소유자로 두지 않음 (맨 위에 표시)
		DialogBoxParamW(g_hInst, MAKEINTRESOURCE(IDD_UPDATE), NULL, UpdateDlgProc, (LPARAM) &info);
	}
	InterlockedExchange(&s_lUpdateInProgress, 0);
}

// 버튼 없는 알림 창을 따로 띄움 (업데이트 창과 함께 보이도록 별도 스레드)
DWORD WINAPI InfoNoticeThread(LPVOID lpParam) {
	UpdateInfo* info = (UpdateInfo*) lpParam;
	NoticeParam param = {info, FALSE};
	DialogBoxParamW(g_hInst, MAKEINTRESOURCE(IDD_UPDATE_NOTICE), NULL, NoticeDlgProc, (LPARAM) &param);
	delete info;
	return 0;
}

VOID ShowInfoNotice(const UpdateInfo& info) {
	UpdateInfo* copy = new UpdateInfo(info);
	HANDLE hThread = CreateThread(NULL, 0, InfoNoticeThread, copy, 0, NULL);
	if (hThread) {
		CloseHandle(hThread);
	} else {
		delete copy;
	}
}

// 새 버전이 있을 때: 알림 창(bNotice)과 자동 업데이트(bAutoUpdate) 설정에 따라 창을 띄움
// - 자동 업데이트를 켰으면 업데이트 창 (알림 창도 켰으면 버튼 없는 알림 창도 함께)
// - 알림 창만 켰으면 [자동 업데이트하기] [업데이트 페이지 방문] 버튼이 있는 알림 창
VOID PresentUpdate(UpdateInfo& info, BOOL bNotice, BOOL bAutoUpdate) {
	if (bAutoUpdate) {
		if (bNotice) ShowInfoNotice(info);
		ShowUpdateUI(info, FALSE);
	} else if (bNotice) {
		ShowUpdateUI(info, TRUE);
	}
}

VOID ShowMessage(const std::wstring& text, UINT uIcon) {
	MessageBoxW(NULL, text.c_str(), LoadStr(IDS_APP_NAME).c_str(), MB_OK | uIcon | MB_SETFOREGROUND | MB_TOPMOST);
}

// 사용자가 직접 확인한 결과 알림 ([업데이트 확인] 버튼, 디버그 시험)
// bNoticeTest: 시작 시 확인과 같은 방식(지금 자동 업데이트 설정에 따른 알림 창)으로 보여 줌
VOID ReportCheckResult(DWORD err, UpdateInfo& info, BOOL bNoticeTest) {
	if (err == ERROR_SUCCESS) {
		if (bNoticeTest) {
			PresentUpdate(info, TRUE, g_bOpenUpdatePage);
		} else {
			ShowUpdateUI(info, FALSE);
		}
	} else if (err == ERROR_NO_MORE_ITEMS) {
		ShowMessage(FormatStr(IDS_UPDATE_LATEST, info.current.c_str()), MB_ICONINFORMATION);
	} else {
		ShowMessage(FormatStr(IDS_UPDATE_CHECK_FAILED, err), MB_ICONWARNING);
	}
}

DWORD WINAPI ManualCheckThread(LPVOID lpParam) {
	HWND hNotify = (HWND) lpParam;
	UpdateInfo info;
	DWORD err = FetchUpdateInfo(info, NULL);
	if (hNotify) PostMessage(hNotify, WM_UPDATE_CHECK_DONE, 0, 0); // 확인은 끝났으니 버튼을 다시 쓸 수 있게
	ReportCheckResult(err, info, FALSE);
	return 0;
}

#ifdef _DEBUG
DWORD WINAPI TestUpdateThread(LPVOID lpParam) {
	UpdateInfo info;
	DWORD err = FetchUpdateInfo(info, L"0.0.0.0"); // 모든 릴리스를 새 버전으로 봄
	ReportCheckResult(err, info, lpParam != NULL);
	return 0;
}
#endif

// ---- 설정 백업 (설치 파일이 기존 설치를 지울 때 HKCU 설정과 자동 실행 항목도 지움) ----

struct RegValue {
	std::wstring name;
	DWORD type = 0;
	std::vector<BYTE> data;
};

std::vector<RegValue> BackupRegValues(HKEY hRoot, LPCWSTR szSubKey, LPCWSTR szOnly) {
	std::vector<RegValue> values;
	HKEY hKey;
	if (RegOpenKeyExW(hRoot, szSubKey, 0, KEY_READ, &hKey) != ERROR_SUCCESS) return values;
	DWORD cchMaxName = 0, cbMaxData = 0;
	RegQueryInfoKeyW(hKey, NULL, NULL, NULL, NULL, NULL, NULL, NULL, &cchMaxName, &cbMaxData, NULL, NULL);
	std::vector<WCHAR> name(cchMaxName + 1);
	std::vector<BYTE> data(cbMaxData + 1);
	for (DWORD i = 0;; ++i) {
		DWORD cchName = (DWORD) name.size(), cbData = (DWORD) data.size(), type = 0;
		if (RegEnumValueW(hKey, i, name.data(), &cchName, NULL, &type, data.data(), &cbData) != ERROR_SUCCESS) break;
		if (szOnly && lstrcmpiW(name.data(), szOnly) != 0) continue;
		RegValue v;
		v.name.assign(name.data(), cchName);
		v.type = type;
		v.data.assign(data.begin(), data.begin() + cbData);
		values.push_back(std::move(v));
	}
	RegCloseKey(hKey);
	return values;
}

VOID RestoreRegValues(HKEY hRoot, LPCWSTR szSubKey, const std::vector<RegValue>& values) {
	if (values.empty()) return;
	HKEY hKey;
	if (RegCreateKeyExW(hRoot, szSubKey, 0, NULL, REG_OPTION_NON_VOLATILE, KEY_WRITE, NULL, &hKey, NULL) != ERROR_SUCCESS) return;
	for (auto& v : values) {
		RegSetValueExW(hKey, v.name.c_str(), 0, v.type, v.data.data(), (DWORD) v.data.size());
	}
	RegCloseKey(hKey);
}

} // namespace

BOOL IsUpdateInProgress() {
	return InterlockedCompareExchange(&s_lUpdateInProgress, 0, 0) != 0;
}

BOOL CheckForUpdate(HWND hWnd) {
	UpdateInfo info;
	if (FetchUpdateInfo(info, NULL) != ERROR_SUCCESS) return FALSE;

	PresentUpdate(info, g_bShowUpdateBalloon, g_bOpenUpdatePage);
	return TRUE;
}

VOID CheckForUpdateManually(HWND hNotify) {
	HANDLE hThread = CreateThread(NULL, 0, ManualCheckThread, hNotify, 0, NULL);
	if (hThread) {
		CloseHandle(hThread);
	} else if (hNotify) {
		PostMessage(hNotify, WM_UPDATE_CHECK_DONE, 0, 0);
	}
}

#ifdef _DEBUG
VOID TestUpdateUI(BOOL bNotice) {
	HANDLE hThread = CreateThread(NULL, 0, TestUpdateThread, bNotice ? (LPVOID) 1 : NULL, 0, NULL);
	if (hThread) CloseHandle(hThread);
}
#endif

BOOL HandleUpdateCommand(int argc, LPWSTR* argv, DWORD* pExitCode) {
	// --install-update <이전 PID> <모든 사용자용 1/0> "<설치 파일>" "<다시 실행할 파일>"
	if (argc < 6 || lstrcmpiW(argv[1], UPDATE_ARG_INSTALL) != 0) return FALSE;
	DWORD pid = wcstoul(argv[2], NULL, 10);
	BOOL bAllUsers = lstrcmpW(argv[3], L"1") == 0;
	std::wstring setup = argv[4], relaunch = argv[5];

	WaitForPid(pid, 30000); // 이전 프로그램이 끝나야 설치 파일이 실행 파일을 바꿀 수 있음

	// 설치 파일이 기존 설치를 지우면서 HKCU 설정과 자동 실행 항목도 지우므로 미리 보관
	std::vector<RegValue> config = BackupRegValues(HKEY_CURRENT_USER, REG_CFG, NULL);
	std::vector<RegValue> run = BackupRegValues(HKEY_CURRENT_USER, REG_RUN, L"KakaoTalkAdGuard");

	std::wstring setupDir = DirOf(setup);
	SHELLEXECUTEINFOW sei = {sizeof(sei)};
	sei.fMask = SEE_MASK_NOCLOSEPROCESS | SEE_MASK_NOASYNC;
	sei.lpVerb = bAllUsers ? L"runas" : NULL; // 모든 사용자용 설치는 관리자 권한 필요
	sei.lpFile = setup.c_str();
	sei.lpParameters = L"/S";
	sei.lpDirectory = setupDir.c_str();
	sei.nShow = SW_SHOWNORMAL;
	*pExitCode = ERROR_SUCCESS;
	if (ShellExecuteExW(&sei)) {
		if (sei.hProcess) {
			WaitForSingleObject(sei.hProcess, 15 * 60 * 1000);
			DWORD dwSetupExit = 0;
			if (GetExitCodeProcess(sei.hProcess, &dwSetupExit)) *pExitCode = dwSetupExit;
			CloseHandle(sei.hProcess);
		}
	} else {
		*pExitCode = GetLastError(); // UAC 취소 등. 이전 버전이 그대로 남아 있음
	}

	RestoreRegValues(HKEY_CURRENT_USER, REG_CFG, config);
	RestoreRegValues(HKEY_CURRENT_USER, REG_RUN, run);

	// 새 버전(설치에 실패했으면 이전 버전)이 결과를 알리고 실행할지 물어봄
	if (GetFileAttributesW(relaunch.c_str()) != INVALID_FILE_ATTRIBUTES) {
		LaunchProcess(relaunch, std::wstring(UPDATE_ARG_AFTER) + L" " + std::to_wstring(GetCurrentProcessId())
			+ L" " + std::to_wstring(*pExitCode));
	}
	return TRUE;
}

// 업데이트 결과 알림. 계속 실행하면 TRUE
BOOL NotifyUpdateResult(DWORD dwResult) {
	std::wstring title = LoadStr(IDS_APP_NAME);
	UINT const uFlags = MB_SETFOREGROUND | MB_TOPMOST;
	if (dwResult == ERROR_SUCCESS) {
		WCHAR szVersion[32] = L"";
		GetAppVersion(szVersion, ARRAYSIZE(szVersion));
		return MessageBoxW(NULL, FormatStr(IDS_UPDATE_DONE, szVersion).c_str(), title.c_str(), MB_YESNO | MB_ICONINFORMATION | uFlags) == IDYES;
	}
	if (dwResult != ERROR_CANCELLED) { // UAC 창에서 취소했으면 알리지 않고 이전 버전 실행
		MessageBoxW(NULL, FormatStr(IDS_UPDATE_FAIL_AFTER, dwResult).c_str(), title.c_str(), MB_OK | MB_ICONWARNING | uFlags);
	}
	return TRUE;
}

BOOL CleanupAfterUpdate(int argc, LPWSTR* argv) {
	BOOL bRun = TRUE;
	for (int i = 1; i + 1 < argc; ++i) {
		if (lstrcmpiW(argv[i], UPDATE_ARG_AFTER) == 0) {
			WaitForPid(wcstoul(argv[i + 1], NULL, 10), 30000);
			DWORD dwResult = (i + 2 < argc) ? wcstoul(argv[i + 2], NULL, 10) : ERROR_SUCCESS;
			bRun = NotifyUpdateResult(dwResult);
			break;
		}
	}
	// 지난 업데이트에서 남은 파일. 아직 사용 중이면 지워지지 않고 다음에 다시 시도
	std::wstring exe = ModulePath();
	DeleteFileW((exe + L".old").c_str());
	DeleteFileW((exe + L".new").c_str());
	std::wstring dir = UpdateTempDir();
	WIN32_FIND_DATAW fd;
	HANDLE hFind = FindFirstFileW((dir + L"\\*.exe").c_str(), &fd);
	if (hFind != INVALID_HANDLE_VALUE) {
		do {
			DeleteFileW((dir + L"\\" + fd.cFileName).c_str());
		} while (FindNextFileW(hFind, &fd));
		FindClose(hFind);
	}
	RemoveDirectoryW(dir.c_str());
	return bRun;
}
