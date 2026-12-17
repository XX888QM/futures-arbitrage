#include "MainWindow.h"
#include "ArbitrageWidget.h"
#include "LoginDialog.h"
#include "../gateway/CtpGateway.h"
#include "../engine/ArbitrageEngine.h"
#include "../engine/RiskManager.h"

#include <QAction>
#include <QApplication>
#include <QCloseEvent>
#include <QCoreApplication>
#include <QDebug>
#include <QDir>
#include <QSet>
#include <QDialog>
#include <QDoubleSpinBox>
#include <QFormLayout>
#include <QCheckBox>
#include <QDialogButtonBox>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QHBoxLayout>
#include <QMdiSubWindow>
#include <QMenu>
#include <QMenuBar>
#include <QMessageBox>
#include <QPushButton>
#include <QSpinBox>
#include <QThread>
#include <QStatusBar>
#include <QTimer>
#include <QTime>
#include <QTimeEdit>
#include <QVBoxLayout>
#include <QWidget>
#include <QDateTime>

#include <algorithm>

namespace {

QTime minutesToTime(int minutes)
{
    minutes = std::clamp(minutes, 0, 24 * 60 - 1);
    return QTime(minutes / 60, minutes % 60);
}

int timeToMinutes(const QTime& time)
{
    return time.hour() * 60 + time.minute();
}

} // namespace

