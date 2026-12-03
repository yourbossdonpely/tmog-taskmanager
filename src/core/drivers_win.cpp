// The CryptCATAdmin*2 catalog APIs below need Windows 8 declarations, so this
// translation unit targets 0x0602. The rest of the project keeps its own
// floor; Qt 6 already requires Windows 10+ at runtime regardless.
#ifdef _WIN32_WINNT
#  undef _WIN32_WINNT
#endif
#define _WIN32_WINNT 0x0602

#include "core/drivers.h"
#include "core/drivers_parse.h"

#include <QDateTime>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QStringList>

#include <algorithm>
#include <cwchar>
#include <vector>

#ifndef WIN32_LEAN_AND_MEAN
#  define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#  define NOMINMAX
#endif
#include <windows.h>

#include <bcrypt.h>
#include <wincrypt.h>
#include <mscat.h>
#include <setupapi.h>
#include <cfgmgr32.h>

// No wuapi.lib ships with the SDK, so this TU defines the Update Session
// GUIDs itself. INITGUID must precede wuapi.h and appear in exactly one TU.
#define INITGUID
#include <wuapi.h>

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

// Signature state is membership, not chain validation: an embedded PKCS#7
// signature or a catalog entry holding the file hash both read as Signed.
// (WinVerifyTrust was tried first and reports TRUST_E_NOSIGNATURE even for
// catalog-signed inbox drivers on this box, so it cannot be used here.)
// Display only, never a trust decision; revocation is not fetched.
struct CatalogContext
{
    HCATADMIN admin = nullptr;

    CatalogContext() = default;
    CatalogContext(const CatalogContext &) = delete;
    CatalogContext &operator=(const CatalogContext &) = delete;

    ~CatalogContext()
    {
        if (admin != nullptr) {
            CryptCATAdminReleaseContext(admin, 0);
        }
    }
};

bool hasEmbeddedSignature(const QString &path)
{
    DWORD encoding = 0;
    DWORD contentType = 0;
    DWORD formatType = 0;
    HCERTSTORE store = nullptr;
    HCRYPTMSG message = nullptr;
    const std::wstring wide = path.toStdWString();
    const bool ok = CryptQueryObject(CERT_QUERY_OBJECT_FILE,
                                     wide.c_str(),
                                     CERT_QUERY_CONTENT_FLAG_PKCS7_SIGNED_EMBED,
                                     CERT_QUERY_FORMAT_FLAG_BINARY,
                                     0,
                                     &encoding,
                                     &contentType,
                                     &formatType,
                                     &store,
                                     &message,
                                     nullptr)
        != FALSE;
    if (store != nullptr) {
        CertCloseStore(store, 0);
    }
    if (message != nullptr) {
        CryptMsgClose(message);
    }
    return ok;
}

// 1 when a catalog holds the file hash, 0 when none does, -1 when the file
// cannot be hashed (missing, unreadable, or no catalog context).
int catalogSigned(HCATADMIN admin, const QString &path)
{
    if (admin == nullptr) {
        return -1;
    }
    const std::wstring wide = path.toStdWString();
    HANDLE file = CreateFileW(wide.c_str(),
                              GENERIC_READ,
                              FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                              nullptr,
                              OPEN_EXISTING,
                              FILE_ATTRIBUTE_NORMAL,
                              nullptr);
    if (file == INVALID_HANDLE_VALUE) {
        return -1;
    }
    DWORD hashSize = 0;
    std::vector<BYTE> hash;
    HCATINFO found = nullptr;
    if (CryptCATAdminCalcHashFromFileHandle2(admin, file, &hashSize, nullptr, 0)
        && hashSize > 0) {
        hash.resize(hashSize);
        HCATINFO previous = nullptr;
        if (CryptCATAdminCalcHashFromFileHandle2(admin, file, &hashSize, hash.data(), 0)) {
            found = CryptCATAdminEnumCatalogFromHash(admin, hash.data(), hashSize, 0, &previous);
        }
    }
    CloseHandle(file);
    if (found == nullptr) {
        return 0;
    }
    CryptCATAdminReleaseCatalogContext(admin, found, 0);
    return 1;
}

