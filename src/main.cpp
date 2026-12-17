#include <QApplication>
#include <QDebug>
#include <QFile>
#include <QTextStream>
#include <QDateTime>
#include <QDir>
#include <mutex>
#include "ui/MainWindow.h"
#include "common/Types.h"

#ifdef Q_OS_WIN
#include <windows.h>
#include <DbgHelp.h>
#endif

// 日志输出到文件
static QFile* logFile = nullptr;
static std::mutex logMutex;

void messageHandler(QtMsgType type, const QMessageLogContext& ctx, const QString& msg)
{
    std::lock_guard<std::mutex> lock(logMutex);
    if (!logFile || !logFile->isOpen()) {
        return;
    }
    QTextStream out(logFile);
    QString time = QDateTime::currentDateTime().toString("HH:mm:ss.zzz");
    out << time << " " << msg << "\n";
    out.flush();
}

#ifdef Q_OS_WIN
LONG WINAPI unhandledExceptionFilter(EXCEPTION_POINTERS* exceptionInfo)
{
    QString baseDir = QCoreApplication::applicationDirPath();
    QString stamp = QDateTime::currentDateTime().toString("yyyyMMdd_HHmmss");
    QString dumpPath = baseDir + QStringLiteral("/crash_%1.dmp").arg(stamp);

    HANDLE hFile = CreateFileW(reinterpret_cast<LPCWSTR>(dumpPath.utf16()),
                               GENERIC_WRITE, 0, nullptr,
                               CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (hFile != INVALID_HANDLE_VALUE) {
        MINIDUMP_EXCEPTION_INFORMATION dumpInfo;
        dumpInfo.ThreadId = GetCurrentThreadId();
        dumpInfo.ExceptionPointers = exceptionInfo;
        dumpInfo.ClientPointers = FALSE;
        MiniDumpWriteDump(GetCurrentProcess(), GetCurrentProcessId(),
                          hFile, MiniDumpNormal, &dumpInfo, nullptr, nullptr);
        CloseHandle(hFile);
    }
    return EXCEPTION_EXECUTE_HANDLER;
}
#endif

int main(int argc, char* argv[])
{
    QApplication app(argc, argv);
    app.setApplicationName(QStringLiteral("期货套利交易系统"));

    // 日志文件放在exe同目录
    QString logPath = QCoreApplication::applicationDirPath() + "/debug.log";
    logFile = new QFile(logPath);
    logFile->open(QIODevice::WriteOnly | QIODevice::Append | QIODevice::Text);
    qInstallMessageHandler(messageHandler);

    qRegisterMetaType<TickData>("TickData");
    qRegisterMetaType<OrderInfo>("OrderInfo");
    qRegisterMetaType<std::string>("std::string");
    qRegisterMetaType<std::vector<ContractInfo>>("std::vector<ContractInfo>");
    qRegisterMetaType<std::vector<PositionData>>("std::vector<PositionData>");
    qRegisterMetaType<TradingAccountData>("TradingAccountData");
    qRegisterMetaType<StrategyPositionSnapshot>("StrategyPositionSnapshot");
    qRegisterMetaType<ArbitrageState>("ArbitrageState");

#ifdef Q_OS_WIN
    SetUnhandledExceptionFilter(unhandledExceptionFilter);
#endif

    QObject::connect(&app, &QCoreApplication::aboutToQuit, []() {
        qDebug() << "========== aboutToQuit ==========";
    });

    qDebug() << "========== 程序启动 ==========";

    int ret = 0;
    {
        MainWindow mainWindow;
        mainWindow.setWindowTitle(QStringLiteral("套利交易系统"));
        mainWindow.resize(1200, 800);
        mainWindow.show();

        ret = app.exec();
        qDebug() << "========== 程序退出 ==========";
    }

    qInstallMessageHandler(nullptr);
    {
        std::lock_guard<std::mutex> lock(logMutex);
        if (logFile) {
            logFile->close();
            delete logFile;
            logFile = nullptr;
        }
    }
    return ret;
}