// ============================================================
// 构造
// ============================================================
MainWindow::MainWindow(QWidget* parent)
    : QMainWindow(parent)
{
    // 全局唯一对象
    gateway_ = new CtpGateway(this);

    RiskConfig defaultRisk{};
    defaultRisk.maxTotalLoss       = 10000.0;
    defaultRisk.maxOrdersPerSecond = 5;
    defaultRisk.maxCancelCount     = 500;
    defaultRisk.enableLimitCheck   = true;
    riskMgr_ = new RiskManager(defaultRisk, this);

    // 顶部全局按钮 + MDI 区域
    centralContainer_ = new QWidget(this);
    auto* centralLayout = new QVBoxLayout(centralContainer_);
    centralLayout->setContentsMargins(4, 4, 4, 4);
    centralLayout->setSpacing(4);

    auto* globalBar = new QHBoxLayout;
    btnStartAll_ = new QPushButton(QStringLiteral("一键启动全部"), this);
    btnStartAll_->setFixedHeight(28);
    btnStartAll_->setStyleSheet(
        QStringLiteral("background-color: #9be27a; font-weight: bold;"));
    btnStopAll_ = new QPushButton(QStringLiteral("一键停止全部"), this);
    btnStopAll_->setFixedHeight(28);
    btnStopAll_->setStyleSheet(
        QStringLiteral("background-color: #ffd27f; font-weight: bold;"));
    btnCloseAll_ = new QPushButton(QStringLiteral("一键清仓全部"), this);
    btnCloseAll_->setFixedHeight(28);
    btnCloseAll_->setStyleSheet(
        QStringLiteral("background-color: #ffb347; font-weight: bold;"));
    globalBar->addWidget(btnStartAll_);
    globalBar->addWidget(btnStopAll_);
    globalBar->addWidget(btnCloseAll_);
    globalBar->addStretch();
    centralLayout->addLayout(globalBar);

    mdiArea_ = new QMdiArea(centralContainer_);
    mdiArea_->setHorizontalScrollBarPolicy(Qt::ScrollBarAsNeeded);
    mdiArea_->setVerticalScrollBarPolicy(Qt::ScrollBarAsNeeded);
    centralLayout->addWidget(mdiArea_);
    setCentralWidget(centralContainer_);

    createMenus();
    createStatusBar();

    connect(btnStartAll_, &QPushButton::clicked, this, &MainWindow::onStartAll);
    connect(btnStopAll_, &QPushButton::clicked, this, &MainWindow::onStopAll);
    connect(btnCloseAll_, &QPushButton::clicked, this, &MainWindow::onCloseAllPositions);

    // 登录前禁用交易相关菜单
    enableTradingMenus(false);

    hasLastLoginConfig_ = loadSavedLoginConfig(&lastLoginConfig_);
    if (hasLastLoginConfig_) {
        riskMgr_->updateConfig(lastLoginConfig_.riskConfig);
    }

    // 时间定时刷新
    auto* timer = new QTimer(this);
    connect(timer, &QTimer::timeout, this, [this]() {
        lblCurrentTime_->setText(
            QDateTime::currentDateTime().toString(
                QStringLiteral("yyyy-MM-dd HH:mm:ss")));
        handleAutoTradingSchedule();
    });
    timer->start(1000);

    accountTimer_ = new QTimer(this);
    accountTimer_->setInterval(5000);
    connect(accountTimer_, &QTimer::timeout, this, [this]() {
        gateway_->queryAccount();
    });

    // gateway 信号（CTP回调在工作线程，必须用QueuedConnection）
    connect(gateway_, &CtpGateway::loginSuccess, this, [this]() {
        connected_ = true;
        connectionAttemptInProgress_ = false;
        interactiveLoginAttempt_ = false;
        updateConnectionStatus(QStringLiteral("已连接"),
                               QStringLiteral("color: green; font-weight: bold;"));
        enableTradingMenus(true);
        if (!workspaceRestored_) {
            restoreWorkspace();
            recoverOrphanStrategies();
            workspaceRestored_ = true;
        }
        autoResumeWindowsIfNeeded();
    }, Qt::QueuedConnection);

    connect(gateway_, &CtpGateway::loginSuccess, this, [this]() {
        accountTimer_->start();
    }, Qt::QueuedConnection);

    connect(gateway_, &CtpGateway::loginFailed, this, [this](const QString& reason) {
        connected_ = false;
        connectionAttemptInProgress_ = false;
        accountTimer_->stop();
        updateConnectionStatus(QStringLiteral("连接失败"),
                               QStringLiteral("color: red;"));
        if (interactiveLoginAttempt_) {
            QMessageBox::critical(this, QStringLiteral("登录失败"), reason);
        } else {
            statusBar()->showMessage(
                QString::fromUtf8("自动登录/重连失败: %1").arg(reason), 8000);
        }
        interactiveLoginAttempt_ = false;
    }, Qt::QueuedConnection);

    connect(gateway_, &CtpGateway::disconnected, this, [this]() {
        connected_ = false;
        connectionAttemptInProgress_ = false;
        for (auto& w : arbWidgets_) {
            if (!w.isNull()) {
                w->forceResetAfterDisconnect();
            }
        }
        if (isWithinLoginWindow() && hasLastLoginConfig_) {
            updateConnectionStatus(QStringLiteral("已断开，等待自动重连"),
                                   QStringLiteral("color: orange; font-weight: bold;"));
        } else {
            updateConnectionStatus(QStringLiteral("已断开"),
                                   QStringLiteral("color: red;"));
        }
    }, Qt::QueuedConnection);

    connect(gateway_, &CtpGateway::disconnected, this, [this]() {
        accountTimer_->stop();
    }, Qt::QueuedConnection);

    connect(gateway_, &CtpGateway::accountReady, this,
            [this](const TradingAccountData& account) {
        lblEquity_->setText(
            QString::fromUtf8("权益: %1  可用: %2")
                .arg(account.equity, 0, 'f', 2)
                .arg(account.available, 0, 'f', 2));
        maybeTriggerTakeProfitClose(account.equity);
    }, Qt::QueuedConnection);

    // gateway 报单错误 → 弹窗提示
    connect(gateway_, &CtpGateway::orderError, this,
            [this](int orderRef, const QString& reason) {
        statusBar()->showMessage(
            QString::fromUtf8("报单错误 ref=%1: %2").arg(orderRef).arg(reason),
            5000);
    }, Qt::QueuedConnection);

    // 风控暂停
    connect(riskMgr_, &RiskManager::forceStop, this, [this](const QString& reason) {
        if (forceStopDialogActive_) {
            qWarning() << "[Risk] duplicate forceStop suppressed:" << reason;
            return;
        }
        forceStopDialogActive_ = true;

        // 停止所有套利引擎（QPointer 自动检测已销毁对象）
        for (auto& w : arbWidgets_) {
            if (!w.isNull()) {
                w->stopTradingNow();
            }
        }
        qWarning() << "[Risk] forceStop triggered:" << reason;
        QMessageBox::warning(this, QStringLiteral("风控提示"), reason);
        forceStopDialogActive_ = false;
    }, Qt::QueuedConnection);

    // 风控预警
    connect(riskMgr_, &RiskManager::riskAlert, this, [this](const QString& msg) {
        statusBar()->showMessage(QString::fromUtf8("风控预警: %1").arg(msg), 8000);
    }, Qt::QueuedConnection);

    // 总盈亏定时刷新（与时间定时器共享）
    connect(timer, &QTimer::timeout, this, [this]() {
        double pnl = riskMgr_->totalPnl();
        lblTotalPnl_->setText(
            QString::fromUtf8("总盈亏: %1").arg(pnl, 0, 'f', 2));
        if (pnl >= 0) {
            lblTotalPnl_->setStyleSheet(QStringLiteral("color: red;"));
        } else {
            lblTotalPnl_->setStyleSheet(QStringLiteral("color: green;"));
        }
    });
}