DriverSignature verifyWithCatalogs(const QString &path, HCATADMIN admin)
{
    DriverSignature result;
    if (path.isEmpty()) {
        return result;
    }
    const QString full = expandSystemRoot(path);
    // Catalog first: Get-AuthenticodeSignature reports Catalog when a file
    // carries both (e.g. ACPI.sys), so this order matches it exactly.
    const int catalog = catalogSigned(admin, full);
    if (catalog > 0) {
        result.state = QStringLiteral("Signed");
        result.kind = QStringLiteral("catalog");
        return result;
    }
    if (hasEmbeddedSignature(full)) {
        result.state = QStringLiteral("Signed");
        result.kind = QStringLiteral("embedded");
        return result;
    }
    if (catalog < 0) {
        result.state = QStringLiteral("Unknown");
    } else {
        result.state = QStringLiteral("Unsigned");
    }
    return result;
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

    CatalogContext catalogs;
    CryptCATAdminAcquireContext2(&catalogs.admin, nullptr, BCRYPT_SHA256_ALGORITHM, nullptr, 0);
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
        const DriverSignature signature = verifyWithCatalogs(config.path, catalogs.admin);
        info.signature = signature.state;
        info.detail = signature.kind;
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

DriverSignature verifyDriverSignature(const QString &path)
{
    CatalogContext catalogs;
    if (!CryptCATAdminAcquireContext2(&catalogs.admin, nullptr, BCRYPT_SHA256_ALGORITHM, nullptr, 0)) {
        catalogs.admin = nullptr;
    }
    return verifyWithCatalogs(path, catalogs.admin);
}

namespace {

QString deviceRegistryString(HDEVINFO set, SP_DEVINFO_DATA &data, DWORD property)
{
    wchar_t buffer[512]{};
    DWORD type = 0;
    if (!SetupDiGetDeviceRegistryPropertyW(set,
                                           &data,
                                           property,
                                           &type,
                                           reinterpret_cast<PBYTE>(buffer),
                                           sizeof(buffer),
                                           nullptr)) {
        return {};
    }
    if (type != REG_SZ && type != REG_EXPAND_SZ) {
        return {};
    }
    return QString::fromWCharArray(buffer);
}

QStringList deviceRegistryMultiString(HDEVINFO set, SP_DEVINFO_DATA &data, DWORD property)
{
    QStringList out;
    DWORD needed = 0;
    DWORD type = 0;
    SetupDiGetDeviceRegistryPropertyW(set, &data, property, &type, nullptr, 0, &needed);
    if (needed == 0) {
        return out;
    }
    std::vector<BYTE> buffer(needed);
    DWORD actualType = 0;
    if (!SetupDiGetDeviceRegistryPropertyW(set,
                                           &data,
                                           property,
                                           &actualType,
                                           buffer.data(),
                                           needed,
                                           nullptr)
        || actualType != REG_MULTI_SZ) {
        return out;
    }
    const wchar_t *cursor = reinterpret_cast<const wchar_t *>(buffer.data());
    const wchar_t *end = reinterpret_cast<const wchar_t *>(buffer.data() + needed);
    while (cursor < end && *cursor != L'\0') {
        out.append(QString::fromWCharArray(cursor));
        cursor += std::wcslen(cursor) + 1;
    }
    return out;
}

QString driverKeyValue(HKEY key, const wchar_t *name)
{
    wchar_t buffer[512]{};
    DWORD size = sizeof(buffer);
    if (RegGetValueW(key, nullptr, name, RRF_RT_REG_SZ, nullptr, buffer, &size) != ERROR_SUCCESS) {
        return {};
    }
    return QString::fromWCharArray(buffer);
}

void readPnpDriverMeta(const QString &classGuid, const QString &driver, PnpDeviceInfo &info)
{
    if (driver.isEmpty()) {
        return;
    }
    // SPDRP_DRIVER normally holds "{class-guid}\NNNN" already; prepend the
    // class GUID only for a bare key name.
    const QString relative = driver.contains(QLatin1Char('\\'))
        ? driver
        : classGuid + QLatin1Char('\\') + driver;
    const QString subkey =
        QStringLiteral("SYSTEM\\CurrentControlSet\\Control\\Class\\%1").arg(relative);
    HKEY key = nullptr;
    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE,
                      subkey.toStdWString().c_str(),
                      0,
                      KEY_READ,
                      &key)
        != ERROR_SUCCESS) {
        return;
    }
    info.provider = driverKeyValue(key, L"ProviderName");
    info.version = driverKeyValue(key, L"DriverVersion");
    info.date = windowsDriverDateToIso(driverKeyValue(key, L"DriverDate"));
    info.inf = driverKeyValue(key, L"InfPath");
    RegCloseKey(key);
}

template <typename T>
struct ComPtr
{
    T *ptr = nullptr;

