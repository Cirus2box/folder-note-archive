// FolderNotePreview - prototype preview handler
// Verifies two things:
//   1. Does Explorer call a preview handler registered for folders (Directory/Folder)?
//   2. Can an image preview be split: image on top, note text below?
// Per-user registration only (HKCU), no admin needed.
#define WIN32_LEAN_AND_MEAN
#define _WIN32_WINNT 0x0A00
#include <windows.h>
#include <shobjidl.h>
#include <shlobj.h>
#include <shlwapi.h>
#include <shellapi.h>
#include <gdiplus.h>
#include <string>
#include <vector>

#pragma comment(lib, "shlwapi.lib")

using namespace Gdiplus;

// {7C9E4B2A-3F1D-4A8E-B6C5-2D9F0A1E5B73}
static const CLSID CLSID_FolderNotePreview =
    {0x7c9e4b2a, 0x3f1d, 0x4a8e, {0xb6, 0xc5, 0x2d, 0x9f, 0x0a, 0x1e, 0x5b, 0x73}};
static const wchar_t* CLSID_STR = L"{7C9E4B2A-3F1D-4A8E-B6C5-2D9F0A1E5B73}";
// IID_IPreviewHandler, also the ShellEx subkey name for preview handlers
static const wchar_t* PREVIEW_SHELLEX = L"{8895B1C6-B41F-4C1C-A562-0D564250836F}";
// Preview Handler Surrogate Host (prevhost.exe) AppID
static const wchar_t* PREVHOST_APPID = L"{6D2B5079-2F0B-48DD-AB7F-97CEC514D30B}";

static HINSTANCE g_hInst = nullptr;
static LONG g_cRefDll = 0;
static ULONG_PTR g_gdiplusToken = 0;

static std::wstring GetDllPath() {
    wchar_t buf[MAX_PATH] = {};
    GetModuleFileNameW(g_hInst, buf, MAX_PATH);
    return buf;
}

static std::wstring BaseName(const std::wstring& path) {
    size_t pos = path.find_last_of(L"\\/");
    return pos == std::wstring::npos ? path : path.substr(pos + 1);
}

static bool HasImageExt(const std::wstring& path) {
    std::wstring ext;
    size_t pos = path.find_last_of(L'.');
    if (pos != std::wstring::npos) ext = path.substr(pos);
    for (auto& c : ext) c = towlower(c);
    return ext == L".jpg" || ext == L".jpeg" || ext == L".png" ||
           ext == L".bmp" || ext == L".gif" || ext == L".webp";
}

// ---- note storage: %LOCALAPPDATA%\FolderNotePrototype\notes\<hash>.txt (UTF-8) ----
static std::wstring NoteFilePath(const std::wstring& targetPath) {
    std::wstring lower = targetPath;
    for (auto& c : lower) c = towlower(c);
    unsigned long long h = 1469598103934665603ULL;
    for (wchar_t c : lower) {
        h ^= (unsigned long long)(c & 0xff);
        h *= 1099511628211ULL;
        h ^= (unsigned long long)((c >> 8) & 0xff);
        h *= 1099511628211ULL;
    }
    // Preview handlers run in prevhost.exe at low integrity: they cannot
    // write to %LOCALAPPDATA%, only to LocalLow. Store notes there.
    static const GUID FOLDERID_LocalAppDataLow_ =
        {0xA520A1A4, 0x1780, 0x4FF6, {0xBD, 0x18, 0x16, 0x73, 0x43, 0xC5, 0xAF, 0x16}};
    PWSTR lowPath = nullptr;
    std::wstring base;
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_LocalAppDataLow_, 0, nullptr, &lowPath)) && lowPath) {
        base = lowPath;
        CoTaskMemFree(lowPath);
    } else {
        wchar_t localAppData[MAX_PATH] = {};
        GetEnvironmentVariableW(L"LOCALAPPDATA", localAppData, MAX_PATH);
        base = std::wstring(localAppData) + L"\\Low";
    }
    std::wstring dir = base + L"\\FolderNotePrototype\\notes";
    SHCreateDirectoryExW(nullptr, dir.c_str(), nullptr);
    wchar_t name[32];
    swprintf(name, 32, L"\\%016llx.txt", h);
    return dir + name;
}