// ============================================================
// 菜单
// ============================================================
void MainWindow::createMenus()
{
    // ---- 系统 ----
    QMenu* sysMenu = menuBar()->addMenu(QStringLiteral("系统(&S)"));

    QAction* actLogin = sysMenu->addAction(QStringLiteral("登录(&L)"));
    connect(actLogin, &QAction::triggered, this, &MainWindow::onLogin);

    sysMenu->addSeparator();

    QAction* actClosePreserve = sysMenu->addAction(QStringLiteral("主动关闭(保留子窗参数)"));
    connect(actClosePreserve, &QAction::triggered, this, &MainWindow::onClosePreserve);

    sysMenu->addSeparator();

    QAction* actExit = sysMenu->addAction(QStringLiteral("退出(&X)"));
    connect(actExit, &QAction::triggered, this, &QWidget::close);

    // ---- 新建 ----
    QMenu* newMenu = menuBar()->addMenu(QStringLiteral("新建(&N)"));

    actNewArbitrage_ = newMenu->addAction(QStringLiteral("新建套利(&N)"));
    actNewArbitrage_->setShortcut(QKeySequence(QStringLiteral("Ctrl+N")));
    connect(actNewArbitrage_, &QAction::triggered,
            this, &MainWindow::onNewArbitrage);

    QAction* actStartAll = newMenu->addAction(QStringLiteral("一键启动全部(&A)"));
    actStartAll->setShortcut(QKeySequence(QStringLiteral("Ctrl+Shift+A")));
    connect(actStartAll, &QAction::triggered, this, &MainWindow::onStartAll);

    // 一键暂停全部
    QAction* actStopAll = newMenu->addAction(QStringLiteral("一键暂停全部(&S)"));
    actStopAll->setShortcut(QKeySequence(QStringLiteral("Ctrl+Shift+S")));
    connect(actStopAll, &QAction::triggered, this, &MainWindow::onStopAll);

    QAction* actCloseAll = newMenu->addAction(QStringLiteral("一键清仓全部(&C)"));
    actCloseAll->setShortcut(QKeySequence(QStringLiteral("Ctrl+Shift+C")));
    connect(actCloseAll, &QAction::triggered, this, &MainWindow::onCloseAllPositions);

    // ---- 帐户 ----
    QMenu* accountMenu = menuBar()->addMenu(QStringLiteral("帐户(&A)"));

    actViewPositions_ = accountMenu->addAction(QStringLiteral("查看持仓"));
    connect(actViewPositions_, &QAction::triggered,
            this, &MainWindow::onViewPositions);

    actRiskSettings_ = accountMenu->addAction(QStringLiteral("风控设置"));
    connect(actRiskSettings_, &QAction::triggered,
            this, &MainWindow::onRiskSettings);

    // ---- 排列 ----
    QMenu* arrangeMenu = menuBar()->addMenu(QStringLiteral("排列(&W)"));

    QAction* actTile = arrangeMenu->addAction(QStringLiteral("平铺(&T)"));
    connect(actTile, &QAction::triggered, this, &MainWindow::onTileWindows);

    QAction* actCascade = arrangeMenu->addAction(QStringLiteral("层叠(&C)"));
    connect(actCascade, &QAction::triggered, this, &MainWindow::onCascadeWindows);

    // ---- 帮助 ----
    QMenu* helpMenu = menuBar()->addMenu(QStringLiteral("帮助(&H)"));

    QAction* actAbout = helpMenu->addAction(QStringLiteral("关于"));
    connect(actAbout, &QAction::triggered, this, &MainWindow::onAbout);
}

// ============================================================
// 状态栏
// ============================================================
void MainWindow::createStatusBar()
{
    lblConnectionStatus_ = new QLabel(QStringLiteral("未连接"), this);
    lblConnectionStatus_->setStyleSheet(QStringLiteral("color: gray;"));

    lblCurrentTime_ = new QLabel(
        QDateTime::currentDateTime().toString(
            QStringLiteral("yyyy-MM-dd HH:mm:ss")),
        this);

    lblEquity_ = new QLabel(QStringLiteral("权益: 0.00  可用: 0.00"), this);
    lblTotalPnl_ = new QLabel(QStringLiteral("总盈亏: 0.00"), this);

    statusBar()->addWidget(lblConnectionStatus_);
    statusBar()->addWidget(lblCurrentTime_);
    statusBar()->addPermanentWidget(lblEquity_);
    statusBar()->addPermanentWidget(lblTotalPnl_);
}

