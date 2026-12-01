#ifndef _WIN32_WINNT
#  define _WIN32_WINNT 0x0601
#endif

#include "core/service_actions.h"
#include "core/audit.h"

#include <windows.h>
#include <winsvc.h>

namespace tmog {

namespace {

QString accessMessage(DWORD error)
{
    if (error == ERROR_ACCESS_DENIED) {
        return QStringLiteral("Access denied (requires elevation, or the service forbids it).");
    }
    if (error == ERROR_SERVICE_DOES_NOT_EXIST) {
        return QStringLiteral("Service not found.");
    }
    return QStringLiteral("Operation failed (error %1).").arg(error);
}

DWORD serviceState(SC_HANDLE service)
{
    SERVICE_STATUS_PROCESS status{};
    DWORD bytes = 0;
    if (!QueryServiceStatusEx(service,
                              SC_STATUS_PROCESS_INFO,
                              reinterpret_cast<LPBYTE>(&status),
                              sizeof(status),
                              &bytes)) {
        return 0;
    }
    return status.dwCurrentState;
}

ActionResult startService(SC_HANDLE manager, LPCWSTR name)
{
    SC_HANDLE service =
        OpenServiceW(manager, name, SERVICE_START | SERVICE_QUERY_STATUS);
    if (!service) {
        return {false, accessMessage(GetLastError())};
    }
    ActionResult result{true, QStringLiteral("Start requested.")};
    if (!StartServiceW(service, 0, nullptr)) {
        const DWORD error = GetLastError();
        result = error == ERROR_SERVICE_ALREADY_RUNNING
            ? ActionResult{true, QStringLiteral("Already running.")}
            : ActionResult{false, accessMessage(error)};
    }
    CloseServiceHandle(service);
    return result;
}

ActionResult stopService(SC_HANDLE manager, LPCWSTR name)
{
    SC_HANDLE service =
        OpenServiceW(manager, name, SERVICE_STOP | SERVICE_QUERY_STATUS);
    if (!service) {
        return {false, accessMessage(GetLastError())};
    }
    SERVICE_STATUS status{};
    ActionResult result{true, QStringLiteral("Stop requested.")};
    if (!ControlService(service, SERVICE_CONTROL_STOP, &status)) {
        const DWORD error = GetLastError();
        if (error == ERROR_SERVICE_NOT_ACTIVE) {
            result = {true, QStringLiteral("Already stopped.")};
        } else if (error == ERROR_INVALID_SERVICE_CONTROL) {
            result = {false,
                      QStringLiteral("This service does not accept stop commands.")};
        } else {
            result = {false, accessMessage(error)};
        }
    }
    CloseServiceHandle(service);
    return result;
}

ActionResult restartService(SC_HANDLE manager, LPCWSTR name)
{
    const ActionResult stopped = stopService(manager, name);
    if (!stopped.ok) {
        return stopped;
    }
    SC_HANDLE watch = OpenServiceW(manager, name, SERVICE_QUERY_STATUS);
    if (watch) {
        for (int i = 0; i < 60; ++i) {
            if (serviceState(watch) == SERVICE_STOPPED) {
                break;
            }
            Sleep(500);
        }
        CloseServiceHandle(watch);
    }
    SC_HANDLE check = OpenServiceW(manager, name, SERVICE_QUERY_STATUS);
    bool isStopped = true;
    if (check) {
        isStopped = serviceState(check) == SERVICE_STOPPED;
        CloseServiceHandle(check);
    }
    if (!isStopped) {
        return {false, QStringLiteral("Timed out waiting for the service to stop.")};
    }
    const ActionResult started = startService(manager, name);
    if (!started.ok) {
        return {false,
                QStringLiteral("Stopped, but could not start: %1").arg(started.message)};
    }
    return {true, QStringLiteral("Restarted.")};
}

} // namespace

ActionResult performServiceAction(const QString &name, ServiceAction action)
{
    ActionResult result{false, QStringLiteral("No service selected.")};
    if (!name.isEmpty()) {
        SC_HANDLE manager = OpenSCManagerW(nullptr, nullptr, SC_MANAGER_CONNECT);
        if (!manager) {
            result = {false, accessMessage(GetLastError())};
        } else {
            const LPCWSTR target = reinterpret_cast<LPCWSTR>(name.utf16());
            switch (action) {
            case ServiceAction::Start:
                result = startService(manager, target);
                break;
            case ServiceAction::Stop:
                result = stopService(manager, target);
                break;
            case ServiceAction::Restart:
                result = restartService(manager, target);
                break;
            }
            CloseServiceHandle(manager);
        }
    }
    auditRecord(QStringLiteral("service.") + serviceActionName(action),
                name,
                result.ok,
                result.message);
    return result;
}

ServiceAccess queryServiceAccess(const QString &name)
{
    ServiceAccess access;
    if (name.isEmpty()) {
        access.reason = QStringLiteral("No service selected.");
        return access;
    }
    SC_HANDLE manager = OpenSCManagerW(nullptr, nullptr, SC_MANAGER_CONNECT);
    if (!manager) {
        access.reason = accessMessage(GetLastError());
        return access;
    }
    const LPCWSTR target = reinterpret_cast<LPCWSTR>(name.utf16());
    DWORD startError = 0;
    DWORD stopError = 0;
    SC_HANDLE startProbe = OpenServiceW(manager, target, SERVICE_START);
    if (startProbe) {
        access.canStart = true;
        CloseServiceHandle(startProbe);
    } else {
        startError = GetLastError();
    }
    SC_HANDLE stopProbe = OpenServiceW(manager, target, SERVICE_STOP);
    if (stopProbe) {
        access.canStop = true;
        CloseServiceHandle(stopProbe);
    } else {
        stopError = GetLastError();
    }
    CloseServiceHandle(manager);
    if (!access.canStart && !access.canStop) {
        access.reason = (startError == ERROR_SERVICE_DOES_NOT_EXIST
                         || stopError == ERROR_SERVICE_DOES_NOT_EXIST)
            ? QStringLiteral("Service not found.")
            : QStringLiteral("Access denied (requires elevation, or the service forbids it).");
    } else if (!access.canStart) {
        access.reason = QStringLiteral("Start not permitted.");
    } else if (!access.canStop) {
        access.reason = QStringLiteral("Stop not permitted.");
    }
    return access;
}

} // namespace tmog