static void LogLine(const std::wstring& msg) {
    std::wstring note = NoteFilePath(L"log");
    std::wstring dir = note.substr(0, note.find_last_of(L'\\'));
    std::wstring file = dir + L"\\..\\log.txt";
    int len = WideCharToMultiByte(CP_UTF8, 0, msg.data(), (int)msg.size(), nullptr, 0, nullptr, nullptr);
    std::string utf8(len, '\0');
    WideCharToMultiByte(CP_UTF8, 0, msg.data(), (int)msg.size(), utf8.data(), len, nullptr, nullptr);
    utf8 += "\r\n";
    HANDLE f = CreateFileW(file.c_str(), FILE_APPEND_DATA, FILE_SHARE_READ, nullptr, OPEN_ALWAYS, 0, nullptr);
    if (f == INVALID_HANDLE_VALUE) return;
    DWORD w = 0; WriteFile(f, utf8.data(), (DWORD)utf8.size(), &w, nullptr);
    CloseHandle(f);
}

static std::wstring LoadNote(const std::wstring& targetPath) {
    HANDLE f = CreateFileW(NoteFilePath(targetPath).c_str(), GENERIC_READ,
                           FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
    if (f == INVALID_HANDLE_VALUE) return L"";
    DWORD size = GetFileSize(f, nullptr);
    std::string utf8(size, '\0');
    DWORD read = 0;
    ReadFile(f, utf8.data(), size, &read, nullptr);
    CloseHandle(f);
    utf8.resize(read);
    if (utf8.empty()) return L"";
    int len = MultiByteToWideChar(CP_UTF8, 0, utf8.data(), (int)utf8.size(), nullptr, 0);
    std::wstring out(len, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, utf8.data(), (int)utf8.size(), out.data(), len);
    return out;
}

static bool SaveNote(const std::wstring& targetPath, const std::wstring& text) {
    std::wstring file = NoteFilePath(targetPath);
    if (text.empty()) { DeleteFileW(file.c_str()); return true; }
    int len = WideCharToMultiByte(CP_UTF8, 0, text.data(), (int)text.size(),
                                  nullptr, 0, nullptr, nullptr);
    std::string utf8(len, '\0');
    WideCharToMultiByte(CP_UTF8, 0, text.data(), (int)text.size(),
                        utf8.data(), len, nullptr, nullptr);
    HANDLE f = CreateFileW(file.c_str(), GENERIC_WRITE, 0, nullptr,
                           CREATE_ALWAYS, 0, nullptr);
    if (f == INVALID_HANDLE_VALUE) return false;
    DWORD written = 0;
    BOOL ok = WriteFile(f, utf8.data(), (DWORD)utf8.size(), &written, nullptr);
    CloseHandle(f);
    return ok && written == utf8.size();
}

static std::wstring UrlEncode(const std::wstring& s) {
    int len = WideCharToMultiByte(CP_UTF8, 0, s.data(), (int)s.size(),
                                  nullptr, 0, nullptr, nullptr);
    std::string utf8(len, '\0');
    WideCharToMultiByte(CP_UTF8, 0, s.data(), (int)s.size(), utf8.data(), len,
                        nullptr, nullptr);
    std::wstring out;
    for (unsigned char c : utf8) {
        if ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ||
            (c >= '0' && c <= '9') || c == '-' || c == '_' || c == '.' || c == '~') {
            out += (wchar_t)c;
        } else {
            wchar_t buf[8];
            swprintf(buf, 8, L"%%%02X", c);
            out += buf;
        }
    }
    return out;
}