// ============================================================
// 启用/禁用交易相关菜单
// ============================================================
void MainWindow::enableTradingMenus(bool enable)
{
    actNewArbitrage_->setEnabled(enable);
    actViewPositions_->setEnabled(enable);
    actRiskSettings_->setEnabled(enable);
    btnStartAll_->setEnabled(enable);
    btnStopAll_->setEnabled(enable);
    btnCloseAll_->setEnabled(enable);
}

// ============================================================
// 登录
// ============================================================
void MainWindow::onLogin()
{
    QString configPath = loginConfigPath();

    LoginDialog dlg(this);

    // 如果存在已保存的配置，自动填充
    Config savedCfg;
    if (savedCfg.loadFromFile(configPath.toStdString())) {
        dlg.setConfig(savedCfg);
    }

    if (dlg.exec() != QDialog::Accepted) {
        return;
    }

    Config cfg = dlg.getConfig();
    lastLoginConfig_ = cfg;
    hasLastLoginConfig_ = true;

    // 如果勾选了"记住密码"，保存到文件
    if (dlg.isRememberChecked()) {
        cfg.saveToFile(configPath.toStdString());
        lastLoginConfig_ = cfg;
    }

    interactiveLoginAttempt_ = true;
    connectionAttemptInProgress_ = true;
    connected_ = false;
    updateConnectionStatus(QStringLiteral("连接中..."),
                           QStringLiteral("color: orange;"));
    accountTimer_->stop();
    gateway_->connect(cfg);
}

// ============================================================
// 新建套利窗口
// ============================================================
void MainWindow::onNewArbitrage()
{
    createArbitrageWindow();
}

ArbitrageWidget* MainWindow::createArbitrageWindow(const ArbitrageParam* initialParam)
{
    ++arbCounter_;

    auto* widget = new ArbitrageWidget(arbCounter_, gateway_, riskMgr_);
    if (initialParam) {
        ArbitrageParam param = *initialParam;
        param.isRunning = false;
        widget->applyParam(param);
    }

    connect(widget, &ArbitrageWidget::duplicateRequested, this,
            [this, widget]() {
        onDuplicateArbitrage(widget);
    });

    arbWidgets_.push_back(widget);

    QMdiSubWindow* subWindow = mdiArea_->addSubWindow(widget);
    // 关闭子窗口即销毁 widget+engine（arbWidgets_ 是 QPointer，自动置空）；
    // 否则窗口只是隐藏，僵尸引擎继续参与行情与信号处理，越关越卡
    subWindow->setAttribute(Qt::WA_DeleteOnClose);
    widget->show();
    subWindow->adjustSize();
    const QSize subMinSize =
        subWindow->sizeHint().expandedTo(subWindow->minimumSizeHint());
    subWindow->setMinimumSize(subMinSize);
    subWindow->resize(subMinSize);
    return widget;
}

void MainWindow::onDuplicateArbitrage(ArbitrageWidget* source)
{
    if (!source) {
        return;
    }

    ArbitrageParam param = source->collectParam();
    param.isRunning = false;
    createArbitrageWindow(&param);
}

// ============================================================
// 查看持仓
// ============================================================
void MainWindow::onViewPositions()
{
    gateway_->queryPositions();
    QMessageBox::information(this, QStringLiteral("查看持仓"),
                             QStringLiteral("已发送持仓查询请求，请查看各套利窗口。"));
}

