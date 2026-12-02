#include "core/drivers.h"

#include <QStringList>

#include <algorithm>
#include <vector>

#ifndef WIN32_LEAN_AND_MEAN
#  define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#  define NOMINMAX
#endif
#include <windows.h>

#include <softpub.h>
#include <wintrust.h>

namespace tmog {

namespace {

QString cleanDriverPath(QString path)
{
    path = path.trimmed();
    if (path.startsWith(QLatin1Char('"'))) {
        const qsizetype end = path.indexOf(QLatin1Char('"'), 1);
        path = end > 0 ? path.mid(1, end - 1) : path.mid(1);
    } else {
        // Image paths may carry arguments after the .sys file name.
        const qsizetype sys = path.indexOf(QStringLiteral(".sys"), 0, Qt::CaseInsensitive);
        if (sys > 0) {
            path = path.left(sys + 4);
        }
    }
    if (path.startsWith(QStringLiteral("\\??\\"))) {
        path = path.mid(4);
    }
    return path;
}

QString windowsDirectory()
{
    wchar_t buffer[MAX_PATH]{};
    const UINT length = GetWindowsDirectoryW(buffer, MAX_PATH);
    return length > 0 ? QString::fromWCharArray(buffer, static_cast<int>(length)) : QString();
}

QString expandSystemRoot(const QString &path)
{
    const QString root = windowsDirectory();
    if (root.isEmpty()) {
        return path;
    }
    if (path.startsWith(QStringLiteral("\\SystemRoot\\"), Qt::CaseInsensitive)) {
        return root + path.mid(11);
    }
    if (path.startsWith(QStringLiteral("%SystemRoot%\\"), Qt::CaseInsensitive)) {
        return root + path.mid(13);
    }
    if (path.startsWith(QStringLiteral("System32\\"), Qt::CaseInsensitive)) {
        return root + QLatin1Char('\\') + path;
    }
    return path;
}

void readVersionInfo(const QString &path, QString &version, QString &publisher)
{
    const std::wstring wide = expandSystemRoot(path).toStdWString();
    DWORD handle = 0;
    const DWORD size = GetFileVersionInfoSizeW(wide.c_str(), &handle);
    if (size == 0) {
        return;
    }
    std::vector<BYTE> data(size);
    if (!GetFileVersionInfoW(wide.c_str(), 0, size, data.data())) {
        return;
    }
    VS_FIXEDFILEINFO *info = nullptr;
    UINT infoLength = 0;
    if (VerQueryValueW(data.data(),
                       L"\\",
                       reinterpret_cast<LPVOID *>(&info),
                       &infoLength)
            && info != nullptr
        && info->dwSignature == 0xFEEF04BD) {
        version = QStringLiteral("%1.%2.%3.%4")
                      .arg(HIWORD(info->dwFileVersionMS))
                      .arg(LOWORD(info->dwFileVersionMS))
                      .arg(HIWORD(info->dwFileVersionLS))
                      .arg(LOWORD(info->dwFileVersionLS));
    }

    struct Translation
    {
        WORD language;
        WORD codePage;
    };
    Translation *translations = nullptr;
    UINT translationLength = 0;
    if (!VerQueryValueW(data.data(),
                        L"\\VarFileInfo\\Translation",
                        reinterpret_cast<LPVOID *>(&translations),
                        &translationLength)
        || translations == nullptr || translationLength < sizeof(Translation)) {
        return;
    }
    const QString query = QStringLiteral("\\StringFileInfo\\%1%2\\CompanyName")
                              .arg(translations[0].language, 4, 16, QLatin1Char('0'))
                              .arg(translations[0].codePage, 4, 16, QLatin1Char('0'));
    const std::wstring queryWide = query.toStdWString();
    wchar_t *value = nullptr;
    UINT valueLength = 0;
    if (VerQueryValueW(data.data(),
                       queryWide.c_str(),
                       reinterpret_cast<LPVOID *>(&value),
                       &valueLength)
        && value != nullptr && valueLength > 1) {
        publisher = QString::fromWCharArray(value, static_cast<int>(valueLength) - 1).trimmed();
    }
}

// Signature state is what the loader enforces on this machine, so it is read
// with the same WinVerifyTrust policy the system uses for a cached catalog-
// backed check. Revocation is not fetched (network-free by design).
QString verifySignature(const QString &path)
{
    if (path.isEmpty()) {
        return {};
    }
    const std::wstring wide = expandSystemRoot(path).toStdWString();
    WINTRUST_FILE_INFO fileInfo{};
    fileInfo.cbStruct = sizeof(fileInfo);
    fileInfo.pcwszFilePath = wide.c_str();

    WINTRUST_DATA data{};
    data.cbStruct = sizeof(data);
    data.dwUIChoice = WTD_UI_NONE;
    data.fdwRevocationChecks = WTD_REVOKE_NONE;
    data.dwUnionChoice = WTD_CHOICE_FILE;
    data.pFile = &fileInfo;
    data.dwStateAction = WTD_STATEACTION_VERIFY;
    data.dwProvFlags = WTD_CACHE_ONLY_URL_RETRIEVAL | WTD_SAFER_FLAG;

    GUID policy = WINTRUST_ACTION_GENERIC_VERIFY_V2;
    const LONG status = WinVerifyTrust(nullptr, &policy, &data);

    data.dwStateAction = WTD_STATEACTION_CLOSE;
    WinVerifyTrust(nullptr, &policy, &data);

    switch (status) {
    case ERROR_SUCCESS:
        return QStringLiteral("Signed");
    case TRUST_E_NOSIGNATURE:
        return QStringLiteral("Unsigned");
    case TRUST_E_EXPLICIT_DISTRUST:
        return QStringLiteral("Distrusted");
    case CERT_E_UNTRUSTEDROOT:
    case CERT_E_CHAINING:
        return QStringLiteral("Untrusted chain");
    case TRUST_E_BAD_DIGEST:
        return QStringLiteral("Bad digest");
    case TRUST_E_SUBJECT_FORM_UNKNOWN:
    case TRUST_E_PROVIDER_UNKNOWN:
        return QStringLiteral("No signature provider");
    default:
        return QStringLiteral("Check failed (0x%1)")
            .arg(static_cast<quint32>(status), 0, 16);
    }
}

QString serviceStateName(DWORD state)
{
    switch (state) {
    case SERVICE_RUNNING:
        return QStringLiteral("Running");
    case SERVICE_STOPPED:
        return QStringLiteral("Stopped");
    case SERVICE_START_PENDING:
        return QStringLiteral("Starting");
    case SERVICE_STOP_PENDING:
        return QStringLiteral("Stopping");
    case SERVICE_CONTINUE_PENDING:
        return QStringLiteral("Resuming");
    case SERVICE_PAUSE_PENDING:
        return QStringLiteral("Pausing");
    case SERVICE_PAUSED:
        return QStringLiteral("Paused");
    default:
        return QStringLiteral("Unknown");
    }
}

QString startTypeName(DWORD type)
{
    switch (type) {
    case SERVICE_BOOT_START:
        return QStringLiteral("Boot");
    case SERVICE_SYSTEM_START:
        return QStringLiteral("System");
    case SERVICE_AUTO_START:
        return QStringLiteral("Auto");
    case SERVICE_DEMAND_START:
        return QStringLiteral("Manual");
    case SERVICE_DISABLED:
        return QStringLiteral("Disabled");
    default:
        return QStringLiteral("Unknown");
    }
}

struct DriverConfig
{
    QString path;
    int startType = -1;
};

DriverConfig queryDriverConfig(SC_HANDLE manager, LPCWSTR name)
{
    DriverConfig config;
    SC_HANDLE service = OpenServiceW(manager, name, SERVICE_QUERY_CONFIG);
    if (!service) {
        return config;
    }
    DWORD needed = 0;
    QueryServiceConfigW(service, nullptr, 0, &needed);
    if (needed > 0) {
        std::vector<BYTE> buffer(needed);
        auto *raw = reinterpret_cast<QUERY_SERVICE_CONFIGW *>(buffer.data());
        DWORD actual = 0;
        if (QueryServiceConfigW(service, raw, needed, &actual)) {
            config.startType = static_cast<int>(raw->dwStartType);
            if (raw->lpBinaryPathName != nullptr) {
                config.path = cleanDriverPath(QString::fromWCharArray(raw->lpBinaryPathName));
            }
        }
    }
    CloseServiceHandle(service);
    return config;
}

} // namespace

QVector<DriverInfo> enumerateDrivers(QString &error)
{
    QVector<DriverInfo> out;
    SC_HANDLE manager = OpenSCManagerW(nullptr, nullptr, SC_MANAGER_ENUMERATE_SERVICE);
    if (!manager) {
        error = GetLastError() == ERROR_ACCESS_DENIED
            ? QStringLiteral("Access denied opening the service manager")
            : QStringLiteral("Could not open the service manager (error %1)")
                  .arg(GetLastError());
        return out;
    }

    DWORD needed = 0;
    DWORD returned = 0;
    DWORD resume = 0;
    EnumServicesStatusExW(manager,
                          SC_ENUM_PROCESS_INFO,
                          SERVICE_DRIVER,
                          SERVICE_STATE_ALL,
                          nullptr,
                          0,
                          &needed,
                          &returned,
                          &resume,
                          nullptr);
    if (needed == 0) {
        error = QStringLiteral("Could not enumerate drivers (error %1)").arg(GetLastError());
        CloseServiceHandle(manager);
        return out;
    }

    std::vector<BYTE> buffer(needed);
    auto *infos = reinterpret_cast<ENUM_SERVICE_STATUS_PROCESSW *>(buffer.data());
    DWORD capacity = needed;
    if (!EnumServicesStatusExW(manager,
                               SC_ENUM_PROCESS_INFO,
                               SERVICE_DRIVER,
                               SERVICE_STATE_ALL,
                               buffer.data(),
                               needed,
                               &capacity,
                               &returned,
                               &resume,
                               nullptr)) {
        error = QStringLiteral("Could not enumerate drivers (error %1)").arg(GetLastError());
        CloseServiceHandle(manager);
        return out;
    }

    out.reserve(static_cast<int>(returned));
    for (DWORD i = 0; i < returned; ++i) {
        DriverInfo info;
        info.name = QString::fromWCharArray(infos[i].lpServiceName);
        info.displayName = infos[i].lpDisplayName != nullptr
            ? QString::fromWCharArray(infos[i].lpDisplayName)
            : info.name;
        info.state = serviceStateName(infos[i].ServiceStatusProcess.dwCurrentState);
        const DriverConfig config = queryDriverConfig(manager, infos[i].lpServiceName);
        info.startType =
            config.startType >= 0 ? startTypeName(static_cast<DWORD>(config.startType))
                                  : QStringLiteral("Unknown");
        info.path = config.path;
        readVersionInfo(config.path, info.version, info.publisher);
        info.signature = verifySignature(config.path);
        out.append(info);
    }
    CloseServiceHandle(manager);

    std::sort(out.begin(), out.end(), [](const DriverInfo &a, const DriverInfo &b) {
        return a.name.compare(b.name, Qt::CaseInsensitive) < 0;
    });
    if (out.isEmpty()) {
        error = QStringLiteral("No drivers reported");
    }
    return out;
}

} // namespace tmog