// ---------------------------------------------------------------------------
class FolderNotePreview : public IPreviewHandler,
                          public IInitializeWithFile,
                          public IInitializeWithItem,
                          public IOleWindow,
                          public IObjectWithSite {
public:
    FolderNotePreview() : m_cRef(1) { InterlockedIncrement(&g_cRefDll); }
    ~FolderNotePreview() {
        if (m_image) delete m_image;
        InterlockedDecrement(&g_cRefDll);
    }

    // IUnknown
    IFACEMETHODIMP QueryInterface(REFIID riid, void** ppv) override {
        if (!ppv) return E_POINTER;
        *ppv = nullptr;
        if (riid == IID_IUnknown || riid == IID_IPreviewHandler)
            *ppv = static_cast<IPreviewHandler*>(this);
        else if (riid == IID_IInitializeWithFile)
            *ppv = static_cast<IInitializeWithFile*>(this);
        else if (riid == IID_IInitializeWithItem)
            *ppv = static_cast<IInitializeWithItem*>(this);
        else if (riid == IID_IOleWindow)
            *ppv = static_cast<IOleWindow*>(this);
        else if (riid == IID_IObjectWithSite)
            *ppv = static_cast<IObjectWithSite*>(this);
        else
            return E_NOINTERFACE;
        AddRef();
        return S_OK;
    }
    IFACEMETHODIMP_(ULONG) AddRef() override { return InterlockedIncrement(&m_cRef); }
    IFACEMETHODIMP_(ULONG) Release() override {
        LONG c = InterlockedDecrement(&m_cRef);
        if (c == 0) delete this;
        return c;
    }

    // IInitializeWithFile
    IFACEMETHODIMP Initialize(LPCWSTR pszFilePath, DWORD) override {
        if (!pszFilePath) return E_INVALIDARG;
        m_path = pszFilePath;
        return S_OK;
    }
    // IInitializeWithItem
    IFACEMETHODIMP Initialize(IShellItem* psi, DWORD) override {
        if (!psi) return E_INVALIDARG;
        PWSTR p = nullptr;
        HRESULT hr = psi->GetDisplayName(SIGDN_FILESYSPATH, &p);
        if (SUCCEEDED(hr) && p) {
            m_path = p;
            CoTaskMemFree(p);
        }
        return hr;
    }

    // IPreviewHandler
    IFACEMETHODIMP SetWindow(HWND hwnd, const RECT* prc) override {
        m_hwndParent = hwnd;
        if (prc) m_rect = *prc;
        if (m_hwnd) {
            SetParent(m_hwnd, hwnd);
            Layout();
        }
        return S_OK;
    }
    IFACEMETHODIMP SetRect(const RECT* prc) override {
        if (prc) m_rect = *prc;
        Layout();
        return S_OK;
    }
    IFACEMETHODIMP DoPreview() override {
        if (!m_hwndParent) return E_FAIL;
        EnsureWindowClass();
        DWORD attrs = GetFileAttributesW(m_path.c_str());
        m_isDir = (attrs != INVALID_FILE_ATTRIBUTES) &&
                  (attrs & FILE_ATTRIBUTE_DIRECTORY);
        m_isImage = !m_isDir && HasImageExt(m_path);
        if (m_isImage) {
            if (!g_gdiplusToken) {
                GdiplusStartupInput in;
                GdiplusStartup(&g_gdiplusToken, &in, nullptr);
            }
            m_image = Image::FromFile(m_path.c_str());
            if (m_image && m_image->GetLastStatus() != Ok) {
                delete m_image;
                m_image = nullptr;
            }
        }
        m_hwnd = CreateWindowExW(0, L"FolderNotePreviewWnd", L"",
                                 WS_CHILD | WS_VISIBLE | WS_CLIPCHILDREN,
                                 m_rect.left, m_rect.top,
                                 m_rect.right - m_rect.left,
                                 m_rect.bottom - m_rect.top,
                                 m_hwndParent, nullptr, g_hInst, this);
        if (!m_hwnd) return E_FAIL;

        HFONT font = (HFONT)GetStockObject(DEFAULT_GUI_FONT);
        m_hwndEdit = CreateWindowExW(
            WS_EX_CLIENTEDGE, L"EDIT", L"",
            WS_CHILD | WS_VISIBLE | WS_VSCROLL | ES_MULTILINE | ES_AUTOVSCROLL |
                ES_WANTRETURN,
            0, 0, 0, 0, m_hwnd, (HMENU)1001, g_hInst, nullptr);
        m_hwndSave = CreateWindowExW(0, L"BUTTON", L"保存说明",
                                     WS_CHILD | WS_VISIBLE | BS_PUSHBUTTON,
                                     0, 0, 0, 0, m_hwnd, (HMENU)1002, g_hInst, nullptr);
        m_hwndSearch = CreateWindowExW(0, L"BUTTON", L"联网搜索这个名字",
                                       WS_CHILD | WS_VISIBLE | BS_PUSHBUTTON,
                                       0, 0, 0, 0, m_hwnd, (HMENU)1003, g_hInst, nullptr);
        for (HWND h : {m_hwndEdit, m_hwndSave, m_hwndSearch})
            SendMessageW(h, WM_SETFONT, (WPARAM)font, TRUE);
        SendMessageW(m_hwndEdit, EM_SETCUEBANNER, TRUE,
                     (LPARAM)L"在这里写说明书：这是什么、放什么、怎么用……");
        std::wstring loaded = LoadNote(m_path);
        LogLine(L"DoPreview path=" + m_path + L" loadedLen=" + std::to_wstring(loaded.size()) + L" noteFile=" + NoteFilePath(m_path));
        SetWindowTextW(m_hwndEdit, loaded.c_str());
        m_dirty = false;
        Layout();
        return S_OK;
    }
    IFACEMETHODIMP Unload() override {
        LogLine(L"Unload dirty=" + std::to_wstring(m_dirty) + L" editAlive=" + std::to_wstring(m_hwndEdit && IsWindow(m_hwndEdit)) + L" path=" + m_path);
        SaveFromEdit();
        if (m_hwnd) {
            DestroyWindow(m_hwnd);
            m_hwnd = m_hwndEdit = m_hwndSave = m_hwndSearch = nullptr;
        }
        if (m_image) { delete m_image; m_image = nullptr; }
        return S_OK;
    }
    IFACEMETHODIMP SetFocus() override {
        if (m_hwndEdit) ::SetFocus(m_hwndEdit);
        return S_OK;
    }
    IFACEMETHODIMP QueryFocus(HWND* phwnd) override {
        if (!phwnd) return E_POINTER;
        *phwnd = GetFocus();
        return S_OK;
    }
    IFACEMETHODIMP TranslateAccelerator(MSG*) override { return S_FALSE; }

    // IOleWindow
    IFACEMETHODIMP GetWindow(HWND* phwnd) override {
        if (!phwnd) return E_POINTER;
        *phwnd = m_hwnd;
        return S_OK;
    }
    IFACEMETHODIMP ContextSensitiveHelp(BOOL) override { return E_NOTIMPL; }

    // IObjectWithSite
    IFACEMETHODIMP SetSite(IUnknown* pSite) override {
        if (m_site) m_site->Release();
        m_site = pSite;
        if (m_site) m_site->AddRef();
        return S_OK;
    }
    IFACEMETHODIMP GetSite(REFIID riid, void** ppv) override {
        if (!m_site) return E_FAIL;
        return m_site->QueryInterface(riid, ppv);
    }

private:
    void SaveFromEdit(bool explicitSave = false) {
        // Explorer may destroy our window before calling Unload; reading a
        // dead edit control yields empty text and would delete the note.
        if (!m_hwndEdit || !IsWindow(m_hwndEdit) || m_path.empty()) return;
        if (!explicitSave && !m_dirty) return;
        int len = GetWindowTextLengthW(m_hwndEdit);
        std::wstring text(len, L'\0');
        GetWindowTextW(m_hwndEdit, text.data(), len + 1);
        m_lastSaveOk = SaveNote(m_path, text);
        LogLine(L"Save explicit=" + std::to_wstring(explicitSave) + L" dirty=" + std::to_wstring(m_dirty) + L" textLen=" + std::to_wstring(text.size()) + L" ok=" + std::to_wstring(m_lastSaveOk) + L" path=" + m_path);
        if (m_lastSaveOk) m_dirty = false;
    }

    void Layout() {
        if (!m_hwnd) return;
        int w = m_rect.right - m_rect.left;
        int h = m_rect.bottom - m_rect.top;
        MoveWindow(m_hwnd, m_rect.left, m_rect.top, w, h, TRUE);
        const int labelH = 26, btnH = 30, pad = 8;
        int editTop = labelH + pad;
        if (m_isImage) editTop = labelH + (h - labelH - btnH - pad * 2) * 55 / 100 + pad;
        int editH = h - editTop - btnH - pad * 2;
        if (editH < 40) editH = 40;
        if (m_hwndEdit)
            MoveWindow(m_hwndEdit, pad, editTop, w - pad * 2, editH, TRUE);
        int btnY = editTop + editH + pad;
        if (m_hwndSave)
            MoveWindow(m_hwndSave, pad, btnY, 110, btnH, TRUE);
        if (m_hwndSearch)
            MoveWindow(m_hwndSearch, pad + 118, btnY, 170, btnH, TRUE);
        InvalidateRect(m_hwnd, nullptr, TRUE);
    }

    void Paint(HDC hdc) {
        RECT rc;
        GetClientRect(m_hwnd, &rc);
        FillRect(hdc, &rc, (HBRUSH)(COLOR_WINDOW + 1));
        SetBkMode(hdc, TRANSPARENT);
        HFONT font = (HFONT)GetStockObject(DEFAULT_GUI_FONT);
        HGDIOBJ old = SelectObject(hdc, font);
        std::wstring title = (m_isDir ? L"📁 " : L"📄 ") + BaseName(m_path) +
                             L"  ·  说明书（小样 v4）";
        RECT label = {8, 4, rc.right - 8, 26};
        DrawTextW(hdc, title.c_str(), -1, &label,
                  DT_LEFT | DT_VCENTER | DT_END_ELLIPSIS | DT_SINGLELINE);
        if (m_isImage && m_image) {
            int imgTop = 30;
            int imgH = (rc.bottom - 30 - 30 - 16) * 55 / 100;
            int imgW = rc.right - 16;
            UINT iw = m_image->GetWidth(), ih = m_image->GetHeight();
            if (iw && ih) {
                double scale = std::min((double)imgW / iw, (double)imgH / ih);
                int dw = (int)(iw * scale), dh = (int)(ih * scale);
                Graphics g(hdc);
                g.SetInterpolationMode(InterpolationModeHighQualityBicubic);
                g.DrawImage(m_image, 8 + (imgW - dw) / 2, imgTop + (imgH - dh) / 2, dw, dh);
            }
        }
        SelectObject(hdc, old);
    }

    static LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
        FolderNotePreview* self = nullptr;
        if (msg == WM_NCCREATE) {
            auto* cs = (CREATESTRUCTW*)lp;
            self = (FolderNotePreview*)cs->lpCreateParams;
            SetWindowLongPtrW(hwnd, GWLP_USERDATA, (LONG_PTR)self);
        } else {
            self = (FolderNotePreview*)GetWindowLongPtrW(hwnd, GWLP_USERDATA);
        }
        if (self) {
            switch (msg) {
            case WM_PAINT: {
                PAINTSTRUCT ps;
                HDC hdc = BeginPaint(hwnd, &ps);
                self->Paint(hdc);
                EndPaint(hwnd, &ps);
                return 0;
            }
            case WM_SIZE:
                self->Layout();
                return 0;
            case WM_COMMAND:
                if (LOWORD(wp) == 1001 && HIWORD(wp) == EN_CHANGE) {
                    self->m_dirty = true;
                    return 0;
                }
                if (LOWORD(wp) == 1002) {
                    self->SaveFromEdit(true);
                    SetWindowTextW(self->m_hwndSave, self->m_lastSaveOk ? L"已保存 ✓" : L"保存失败 ✗");
                    return 0;
                }
                if (LOWORD(wp) == 1003) {
                    std::wstring url = L"https://www.bing.com/search?q=" +
                                       UrlEncode(BaseName(self->m_path));
                    // prevhost is low-integrity and cannot launch a
                    // browser cleanly (0xc0000142 / integrity clash).
                    // Drop the URL in LocalLow; FolderNoteHelper, running
                    // at normal integrity, picks it up and opens it.
                    std::wstring note = NoteFilePath(L"open");
                    std::wstring file = note.substr(0, note.find_last_of(L'\\')) +
                                        L"\\..\\open-url.txt";
                    int ulen = WideCharToMultiByte(CP_UTF8, 0, url.data(),
                                                   (int)url.size(), nullptr, 0,
                                                   nullptr, nullptr);
                    std::string utf8(ulen, '\0');
                    WideCharToMultiByte(CP_UTF8, 0, url.data(), (int)url.size(),
                                        utf8.data(), ulen, nullptr, nullptr);
                    HANDLE fh = CreateFileW(file.c_str(), GENERIC_WRITE, 0,
                                            nullptr, CREATE_ALWAYS, 0, nullptr);
                    if (fh != INVALID_HANDLE_VALUE) {
                        DWORD wr = 0;
                        WriteFile(fh, utf8.data(), (DWORD)utf8.size(), &wr, nullptr);
                        CloseHandle(fh);
                        SetWindowTextW(self->m_hwndSearch, L"已请求打开搜索");
                    }
                    return 0;
                }
                break;
            }
        }
        return DefWindowProcW(hwnd, msg, wp, lp);
    }

    static void EnsureWindowClass() {
        static bool done = false;
        if (done) return;
        WNDCLASSW wc = {};
        wc.lpfnWndProc = WndProc;
        wc.hInstance = g_hInst;
        wc.lpszClassName = L"FolderNotePreviewWnd";
        wc.hCursor = LoadCursor(nullptr, IDC_ARROW);
        RegisterClassW(&wc);
        done = true;
    }

    LONG m_cRef;
    IUnknown* m_site = nullptr;
    std::wstring m_path;
    HWND m_hwndParent = nullptr;
    HWND m_hwnd = nullptr, m_hwndEdit = nullptr;
    HWND m_hwndSave = nullptr, m_hwndSearch = nullptr;
    RECT m_rect = {};
    bool m_isDir = false, m_isImage = false, m_lastSaveOk = false, m_dirty = false;
    Image* m_image = nullptr;
};