// ============================================================
// 风控设置对话框
// ============================================================
void MainWindow::onRiskSettings()
{
    QDialog dlg(this);
    dlg.setWindowTitle(QStringLiteral("风控设置"));
    dlg.setFixedSize(420, 280);

    auto* layout = new QFormLayout(&dlg);

    RiskConfig current = riskMgr_->config();

    auto* spinMaxLoss = new QDoubleSpinBox(&dlg);
    spinMaxLoss->setRange(0.0, 9999999.0);
    spinMaxLoss->setDecimals(2);
    spinMaxLoss->setValue(current.maxTotalLoss);
    spinMaxLoss->setSuffix(QStringLiteral(" 元"));

    auto* spinMaxOrders = new QSpinBox(&dlg);
    spinMaxOrders->setRange(1, 100);
    spinMaxOrders->setValue(current.maxOrdersPerSecond);
    spinMaxOrders->setSuffix(QStringLiteral(" 次/秒"));

    auto* spinMaxCancel = new QSpinBox(&dlg);
    spinMaxCancel->setRange(1, 9999);
    spinMaxCancel->setValue(current.maxCancelCount);

    auto* chkTakeProfit = new QCheckBox(QStringLiteral("启用动态权益止盈清仓"), &dlg);
    chkTakeProfit->setChecked(current.enableTakeProfitClose);

    auto* spinTakeProfitEquity = new QDoubleSpinBox(&dlg);
    spinTakeProfitEquity->setRange(0.0, 9999999999.0);
    spinTakeProfitEquity->setDecimals(2);
    spinTakeProfitEquity->setValue(current.takeProfitEquity);
    spinTakeProfitEquity->setSuffix(QStringLiteral(" 元"));

    auto* editTakeProfitStart = new QTimeEdit(minutesToTime(current.takeProfitStartMinutes), &dlg);
    editTakeProfitStart->setDisplayFormat(QStringLiteral("HH:mm"));
    auto* editTakeProfitEnd = new QTimeEdit(minutesToTime(current.takeProfitEndMinutes), &dlg);
    editTakeProfitEnd->setDisplayFormat(QStringLiteral("HH:mm"));

    layout->addRow(QStringLiteral("最大总亏损:"),           spinMaxLoss);
    layout->addRow(QStringLiteral("每秒最大下单:"),         spinMaxOrders);
    layout->addRow(QStringLiteral("单合约最大撤单次数:"),   spinMaxCancel);
    layout->addRow(QString(), chkTakeProfit);
    layout->addRow(QStringLiteral("止盈动态权益:"),        spinTakeProfitEquity);
    layout->addRow(QStringLiteral("止盈开始时间:"),        editTakeProfitStart);
    layout->addRow(QStringLiteral("止盈结束时间:"),        editTakeProfitEnd);

    auto* buttons = new QDialogButtonBox(
        QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dlg);
    layout->addRow(buttons);

    connect(buttons, &QDialogButtonBox::accepted, &dlg, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, &dlg, &QDialog::reject);

    if (dlg.exec() == QDialog::Accepted) {
        RiskConfig newCfg{};
        newCfg.maxTotalLoss       = spinMaxLoss->value();
        newCfg.maxOrdersPerSecond = spinMaxOrders->value();
        newCfg.maxCancelCount     = spinMaxCancel->value();
        newCfg.enableLimitCheck   = current.enableLimitCheck;
        newCfg.enableTakeProfitClose = chkTakeProfit->isChecked();
        newCfg.takeProfitEquity = spinTakeProfitEquity->value();
        newCfg.takeProfitStartMinutes = timeToMinutes(editTakeProfitStart->time());
        newCfg.takeProfitEndMinutes = timeToMinutes(editTakeProfitEnd->time());
        riskMgr_->updateConfig(newCfg);
        lastLoginConfig_.riskConfig = newCfg;
        if (hasLastLoginConfig_) {
            lastLoginConfig_.saveToFile(loginConfigPath().toStdString());
        }
        takeProfitCloseLatched_ = false;
    }
}

// ============================================================
// 排列
// ============================================================
void MainWindow::onTileWindows()
{
    mdiArea_->tileSubWindows();
}

void MainWindow::onCascadeWindows()
{
    mdiArea_->cascadeSubWindows();
}

// ============================================================
// 关闭事件 -- 退出前停止所有引擎
// ============================================================
void MainWindow::closeEvent(QCloseEvent* event)
{
    qDebug() << "[MainWindow] 收到关闭事件, workspaceRestored =" << workspaceRestored_;

    // 检查是否有正在运行的引擎
    bool hasRunning = false;
    for (auto& w : arbWidgets_) {
        if (!w.isNull() && w->engine() &&
            w->engine()->state() != ArbitrageState::Stopped &&
            w->engine()->state() != ArbitrageState::Idle) {
            hasRunning = true;
            break;
        }
    }

    if (hasRunning) {
        auto ret = QMessageBox::question(
            this, QStringLiteral("确认退出"),
            QStringLiteral("有正在运行的套利策略，退出前将自动停止所有策略并撤单。\n确认退出？"),
            QMessageBox::Yes | QMessageBox::No, QMessageBox::No);
        if (ret != QMessageBox::Yes) {
            event->ignore();
            return;
        }
    }

    // 登录过的会话退出时一律自动保存工作区；
    // 未登录的会话不碰磁盘上已有的 workspace.json
    if (workspaceRestored_) {
        saveWorkspace();
    }

    // 停止所有引擎
    stopAllStrategies(false);

    // 留出时间让 CTP 发送线程把撤单请求发出去
    QThread::msleep(200);

    // 在事件循环退出前断开 CTP，确保回调线程先于 Qt 对象析构结束，
    // 否则退出阶段回调线程可能访问正在析构的对象导致崩溃
    gateway_->disconnect();

    event->accept();
}

