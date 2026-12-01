#ifndef _WIN32_WINNT
#  define _WIN32_WINNT 0x0601
#endif

#include "core/startup_actions.h"
#include "core/audit.h"

#include <QDir>
#include <QSet>

#include <objbase.h>
#include <shlobj.h>
#include <shobjidl.h>
#include <windows.h>

#include <string>

namespace tmog {

namespace {

constexpr wchar_t kRunKey[] = L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";
constexpr wchar_t kApprovedRunKey[] =
    L"Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\StartupApproved\\Run";
constexpr wchar_t kApprovedFolderKey[] =
    L"Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\StartupApproved\\StartupFolder";

QString accessMessage(DWORD error)
{
    if (error == ERROR_ACCESS_DENIED) {
        return QStringLiteral("Access denied (requires elevation).");
    }
    return QStringLiteral("Operation failed (error %1).").arg(error);
}

StartupState approvalStateFor(HKEY approved, const wchar_t *name)
{
    if (!approved) {
        return StartupState::Enabled;
    }
    BYTE bytes[64]{};
    DWORD size = sizeof(bytes);
    if (RegQueryValueExW(approved, name, nullptr, nullptr, bytes, &size) != ERROR_SUCCESS) {
        return StartupState::Enabled;
    }
    return startupApprovalState(QByteArray(reinterpret_cast<const char *>(bytes), size), true);
}

QString resolveShortcutTarget(const QString &linkPath)
{
    const HRESULT coInit =
        CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
    if (FAILED(coInit)) {
        return {};
    }
    QString target;
    IShellLinkW *link = nullptr;
    if (CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&link))
            == S_OK
        && link) {
        IPersistFile *persist = nullptr;
        if (link->QueryInterface(IID_PPV_ARGS(&persist)) == S_OK && persist) {
            if (persist->Load(reinterpret_cast<LPCWSTR>(linkPath.utf16()), STGM_READ) == S_OK) {
                WCHAR resolved[MAX_PATH]{};
                WIN32_FIND_DATAW data{};
                if (link->GetPath(resolved, MAX_PATH, &data, 0) == S_OK) {
                    target = QString::fromWCharArray(resolved);
                }
            }
            persist->Release();
        }
        link->Release();
    }
    if (coInit == S_OK) {
        CoUninitialize();
    }
    return target;
}

void enumerateRunKey(HKEY root,
                       const QString &hiveTag,
                       const QString &entryTag,
                       const QString &scope,
                       REGSAM view,
                       QVector<StartupEntry> &out,
                       QSet<QString> &seen)
{
    HKEY run = nullptr;
    if (RegOpenKeyExW(root, kRunKey, 0, KEY_QUERY_VALUE | view, &run) != ERROR_SUCCESS) {
        return;
    }
    HKEY approved = nullptr;
    RegOpenKeyExW(root, kApprovedRunKey, 0, KEY_QUERY_VALUE | view, &approved);
    WCHAR name[256]{};
    DWORD index = 0;
    for (;;) {
        DWORD nameLength = 256;
        DWORD type = 0;
        if (RegEnumValueW(run, index++, name, &nameLength, nullptr, &type, nullptr, nullptr)
            != ERROR_SUCCESS) {
            break;
        }
        if (type != REG_SZ && type != REG_EXPAND_SZ) {
            continue;
        }
        WCHAR command[1024]{};
        DWORD commandSize = sizeof(command);
        if (RegQueryValueExW(run, name, nullptr, nullptr, reinterpret_cast<BYTE *>(command), &commandSize)
            != ERROR_SUCCESS) {
            continue;
        }
        const QString valueName = QString::fromWCharArray(name);
        // Registry views can mirror each other (notably HKCU): collapse
        // repeats by hive and value name, keep first occurrence.
        const QString fingerprint = hiveTag + QLatin1Char('\n') + valueName;
        if (seen.contains(fingerprint)) {
            continue;
        }
        seen.insert(fingerprint);
        StartupEntry entry;
        entry.id = QStringLiteral("win-run:%1:%2").arg(entryTag, valueName);
        entry.name = valueName;
        entry.command = QString::fromWCharArray(command);
        entry.location = entryTag + QStringLiteral("\\Run");
        entry.scope = scope;
        entry.state = approvalStateFor(approved, name);
        out.append(entry);
    }
    if (approved) {
        RegCloseKey(approved);
    }
    RegCloseKey(run);
}

void enumerateStartupFolder(REFKNOWNFOLDERID folderId,
                            HKEY root,
                            const QString &tag,
                            const QString &scope,
                            QVector<StartupEntry> &out)
{
    wchar_t *pathRaw = nullptr;
    if (SHGetKnownFolderPath(folderId, 0, nullptr, &pathRaw) != S_OK || !pathRaw) {
        return;
    }
    const QString dir = QString::fromWCharArray(pathRaw);
    CoTaskMemFree(pathRaw);
    HKEY approved = nullptr;
    RegOpenKeyExW(root, kApprovedFolderKey, 0, KEY_QUERY_VALUE, &approved);
    const QStringList files = QDir(dir).entryList(QDir::Files);
    for (const QString &file : files) {
        const QString fullPath = dir + QLatin1Char('\\') + file;
        QString target = resolveShortcutTarget(fullPath);
        if (target.isEmpty()) {
            target = fullPath;
        }
        StartupEntry entry;
        entry.id = QStringLiteral("win-startup:%1:%2").arg(tag, file);
        entry.name = file;
        entry.command = target;
        entry.location = tag + QStringLiteral("\\Startup");
        entry.scope = scope;
        WCHAR name[256]{};
        file.left(255).toWCharArray(name);
        entry.state = approvalStateFor(approved, name);
        out.append(entry);
    }
    if (approved) {
        RegCloseKey(approved);
    }
}

} // namespace

