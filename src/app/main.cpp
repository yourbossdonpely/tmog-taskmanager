#include "core/settings.h"
#include "core/version.h"
#include "ui/main_window.h"
#include "ui/theme.h"

#include <QApplication>
#include <QCommandLineOption>
#include <QCommandLineParser>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QScrollBar>
#include <QTextStream>
#include <QTimer>

#include <cstdio>
#include <cstring>
#include <functional>

#ifdef Q_OS_WIN
#  define WIN32_LEAN_AND_MEAN
#  include <windows.h>
#endif

namespace {

bool hasArgument(int argc, char **argv, const char *name)
{
    for (int index = 1; index < argc; ++index) {
        if (std::strcmp(argv[index], name) == 0) {
            return true;
        }
    }
    return false;
}

void attachParentConsole()
{
#ifdef Q_OS_WIN
    if (!AttachConsole(ATTACH_PARENT_PROCESS)) {
        return;
    }
#  ifdef _MSC_VER
    FILE *stream = nullptr;
    freopen_s(&stream, "CONOUT$", "w", stdout);
    freopen_s(&stream, "CONOUT$", "w", stderr);
    freopen_s(&stream, "CONIN$", "r", stdin);
#  endif
#endif
}

void writeOutput(const char *text)
{
#ifdef Q_OS_WIN
    HANDLE handle = GetStdHandle(STD_OUTPUT_HANDLE);
    if (handle == nullptr || handle == INVALID_HANDLE_VALUE) {
        attachParentConsole();
        handle = GetStdHandle(STD_OUTPUT_HANDLE);
    }
    if (handle != nullptr && handle != INVALID_HANDLE_VALUE) {
        DWORD written = 0;
        WriteFile(handle, text, static_cast<DWORD>(std::strlen(text)), &written, nullptr);
        return;
    }
#endif
    std::fputs(text, stdout);
}

void printUsage()
{
    const QByteArray product = tmog::productName().toLocal8Bit();
    writeOutput(product.constData());
    writeOutput("\n\nUsage: TaskManagerOG [options]\n\n");
    writeOutput("Options:\n");
    writeOutput("  --version              Print the product name and version, then exit\n");
    writeOutput("  --smoke-gui            Build and render the window, then exit\n");
    writeOutput("  --screenshot <path>    Render the window to a PNG and exit\n");
    writeOutput("  --help                 Show this help\n");
}

} // namespace