    ComPtr() = default;
    ComPtr(const ComPtr &) = delete;
    ComPtr &operator=(const ComPtr &) = delete;

    ~ComPtr() { reset(); }

    void reset(T *value = nullptr)
    {
        if (ptr != nullptr) {
            ptr->Release();
        }
        ptr = value;
    }

    T **address()
    {
        reset();
        return &ptr;
    }

    T *get() const { return ptr; }
    T *operator->() const { return ptr; }
};

struct ComInit
{
    bool active = false;

    explicit ComInit(HRESULT result)
        : active(result == S_OK)
    {
    }

    ~ComInit()
    {
        if (active) {
            CoUninitialize();
        }
    }
};

struct Bstr
{
    BSTR value = nullptr;

    Bstr() = default;
    Bstr(const Bstr &) = delete;
    Bstr &operator=(const Bstr &) = delete;

    ~Bstr()
    {
        if (value != nullptr) {
            SysFreeString(value);
        }
    }

    BSTR *out()
    {
        if (value != nullptr) {
            SysFreeString(value);
            value = nullptr;
        }
        return &value;
    }

    QString text() const
    {
        if (value == nullptr) {
            return {};
        }
        return QString::fromWCharArray(value, static_cast<int>(SysStringLen(value)));
    }
};

void appendOfferHwid(WuDriverOffer &offer, const QString &hwid)
{
    const QString trimmed = hwid.trimmed();
    if (!trimmed.isEmpty() && !offer.hardwareIds.contains(trimmed, Qt::CaseInsensitive)) {
        offer.hardwareIds.append(trimmed);
    }
}

qint64 decimalToBytes(const DECIMAL &value)
{
    double magnitude = static_cast<double>(value.Lo64)
        + static_cast<double>(value.Hi32) * 18446744073709551616.0;
    const BYTE scale = value.scale;
    for (BYTE i = 0; i < scale; ++i) {
        magnitude /= 10.0;
    }
    if (value.sign != 0) {
        magnitude = -magnitude;
    }
    if (magnitude < 0.0 || magnitude > 9.0e18) {
        return 0;
    }
    return static_cast<qint64>(magnitude);
}

} // namespace

QVector<PnpDeviceInfo> enumeratePnpDevices(QString &error)
{
    QVector<PnpDeviceInfo> out;
    HDEVINFO set =
        SetupDiGetClassDevsW(nullptr, nullptr, nullptr, DIGCF_PRESENT | DIGCF_ALLCLASSES);
    if (set == INVALID_HANDLE_VALUE) {
        error = QStringLiteral("Could not open the PnP device set (error %1)").arg(GetLastError());
        return out;
    }
    for (DWORD index = 0;; ++index) {
        SP_DEVINFO_DATA data{};
        data.cbSize = sizeof(data);
        if (!SetupDiEnumDeviceInfo(set, index, &data)) {
            if (GetLastError() != ERROR_NO_MORE_ITEMS) {
                error = QStringLiteral("Could not enumerate PnP devices (error %1)")
                            .arg(GetLastError());
            }
            break;
        }
        PnpDeviceInfo info;
        wchar_t instance[MAX_DEVICE_ID_LEN]{};
        if (SetupDiGetDeviceInstanceIdW(set, &data, instance, MAX_DEVICE_ID_LEN, nullptr)) {
            info.instanceId = QString::fromWCharArray(instance);
        }
        info.name = deviceRegistryString(set, data, SPDRP_FRIENDLYNAME);
        if (info.name.isEmpty()) {
            info.name = deviceRegistryString(set, data, SPDRP_DEVICEDESC);
        }
        info.className = deviceRegistryString(set, data, SPDRP_CLASS).toUpper();
        info.hardwareIds = deviceRegistryMultiString(set, data, SPDRP_HARDWAREID);
        const QString classGuid = deviceRegistryString(set, data, SPDRP_CLASSGUID);
        const QString driverKey = deviceRegistryString(set, data, SPDRP_DRIVER);
        readPnpDriverMeta(classGuid, driverKey, info);
        DWORD status = 0;
        DWORD problem = 0;
        if (CM_Get_DevNode_Status(&status, &problem, data.DevInst, 0) == CR_SUCCESS) {
            info.problem = static_cast<int>(problem);
            info.status = problem == 0 ? QStringLiteral("OK") : QStringLiteral("Error");
        } else {
            info.status = QStringLiteral("Unknown");
        }
        out.append(info);
    }
    SetupDiDestroyDeviceInfoList(set);
    std::sort(out.begin(), out.end(), [](const PnpDeviceInfo &a, const PnpDeviceInfo &b) {
        const int byName = a.name.compare(b.name, Qt::CaseInsensitive);
        return byName != 0 ? byName < 0 : a.instanceId < b.instanceId;
    });
    if (out.isEmpty() && error.isEmpty()) {
        error = QStringLiteral("No PnP devices reported");
    }
    return out;
}