namespace detail {

QVector<StartupEntry> enumerateStartupWin()
{
    QVector<StartupEntry> entries;
    QSet<QString> seen;
    const QString userScope = QStringLiteral("User");
    const QString machineScope = QStringLiteral("Machine");
    enumerateRunKey(HKEY_CURRENT_USER,
                    QStringLiteral("HKCU"),
                    QStringLiteral("HKCU"),
                    userScope,
                    0,
                    entries,
                    seen);
    enumerateRunKey(HKEY_LOCAL_MACHINE,
                    QStringLiteral("HKLM"),
                    QStringLiteral("HKLM"),
                    machineScope,
                    0,
                    entries,
                    seen);
    enumerateRunKey(HKEY_LOCAL_MACHINE,
                    QStringLiteral("HKLM"),
                    QStringLiteral("HKLM32"),
                    machineScope,
                    KEY_WOW64_32KEY,
                    entries,
                    seen);
    enumerateRunKey(HKEY_CURRENT_USER,
                    QStringLiteral("HKCU"),
                    QStringLiteral("HKCU32"),
                    userScope,
                    KEY_WOW64_32KEY,
                    entries,
                    seen);
    enumerateStartupFolder(
        FOLDERID_Startup, HKEY_CURRENT_USER, QStringLiteral("HKCU"), QStringLiteral("User"), entries);
    enumerateStartupFolder(FOLDERID_CommonStartup,
                           HKEY_LOCAL_MACHINE,
                           QStringLiteral("HKLM"),
                           QStringLiteral("Machine"),
                           entries);
    return entries;
}

} // namespace detail

static ActionResult setStartupEnabledImpl(const QString &id, bool enabled)
{
    const QStringList parts = id.split(QLatin1Char(':'));
    if (parts.size() != 3 || (parts[0] != QStringLiteral("win-run") && parts[0] != QStringLiteral("win-startup"))) {
        return {false, QStringLiteral("Unknown startup entry.")};
    }
    HKEY root = nullptr;
    REGSAM view = 0;
    if (parts[1] == QStringLiteral("HKCU")) {
        root = HKEY_CURRENT_USER;
    } else if (parts[1] == QStringLiteral("HKLM")) {
        root = HKEY_LOCAL_MACHINE;
    } else if (parts[1] == QStringLiteral("HKCU32")) {
        root = HKEY_CURRENT_USER;
        view = KEY_WOW64_32KEY;
    } else if (parts[1] == QStringLiteral("HKLM32")) {
        root = HKEY_LOCAL_MACHINE;
        view = KEY_WOW64_32KEY;
    } else {
        return {false, QStringLiteral("Unknown startup entry.")};
    }
    const bool isRun = parts[0] == QStringLiteral("win-run");
    const std::wstring sub = isRun ? kApprovedRunKey : kApprovedFolderKey;
    const std::wstring name = parts[2].toStdWString();
    if (!enabled) {
        HKEY key = nullptr;
        if (RegCreateKeyExW(root, sub.c_str(), 0, nullptr, 0, KEY_SET_VALUE | view, nullptr, &key, nullptr)
            != ERROR_SUCCESS) {
            return {false, accessMessage(GetLastError())};
        }
        FILETIME now{};
        GetSystemTimeAsFileTime(&now);
        ULARGE_INTEGER stamp;
        stamp.LowPart = now.dwLowDateTime;
        stamp.HighPart = now.dwHighDateTime;
        const QByteArray blob = startupApprovalBlob(true, stamp.QuadPart);
        const LSTATUS status = RegSetValueExW(
            key, name.c_str(), 0, REG_BINARY, reinterpret_cast<const BYTE *>(blob.constData()), blob.size());
        RegCloseKey(key);
        if (status != ERROR_SUCCESS) {
            return {false, accessMessage(status)};
        }
        return {true, QStringLiteral("Disabled.")};
    }
    HKEY key = nullptr;
    if (RegOpenKeyExW(root, sub.c_str(), 0, KEY_SET_VALUE | view, &key) != ERROR_SUCCESS) {
        return {true, QStringLiteral("Already enabled.")};
    }
    const LSTATUS status = RegDeleteValueW(key, name.c_str());
    RegCloseKey(key);
    if (status != ERROR_SUCCESS && status != ERROR_FILE_NOT_FOUND) {
        return {false, accessMessage(status)};
    }
    return {true, QStringLiteral("Enabled.")};
}

ActionResult setStartupEnabled(const QString &id, bool enabled)
{
    const ActionResult result = setStartupEnabledImpl(id, enabled);
    auditRecord(QStringLiteral("startup.set"), id, result.ok, result.message);
    return result;
}

} // namespace tmog