// ============================================================
// 一键启动全部
// ============================================================
void MainWindow::onStartAll()
{
    int count = 0;
    for (auto& w : arbWidgets_) {
        if (!w.isNull() && !w->isRunning() && w->canStartTrading()) {
            w->startTradingNow();
            if (w->isRunning()) {
                ++count;
            }
        }
    }
    statusBar()->showMessage(
        QString::fromUtf8("已启动全部 %1 个策略").arg(count), 5000);
}

// ============================================================
// 一键暂停全部
// ============================================================
void MainWindow::onStopAll()
{
    int count = 0;
    for (auto& w : arbWidgets_) {
        if (!w.isNull()) {
            w->stopTradingNow();
            ++count;
        }
    }
    statusBar()->showMessage(
        QString::fromUtf8("已暂停全部 %1 个策略").arg(count), 5000);
}

void MainWindow::onCloseAllPositions()
{
    int count = 0;
    for (auto& w : arbWidgets_) {
        if (!w.isNull()) {
            w->closePositionsNow();
            count++;
        }
    }

    statusBar()->showMessage(
        QString::fromUtf8("已触发全部 %1 个子窗一键清仓，并暂停策略").arg(count),
        6000);
}

void MainWindow::onClosePreserve()
{
    close();
}

// ============================================================
// 关于
// ============================================================
void MainWindow::onAbout()
{
    QMessageBox::about(
        this,
        QStringLiteral("关于"),
        QStringLiteral("期货双腿价差套利系统\n"
                       "版本 1.0\n\n"
                       "基于 CTP 接口 + Qt5\n"
                       "支持 SimNow / 融航 / 杰宜斯"));
}

QString MainWindow::workspacePath() const
{
    return QCoreApplication::applicationDirPath() + "/workspace.json";
}

QString MainWindow::loginConfigPath() const
{
    return QCoreApplication::applicationDirPath() + "/login.json";
}

bool MainWindow::loadSavedLoginConfig(Config* config) const
{
    if (!config) {
        return false;
    }
    return config->loadFromFile(loginConfigPath().toStdString());
}

void MainWindow::updateConnectionStatus(const QString& text, const QString& style)
{
    lblConnectionStatus_->setText(text);
    lblConnectionStatus_->setStyleSheet(style);
}

bool MainWindow::isWithinTimeWindow(int startMinutes, int endMinutes) const
{
    const QTime now = QTime::currentTime();
    const QTime startTime = minutesToTime(startMinutes);
    const QTime endTime = minutesToTime(endMinutes);
    if (startMinutes <= endMinutes) {
        return now >= startTime && now <= endTime;
    }
    return now >= startTime || now <= endTime;
}

bool MainWindow::isWithinLoginWindow() const
{
    return isWithinTimeWindow(8 * 60 + 30, 15 * 60 + 30)
           || isWithinTimeWindow(20 * 60 + 30, 2 * 60 + 30);
}

bool MainWindow::isWithinAutoRunWindow() const
{
    return isWithinTimeWindow(8 * 60 + 30, 15 * 60)
           || isWithinTimeWindow(20 * 60 + 30, 2 * 60 + 30);
}

void MainWindow::attemptAutoLogin(const QString& reason)
{
    const qint64 nowMs = QDateTime::currentMSecsSinceEpoch();
    if (!hasLastLoginConfig_ || connectionAttemptInProgress_ || connected_
        || nowMs < nextAutoConnectAtMs_) {
        return;
    }

    interactiveLoginAttempt_ = false;
    connectionAttemptInProgress_ = true;
    nextAutoConnectAtMs_ = nowMs + 5000;
    updateConnectionStatus(QStringLiteral("自动连接中..."),
                           QStringLiteral("color: orange; font-weight: bold;"));
    statusBar()->showMessage(
        QString::fromUtf8("自动登录/重连: %1").arg(reason), 5000);
    accountTimer_->stop();
    gateway_->connect(lastLoginConfig_);
}

void MainWindow::autoResumeWindowsIfNeeded()
{
    if (!connected_ || !isWithinAutoRunWindow()) {
        return;
    }

    int resumed = 0;
    for (auto& w : arbWidgets_) {
        if (!w.isNull() && w->shouldAutoResume() && !w->isRunning() && w->canStartTrading()) {
            w->startTradingNow();
            if (w->isRunning()) {
                ++resumed;
            }
        }
    }

    if (resumed > 0) {
        statusBar()->showMessage(
            QString::fromUtf8("自动恢复运行 %1 个策略").arg(resumed), 6000);
    }
}