QVector<WuDriverOffer> queryWuDriverOffers(QString &error)
{
    QVector<WuDriverOffer> out;
    // The page calls from a fresh worker thread, so STA initializes here and
    // tears down with the guard; the search itself is synchronous.
    const HRESULT coResult = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    if (FAILED(coResult)) {
        error = QStringLiteral("Could not initialize COM (0x%1)")
                    .arg(static_cast<quint32>(coResult), 0, 16);
        return out;
    }
    const ComInit com(coResult);

    ComPtr<IUpdateSession> session;
    HRESULT hr = CoCreateInstance(CLSID_UpdateSession,
                                  nullptr,
                                  CLSCTX_INPROC_SERVER,
                                  IID_IUpdateSession,
                                  reinterpret_cast<void **>(session.address()));
    if (FAILED(hr) || session.get() == nullptr) {
        error = QStringLiteral("Could not open a Windows Update session (0x%1)")
                    .arg(static_cast<quint32>(hr), 0, 16);
        return out;
    }
    BSTR appId = SysAllocString(L"TMOG/1.0");
    session->put_ClientApplicationID(appId);
    SysFreeString(appId);

    ComPtr<IUpdateSearcher> searcher;
    hr = session->CreateUpdateSearcher(searcher.address());
    if (FAILED(hr) || searcher.get() == nullptr) {
        error = QStringLiteral("Could not create the update searcher (0x%1)")
                    .arg(static_cast<quint32>(hr), 0, 16);
        return out;
    }
    searcher->put_ServerSelection(ssOthers);
    BSTR service = SysAllocString(L"7971f918-a847-4430-9279-4a52d1efe18d");
    searcher->put_ServiceID(service);
    SysFreeString(service);
    searcher->put_Online(VARIANT_TRUE);

    BSTR criteria = SysAllocString(L"IsInstalled=0 and Type='Driver' and IsHidden=0");
    ComPtr<ISearchResult> result;
    hr = searcher->Search(criteria, result.address());
    SysFreeString(criteria);
    if (FAILED(hr) || result.get() == nullptr) {
        error = QStringLiteral("Windows Update search failed (0x%1)")
                    .arg(static_cast<quint32>(hr), 0, 16);
        return out;
    }
    ComPtr<IUpdateCollection> updates;
    LONG count = 0;
    if (FAILED(result->get_Updates(updates.address()))
        || updates.get() == nullptr
        || FAILED(updates->get_Count(&count))) {
        error = QStringLiteral("Could not read the search results");
        return out;
    }
    for (LONG i = 0; i < count; ++i) {
        ComPtr<IUpdate> update;
        if (FAILED(updates->get_Item(i, update.address())) || update.get() == nullptr) {
            continue;
        }
        WuDriverOffer offer;
        Bstr title;
        update->get_Title(title.out());
        offer.title = title.text();
        DECIMAL size{};
        if (SUCCEEDED(update->get_MaxDownloadSize(&size))) {
            offer.sizeBytes = decimalToBytes(size);
        }
        ComPtr<IWindowsDriverUpdate> driver;
        if (SUCCEEDED(update->QueryInterface(IID_IWindowsDriverUpdate,
                                             reinterpret_cast<void **>(driver.address())))
            && driver.get() != nullptr) {
            Bstr driverClass;
            Bstr provider;
            Bstr hwid;
            driver->get_DriverClass(driverClass.out());
            driver->get_DriverProvider(provider.out());
            driver->get_DriverHardwareID(hwid.out());
            offer.driverClass = driverClass.text();
            offer.provider = provider.text();
            appendOfferHwid(offer, hwid.text());
            DATE verDate = 0.0;
            if (SUCCEEDED(driver->get_DriverVerDate(&verDate))) {
                offer.date = oleAutomationDateToIso(verDate);
            }
            // Per-model entries carry the remaining hardware IDs.
            ComPtr<IWindowsDriverUpdate4> driver4;
            if (SUCCEEDED(driver->QueryInterface(IID_IWindowsDriverUpdate4,
                                                 reinterpret_cast<void **>(driver4.address())))
                && driver4.get() != nullptr) {
                ComPtr<IWindowsDriverUpdateEntryCollection> entries;
                LONG entryCount = 0;
                if (SUCCEEDED(driver4->get_WindowsDriverUpdateEntries(entries.address()))
                    && entries.get() != nullptr
                    && SUCCEEDED(entries->get_Count(&entryCount))) {
                    for (LONG e = 0; e < entryCount; ++e) {
                        ComPtr<IWindowsDriverUpdateEntry> entry;
                        if (FAILED(entries->get_Item(e, entry.address()))
                            || entry.get() == nullptr) {
                            continue;
                        }
                        Bstr entryHwid;
                        entry->get_DriverHardwareID(entryHwid.out());
                        appendOfferHwid(offer, entryHwid.text());
                    }
                }
            }
        }
        out.append(offer);
    }
    return out;
}