class ClassFactory : public IClassFactory {
public:
    IFACEMETHODIMP QueryInterface(REFIID riid, void** ppv) override {
        if (riid == IID_IUnknown || riid == IID_IClassFactory) {
            *ppv = static_cast<IClassFactory*>(this);
            AddRef();
            return S_OK;
        }
        *ppv = nullptr;
        return E_NOINTERFACE;
    }
    IFACEMETHODIMP_(ULONG) AddRef() override { return InterlockedIncrement(&m_cRef); }
    IFACEMETHODIMP_(ULONG) Release() override {
        LONG c = InterlockedDecrement(&m_cRef);
        if (c == 0) delete this;
        return c;
    }
    IFACEMETHODIMP CreateInstance(IUnknown* pOuter, REFIID riid, void** ppv) override {
        if (pOuter) return CLASS_E_NOAGGREGATION;
        auto* obj = new FolderNotePreview();
        HRESULT hr = obj->QueryInterface(riid, ppv);
        obj->Release();
        return hr;
    }
    IFACEMETHODIMP LockServer(BOOL fLock) override {
        if (fLock) InterlockedIncrement(&g_cRefDll);
        else InterlockedDecrement(&g_cRefDll);
        return S_OK;
    }
private:
    LONG m_cRef = 1;
};

