#pragma once

#include <QMainWindow>
#include <QMdiArea>
#include <QLabel>
#include <QPointer>
#include <QPushButton>
#include <QVector>
#include <QJsonObject>

#include "../common/Config.h"

class ArbitrageWidget;
class CtpGateway;
class RiskManager;
class QTimer;
class QWidget;
struct ArbitrageParam;

// ============================================================
// MainWindow -- MDI 主窗口
// ============================================================
class MainWindow : public QMainWindow {
    Q_OBJECT

public:
    explicit MainWindow(QWidget* parent = nullptr);
    ~MainWindow() override = default;

protected:
    void closeEvent(QCloseEvent* event) override;

private slots:
    void onLogin();
    void onNewArbitrage();
    void onDuplicateArbitrage(ArbitrageWidget* source);
    void onViewPositions();
    void onRiskSettings();
    void onStartAll();
    void onStopAll();
    void onCloseAllPositions();
    void onClosePreserve();
    void onTileWindows();
    void onCascadeWindows();
    void onAbout();

private:
    ArbitrageWidget* createArbitrageWindow(const ArbitrageParam* initialParam = nullptr);
    void createMenus();
    void createStatusBar();
    void enableTradingMenus(bool enable);
    QString loginConfigPath() const;
    QString workspacePath() const;
    bool loadSavedLoginConfig(Config* config) const;
    void updateConnectionStatus(const QString& text, const QString& style);
    bool isWithinTimeWindow(int startMinutes, int endMinutes) const;
    bool isWithinLoginWindow() const;
    bool isWithinAutoRunWindow() const;
    void handleAutoTradingSchedule();
    void attemptAutoLogin(const QString& reason);
    void autoResumeWindowsIfNeeded();
    void stopAllStrategies(bool preserveAutoResume);
    void captureAutoResumeAndSaveWorkspace();
    void maybeTriggerTakeProfitClose(double equity);
    void saveWorkspace();
    void restoreWorkspace();
    void recoverOrphanStrategies();

    QWidget*    centralContainer_;
    QMdiArea*    mdiArea_;
    CtpGateway*  gateway_;
    RiskManager* riskMgr_;

    QVector<QPointer<ArbitrageWidget>> arbWidgets_;
    int arbCounter_ = 0;

    // 状态栏标签
    QLabel* lblConnectionStatus_;
    QLabel* lblCurrentTime_;
    QLabel* lblEquity_;
    QLabel* lblTotalPnl_;
    QPushButton* btnStartAll_;
    QPushButton* btnStopAll_;
    QPushButton* btnCloseAll_;
    QTimer* accountTimer_;

    // 菜单动作（需在登录后启用）
    QAction* actNewArbitrage_;
    QAction* actViewPositions_;
    QAction* actRiskSettings_;
    Config lastLoginConfig_;
    bool hasLastLoginConfig_ = false;
    bool connected_ = false;
    bool connectionAttemptInProgress_ = false;
    bool interactiveLoginAttempt_ = false;
    bool scheduleStateInitialized_ = false;
    bool wasInLoginWindow_ = false;
    bool wasInAutoRunWindow_ = false;
    bool takeProfitCloseLatched_ = false;
    qint64 nextAutoConnectAtMs_ = 0;
    bool workspaceRestored_ = false;
    bool forceStopDialogActive_ = false;
};