DriverBackupResult backupDriverPackage(const QString &infName,
                                       const QString &destDir,
                                       QString &error)
{
    DriverBackupResult result;
    if (!isSafeInfName(infName)) {
        error = QStringLiteral("Not a driver package name: %1").arg(infName);
        return result;
    }
    const QString windows = windowsDirectory();
    if (windows.isEmpty()) {
        error = QStringLiteral("Could not locate the Windows directory");
        return result;
    }
    const QString infPath = windows + QStringLiteral("\\INF\\") + infName;
    if (!QFile::exists(infPath)) {
        error = QStringLiteral("Driver package not found: %1").arg(infName);
        return result;
    }
    const std::wstring infWide = infPath.toStdWString();
    DWORD needed = 0;
    std::vector<wchar_t> store(MAX_PATH);
    if (!SetupGetInfDriverStoreLocationW(infWide.c_str(),
                                         nullptr,
                                         nullptr,
                                         store.data(),
                                         MAX_PATH,
                                         &needed)) {
        if (GetLastError() != ERROR_INSUFFICIENT_BUFFER || needed == 0) {
            error = QStringLiteral("Could not locate the driver package for %1 (error %2)")
                        .arg(infName, QString::number(GetLastError()));
            return result;
        }
        store.resize(needed);
        if (!SetupGetInfDriverStoreLocationW(infWide.c_str(),
                                             nullptr,
                                             nullptr,
                                             store.data(),
                                             needed,
                                             &needed)) {
            error = QStringLiteral("Could not locate the driver package for %1 (error %2)")
                        .arg(infName, QString::number(GetLastError()));
            return result;
        }
    }
    // The API returns the store copy of the INF itself; the package is the
    // directory holding it.
    const QString storeInf = QString::fromWCharArray(store.data());
    const QDir packageDir(QFileInfo(storeInf).absolutePath());
    if (storeInf.isEmpty() || !packageDir.exists()) {
        error = QStringLiteral("Driver package files not found for %1").arg(infName);
        return result;
    }
    const QString stamp =
        QDateTime::currentDateTime().toString(QStringLiteral("yyyyMMdd-HHmmss"));
    const QString base = infName.left(infName.size() - 4);
    const QString target =
        QDir(destDir).filePath(QStringLiteral("%1-%2").arg(base, stamp));
    if (QFile::exists(target)) {
        error = QStringLiteral("Backup folder already exists: %1").arg(target);
        return result;
    }
    if (!QDir().mkpath(target)) {
        error = QStringLiteral("Could not create the backup folder: %1").arg(target);
        return result;
    }
    result.path = target;
    auto copyOne = [&result](const QString &from, const QString &to) {
        if (!QDir().mkpath(QFileInfo(to).absolutePath())) {
            return false;
        }
        if (!QFile::copy(from, to)) {
            return false;
        }
        result.fileCount += 1;
        result.sizeBytes += QFileInfo(from).size();
        return true;
    };
    if (!copyOne(infPath, QDir(target).filePath(infName))) {
        error = QStringLiteral("Could not copy %1").arg(infName);
        return result;
    }
    QDirIterator it(packageDir.absolutePath(),
                    QDir::Files | QDir::Hidden | QDir::System,
                    QDirIterator::Subdirectories);
    while (it.hasNext()) {
        const QString from = it.next();
        const QString relative = packageDir.relativeFilePath(from);
        if (relative.compare(infName, Qt::CaseInsensitive) == 0) {
            continue; // the published INF is already placed above
        }
        if (!copyOne(from, QDir(target).filePath(relative))) {
            error = QStringLiteral("Could not copy %1 (partial backup left at %2)")
                        .arg(relative, target);
            return result;
        }
    }
    return result;
}

} // namespace tmog