extern "C" BOOL WINAPI DllMain(HINSTANCE hInst, DWORD reason, LPVOID) {
    if (reason == DLL_PROCESS_ATTACH) {
        g_hInst = hInst;
        DisableThreadLibraryCalls(hInst);
    }
    return TRUE;
}

extern "C" HRESULT WINAPI DllGetClassObject(REFCLSID rclsid, REFIID riid, void** ppv) {
    if (rclsid != CLSID_FolderNotePreview) return CLASS_E_CLASSNOTAVAILABLE;
    auto* factory = new ClassFactory();
    HRESULT hr = factory->QueryInterface(riid, ppv);
    factory->Release();
    return hr;
}

extern "C" HRESULT WINAPI DllCanUnloadNow() {
    return g_cRefDll == 0 ? S_OK : S_FALSE;
}

// ---- per-user registration (HKCU only) ----
static bool SetRegString(HKEY root, const std::wstring& sub,
                         const wchar_t* name, const std::wstring& value) {
    HKEY key;
    if (RegCreateKeyExW(root, sub.c_str(), 0, nullptr, 0, KEY_WRITE,
                        nullptr, &key, nullptr) != ERROR_SUCCESS)
        return false;
    LSTATUS s = RegSetValueExW(key, name, 0, REG_SZ,
                               (const BYTE*)value.c_str(),
                               (DWORD)((value.size() + 1) * sizeof(wchar_t)));
    RegCloseKey(key);
    return s == ERROR_SUCCESS;
}