void MainWindow::stopAllStrategies(bool preserveAutoResume)
{
    for (auto& w : arbWidgets_) {
        if (!w.isNull()) {
            w->stopTradingNow(preserveAutoResume);
        }
    }
}

void MainWindow::captureAutoResumeAndSaveWorkspace()
{
    for (auto& w : arbWidgets_) {
        if (!w.isNull()) {
            w->captureAutoResumeState();
        }
    }
    saveWorkspace();
}

void MainWindow::maybeTriggerTakeProfitClose(double equity)
{
    const RiskConfig cfg = riskMgr_->config();
    const bool withinWindow =
        cfg.enableTakeProfitClose
        && cfg.takeProfitEquity > 0.0
        && isWithinTimeWindow(cfg.takeProfitStartMinutes, cfg.takeProfitEndMinutes);

    if (!withinWindow) {
        takeProfitCloseLatched_ = false;
        return;
    }

    if (equity < cfg.takeProfitEquity) {
        return;
    }

    if (takeProfitCloseLatched_) {
        return;
    }

    takeProfitCloseLatched_ = true;
    statusBar()->showMessage(
        QString::fromUtf8("动态权益达到止盈阈值(%1)，已执行一键清仓全部")
            .arg(cfg.takeProfitEquity, 0, 'f', 2),
        8000);
    onCloseAllPositions();
}

void MainWindow::handleAutoTradingSchedule()
{
    const bool inLoginWindow = isWithinLoginWindow();
    const bool inAutoRunWindow = isWithinAutoRunWindow();

    if (!scheduleStateInitialized_) {
        wasInLoginWindow_ = inLoginWindow;
        wasInAutoRunWindow_ = inAutoRunWindow;
        scheduleStateInitialized_ = true;
    }

    if (wasInAutoRunWindow_ && !inAutoRunWindow) {
        captureAutoResumeAndSaveWorkspace();
        stopAllStrategies(true);
        statusBar()->showMessage(QStringLiteral("已到自动运行结束时间，策略已暂停并保存参数"), 8000);
    }

    if (wasInLoginWindow_ && !inLoginWindow) {
        saveWorkspace();
        if (connected_ || connectionAttemptInProgress_) {
            gateway_->disconnect();
        }
        statusBar()->showMessage(QStringLiteral("已到登录结束时间，参数已保存"), 8000);
    }

    if (inLoginWindow && !connected_ && !connectionAttemptInProgress_ && hasLastLoginConfig_) {
        attemptAutoLogin(QStringLiteral("进入交易时段"));
    }

    if (connected_ && inAutoRunWindow) {
        autoResumeWindowsIfNeeded();
    }

    wasInLoginWindow_ = inLoginWindow;
    wasInAutoRunWindow_ = inAutoRunWindow;
}

void MainWindow::saveWorkspace()
{
    QJsonArray windows;
    for (const auto& w : arbWidgets_) {
        if (w.isNull()) {
            continue;
        }

        QJsonObject item = w->exportWorkspaceState();
        if (auto* subWindow = qobject_cast<QMdiSubWindow*>(w->parentWidget())) {
            item[QStringLiteral("x")] = subWindow->x();
            item[QStringLiteral("y")] = subWindow->y();
            item[QStringLiteral("width")] = subWindow->width();
            item[QStringLiteral("height")] = subWindow->height();
        }
        windows.append(item);
    }

    QJsonObject root;
    root[QStringLiteral("savedAt")] =
        QDateTime::currentDateTime().toString(Qt::ISODate);
    root[QStringLiteral("windows")] = windows;

    QFile file(workspacePath());
    if (!file.open(QIODevice::WriteOnly | QIODevice::Text)) {
        qDebug() << "[MainWindow] 保存工作区失败:" << workspacePath();
        return;
    }
    file.write(QJsonDocument(root).toJson(QJsonDocument::Indented));
    file.close();
    qDebug() << "[MainWindow] 工作区已保存:" << workspacePath();
}