int main(int argc, char **argv)
{
    if (hasArgument(argc, argv, "--version") || hasArgument(argc, argv, "--help")) {
        attachParentConsole();
        if (hasArgument(argc, argv, "--version")) {
            writeOutput(tmog::versionLine().toLocal8Bit().constData());
            writeOutput("\n");
        } else {
            printUsage();
        }
        return 0;
    }

    const bool screenshotRequested = hasArgument(argc, argv, "--screenshot");
    if (screenshotRequested) {
        QCoreApplication::setAttribute(Qt::AA_Use96Dpi);
    }

    QApplication app(argc, argv);
    QApplication::setApplicationName(QStringLiteral("TaskManagerOG"));
    QApplication::setApplicationDisplayName(tmog::productName());
    QApplication::setOrganizationName(QStringLiteral("Don Pely"));
    QApplication::setOrganizationDomain(QStringLiteral("donpely.com"));
    QApplication::setApplicationVersion(tmog::version());

    QCommandLineParser parser;
    parser.setApplicationDescription(tmog::productName());
    parser.addHelpOption();
    parser.addVersionOption();
    QCommandLineOption smokeOption(QStringLiteral("smoke-gui"),
                                   QStringLiteral("Render the window and exit."));
    QCommandLineOption screenshotOption(QStringLiteral("screenshot"),
                                        QStringLiteral("Render the window to a PNG and exit."),
                                        QStringLiteral("path"));
    parser.addOption(smokeOption);
    parser.addOption(screenshotOption);
    parser.process(app);

    tmog::Settings settings;
    settings.load();

    tmog::ui::MainWindow window(settings);
    if (parser.isSet(screenshotOption)) {
        // Verification hook: TMOG_SHOT_W/H override the capture size.
        bool widthOk = false;
        bool heightOk = false;
        const int shotW = qEnvironmentVariableIntValue("TMOG_SHOT_W", &widthOk);
        const int shotH = qEnvironmentVariableIntValue("TMOG_SHOT_H", &heightOk);
        window.setFixedSize(widthOk && shotW > 0 ? shotW : 1800,
                            heightOk && shotH > 0 ? shotH : 1156);
    }
    window.show();

    if (parser.isSet(screenshotOption)) {
        const QString path = QFileInfo(parser.value(screenshotOption)).absoluteFilePath();
        QDir().mkpath(QFileInfo(path).absolutePath());
        QTimer::singleShot(1600, &app, [&window, path]() {
            window.grab().save(path, "PNG");
            if (qEnvironmentVariableIsSet("TMOG_DUMP_LAYOUT")) {
                QFile dump(path + QStringLiteral(".layout.txt"));
                if (dump.open(QIODevice::WriteOnly | QIODevice::Text)) {
                    QTextStream out(&dump);
                    std::function<void(const QObject *, int)> walk =
                        [&](const QObject *o, int depth) {
                            const auto *w = qobject_cast<const QWidget *>(o);
                            if (w && depth < 12) {
                                const bool interesting =
                                    w->objectName() == QStringLiteral("Card")
                                    || w->objectName() == QStringLiteral("Pages")
                                    || w->objectName()
                                        == QStringLiteral("ScrollViewport")
                                    || qobject_cast<const QScrollBar *>(w) != nullptr
                                    || QString::fromLatin1(w->metaObject()->className())
                                           .contains(QStringLiteral("Summary"));
                                if (interesting) {
                                    out << QString(depth * 2, u' ')
                                        << w->metaObject()->className() << ' '
                                        << w->objectName() << " geo=" << w->geometry().x()
                                        << ',' << w->geometry().y() << ','
                                        << w->geometry().width() << 'x'
                                        << w->geometry().height()
                                        << " min=" << w->minimumSize().width() << 'x'
                                        << w->minimumSize().height()
                                        << " minHint=" << w->minimumSizeHint().width()
                                        << 'x' << w->minimumSizeHint().height()
                                        << " visible=" << w->isVisible() << '\n';
                                }
                            }
                            for (const QObject *c : o->children()) {
                                walk(c, depth + 1);
                            }
                        };
                    walk(&window, 0);
                }
            }
            QCoreApplication::quit();
        });
    } else if (parser.isSet(smokeOption)) {
        // Walk every destination so a page that cannot construct, switch to or
        // paint fails here instead of in front of a user. The steps are short
        // enough that the whole walk stays well under a second of scheduled
        // work, which keeps the run cheap on a loaded CI runner.
        // A smaller viewport paints the same widgets for a fraction of the
        // pixels, which keeps the walk cheap on a loaded runner.
        window.resize(1280, 800);
        const int destinations = window.destinationCount();
        constexpr int stepMs = 20;
        bool failed = destinations == 0;
        for (int index = 0; index < destinations; ++index) {
            QTimer::singleShot(120 + index * stepMs, &app, [&window, &failed, index]() {
                window.showDestinationForVerification(index);
                // Paint the page under test synchronously, plus the whole window
                // once for the shell chrome. No processEvents() here: it would let
                // the next step's timer fire inside this one and make the check
                // compare against a page that has already moved on.
                if (QWidget *page = window.currentPageWidget()) {
                    page->repaint();
                }
                if (index == 0) {
                    window.repaint();
                }
                if (window.currentDestination() != index) {
                    std::fprintf(stderr,
                                 "smoke: destination %d did not become current\n",
                                 index);
                    failed = true;
                }
            });
        }
        QTimer::singleShot(120 + destinations * stepMs + 200,
                           &app,
                           [&app, &window, &failed, destinations]() {
                               // Close inside the event loop so teardown is not left
                               // to stack unwinding after quit.
                               window.close();
                               if (failed) {
                                   std::fprintf(stderr, "smoke: destination walk failed\n");
                               } else {
                                   std::fprintf(stdout,
                                                "smoke: %d destinations rendered\n",
                                                destinations);
                               }
                               QCoreApplication::exit(failed ? 1 : 0);
                           });
    }

    return app.exec();
}