extern "C" HRESULT WINAPI DllRegisterServer() {
    std::wstring clsidKey = L"Software\\Classes\\CLSID\\" + std::wstring(CLSID_STR);
    bool ok = true;
    ok &= SetRegString(HKEY_CURRENT_USER, clsidKey, nullptr, L"FolderNote Preview (prototype)");
    ok &= SetRegString(HKEY_CURRENT_USER, clsidKey, L"AppID", PREVHOST_APPID);
    ok &= SetRegString(HKEY_CURRENT_USER, clsidKey + L"\\InprocServer32",
                       nullptr, GetDllPath());
    ok &= SetRegString(HKEY_CURRENT_USER, clsidKey + L"\\InprocServer32",
                       L"ThreadingModel", L"Apartment");
    ok &= SetRegString(HKEY_CURRENT_USER,
                       L"Software\\Microsoft\\Windows\\CurrentVersion\\PreviewHandlers",
                       CLSID_STR, L"FolderNote Preview (prototype)");
    // The experiment: register for folders.
    for (const wchar_t* obj : {L"Directory", L"Folder"}) {
        ok &= SetRegString(HKEY_CURRENT_USER,
                           std::wstring(L"Software\\Classes\\") + obj +
                               L"\\ShellEx\\" + PREVIEW_SHELLEX,
                           nullptr, CLSID_STR);
    }
    return ok ? S_OK : E_FAIL;
}

extern "C" HRESULT WINAPI DllUnregisterServer() {
    for (const wchar_t* obj : {L"Directory", L"Folder"}) {
        std::wstring sub = std::wstring(L"Software\\Classes\\") + obj +
                           L"\\ShellEx\\" + PREVIEW_SHELLEX;
        RegDeleteKeyW(HKEY_CURRENT_USER, sub.c_str());
    }
    HKEY key;
    if (RegOpenKeyExW(HKEY_CURRENT_USER,
                      L"Software\\Microsoft\\Windows\\CurrentVersion\\PreviewHandlers",
                      0, KEY_WRITE, &key) == ERROR_SUCCESS) {
        RegDeleteValueW(key, CLSID_STR);
        RegCloseKey(key);
    }
    std::wstring clsidKey = L"Software\\Classes\\CLSID\\" + std::wstring(CLSID_STR);
    RegDeleteTreeW(HKEY_CURRENT_USER, clsidKey.c_str());
    return S_OK;
}