void MainWindow::restoreWorkspace()
{
    QFile file(workspacePath());
    if (!file.exists()) {
        return;
    }
    if (!file.open(QIODevice::ReadOnly | QIODevice::Text)) {
        qDebug() << "[MainWindow] 打开工作区失败:" << workspacePath();
        return;
    }

    QJsonParseError parseError;
    QJsonDocument doc = QJsonDocument::fromJson(file.readAll(), &parseError);
    file.close();
    if (parseError.error != QJsonParseError::NoError || !doc.isObject()) {
        qDebug() << "[MainWindow] 工作区解析失败:" << parseError.errorString();
        return;
    }

    const QJsonArray windows = doc.object()[QStringLiteral("windows")].toArray();
    for (const QJsonValue& value : windows) {
        if (!value.isObject()) {
            continue;
        }

        auto* widget = createArbitrageWindow();
        widget->importWorkspaceState(value.toObject());
        if (auto* subWindow = qobject_cast<QMdiSubWindow*>(widget->parentWidget())) {
            const QJsonObject item = value.toObject();
            const int width = item[QStringLiteral("width")].toInt(subWindow->width());
            const int height = item[QStringLiteral("height")].toInt(subWindow->height());
            subWindow->resize(std::max(width, subWindow->minimumWidth()),
                              std::max(height, subWindow->minimumHeight()));
            subWindow->move(item[QStringLiteral("x")].toInt(subWindow->x()),
                            item[QStringLiteral("y")].toInt(subWindow->y()));
        }
    }

    qDebug() << "[MainWindow] 工作区已恢复, 子窗数量:" << windows.size();
}

// ============================================================
// 扫描 strategy_state 目录，恢复崩溃后丢失的策略窗口
// ============================================================
void MainWindow::recoverOrphanStrategies()
{
    const QString stateDir =
        QCoreApplication::applicationDirPath() + QStringLiteral("/strategy_state");
    QDir dir(stateDir);
    if (!dir.exists()) {
        return;
    }

    // 收集当前已激活的 strategyKey
    QSet<QString> activeKeys;
    for (const auto& w : arbWidgets_) {
        if (!w.isNull()) {
            const QString key = w->strategyKey();
            if (!key.isEmpty()) {
                activeKeys.insert(key);
            }
        }
    }

    int recovered = 0;
    const QStringList files = dir.entryList({QStringLiteral("*.json")}, QDir::Files);
    for (const QString& fileName : files) {
        QFile file(dir.filePath(fileName));
        if (!file.open(QIODevice::ReadOnly | QIODevice::Text)) {
            continue;
        }
        QJsonParseError parseErr;
        QJsonDocument doc = QJsonDocument::fromJson(file.readAll(), &parseErr);
        file.close();
        if (parseErr.error != QJsonParseError::NoError || !doc.isObject()) {
            continue;
        }

        const QJsonObject root = doc.object();
        const QString key = root[QStringLiteral("strategyKey")].toString();
        if (key.isEmpty() || activeKeys.contains(key)) {
            continue;  // 已被现有窗口认领
        }
        if (!root[QStringLiteral("hasLocalStrategyState")].toBool(false)) {
            continue;
        }

        const QJsonObject pos = root[QStringLiteral("positionSnapshot")].toObject();
        const bool hasPosition =
            pos[QStringLiteral("longA")].toInt() != 0
            || pos[QStringLiteral("shortA")].toInt() != 0
            || pos[QStringLiteral("longB")].toInt() != 0
            || pos[QStringLiteral("shortB")].toInt() != 0;
        if (!hasPosition) {
            continue;  // 仓位已清零，无需恢复
        }

        // 构造最小 workspace JSON，让 importWorkspaceState 走正常流程
        QJsonObject wsObj;
        wsObj[QStringLiteral("strategyKey")] = key;
        wsObj[QStringLiteral("legA")] = root[QStringLiteral("legA")].toString();
        wsObj[QStringLiteral("legB")] = root[QStringLiteral("legB")].toString();
        wsObj[QStringLiteral("hasLocalStrategyState")] = true;
        wsObj[QStringLiteral("positionSnapshot")] = pos;

        auto* widget = createArbitrageWindow();
        widget->importWorkspaceState(wsObj);
        if (auto* subWindow = qobject_cast<QMdiSubWindow*>(widget->parentWidget())) {
            subWindow->move(30 + recovered * 30, 30 + recovered * 30);
        }
        activeKeys.insert(key);
        ++recovered;

        qDebug() << "[MainWindow] 恢复孤儿策略:" << key
                 << "legA=" << root[QStringLiteral("legA")].toString()
                 << "legB=" << root[QStringLiteral("legB")].toString();
    }

    if (recovered > 0) {
        statusBar()->showMessage(
            QString::fromUtf8("检测到 %1 个崩溃前未保存的策略窗口，已自动恢复")
                .arg(recovered),
            8000);
    }
}
