// FolderNoteHelper - medium-integrity companion for the preview handler.
// prevhost.exe runs at low integrity and cannot launch a browser cleanly,
// so the handler drops a URL into LocalLow and this helper opens it.
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <shellapi.h>
#include <shlobj.h>
#include <string>

int WINAPI WinMain(HINSTANCE, HINSTANCE, LPSTR, int) {
    HANDLE mutex = CreateMutexW(nullptr, TRUE, L"FolderNoteHelperMutex");
    if (GetLastError() == ERROR_ALREADY_EXISTS) return 0;

    static const GUID FOLDERID_LocalAppDataLow_ =
        {0xA520A1A4, 0x1780, 0x4FF6, {0xBD, 0x18, 0x16, 0x73, 0x43, 0xC5, 0xAF, 0x16}};
    PWSTR lowPath = nullptr;
    if (FAILED(SHGetKnownFolderPath(FOLDERID_LocalAppDataLow_, 0, nullptr, &lowPath)) || !lowPath)
        return 1;
    std::wstring file = std::wstring(lowPath) + L"\\FolderNotePrototype\\open-url.txt";
    CoTaskMemFree(lowPath);

    for (;;) {
        Sleep(400);
        HANDLE f = CreateFileW(file.c_str(), GENERIC_READ, FILE_SHARE_READ,
                               nullptr, OPEN_EXISTING, 0, nullptr);
        if (f == INVALID_HANDLE_VALUE) continue;
        DWORD size = GetFileSize(f, nullptr);
        std::string utf8(size, '\0');
        DWORD read = 0;
        ReadFile(f, utf8.data(), size, &read, nullptr);
        CloseHandle(f);
        DeleteFileW(file.c_str());
        utf8.resize(read);
        // Only open our own search URLs.
        if (utf8.rfind("https://www.bing.com/search?q=", 0) != 0) continue;
        int len = MultiByteToWideChar(CP_UTF8, 0, utf8.data(), (int)utf8.size(), nullptr, 0);
        std::wstring url(len, L'\0');
        MultiByteToWideChar(CP_UTF8, 0, utf8.data(), (int)utf8.size(), url.data(), len);
        ShellExecuteW(nullptr, L"open", url.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
    }
}
