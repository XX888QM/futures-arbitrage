#pragma once

#include "../common/Types.h"

#include <QWidget>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QLabel>
#include <QLineEdit>
#include <QJsonObject>
#include <QPushButton>
#include <QSpinBox>
#include <QString>

class ArbitrageEngine;
class CtpGateway;
class QCloseEvent;
class RiskManager;

// ============================================================
// ArbitrageWidget -- 套利子窗口（MDI 子窗体）
// ============================================================
class ArbitrageWidget : public QWidget {
    Q_OBJECT

public:
    ArbitrageWidget(int id,
                    CtpGateway*  gateway,
                    RiskManager* riskMgr,
                    QWidget*     parent = nullptr);
    ~ArbitrageWidget() override;

    /// 从界面控件收集参数到 ArbitrageParam
    ArbitrageParam collectParam() const;

    /// 用 ArbitrageParam 设置界面控件值
    void applyParam(const ArbitrageParam& param);

    /// 返回套利引擎指针（外部连接信号用）
    ArbitrageEngine* engine() const { return engine_; }
    bool isRunning() const { return running_; }
    QString strategyKey() const { return strategyKey_; }
    bool canStartTrading() const;
    bool shouldAutoResume() const { return pendingAutoResume_; }
    void captureAutoResumeState();
    void startTradingNow();
    void stopTradingNow(bool preserveAutoResume = false);
    void closePositionsNow();
    void forceResetAfterDisconnect();
    QJsonObject exportWorkspaceState() const;
    void importWorkspaceState(const QJsonObject& obj);

signals:
    void duplicateRequested();

protected:
    void closeEvent(QCloseEvent* event) override;

private slots:
    void onStartStop();
    void onRefresh();
    void onCloseNow();
    void onDuplicate();
    void onSaveParam();
    void onLoadParam();
    void onSpreadUpdate(double spread);
    void onStateChanged(ArbitrageState state);
    void onPositionChanged(int longA, int shortA, int longB, int shortB);

private:
    void setupUi();
    void connectSignals();
    void prepareEngineFromUi();
    void startTrading();
    void stopTrading(bool clearAutoResume = true);
    void updateStartStopButton(bool running);
    void setStrategyKey(const QString& preferredKey);
    QString strategyStatePath() const;
    StrategyPositionSnapshot snapshotFromUi() const;
    void applySnapshotToUi(const StrategyPositionSnapshot& snapshot);
    void persistStrategyState() const;
    bool restoreStrategyState();
    void normalizeSnapshotForTradingDay(StrategyPositionSnapshot& snapshot);

    int               id_;
    ArbitrageEngine*  engine_;
    CtpGateway*       gateway_;
    bool              running_ = false;

    // === A 腿 ===
    QComboBox* comboLegA_;
    QLabel*    lblAskA_;
    QLabel*    lblBidA_;
    QSpinBox*  spinLongA_;
    QSpinBox*  spinShortA_;

    // === B 腿 ===
    QComboBox* comboLegB_;
    QLabel*    lblAskB_;
    QLabel*    lblBidB_;
    QSpinBox*  spinLongB_;
    QSpinBox*  spinShortB_;

    // === 手数配比 ===
    QSpinBox* spinTotalA_;
    QSpinBox* spinBatchA_;
    QSpinBox* spinRatioA_;
    QSpinBox* spinRatioB_;
    QSpinBox* spinTotalB_;
    QSpinBox* spinBatchB_;

    // === 价差 ===
    QLineEdit* editSpreadFormula_;  // 可编辑公式，如 "A-B", "A-2*B"
    QLabel* lblSpreadSell_;     // 做空那行的当前价差
    QLabel* lblSpreadBuy_;      // 做多那行的当前价差

    // === 触发条件 ===
    QDoubleSpinBox* spinSellOpen_;
    QDoubleSpinBox* spinBuyClose_;
    QDoubleSpinBox* spinBuyOpen_;
    QDoubleSpinBox* spinSellClose_;

    // === 控制 ===
    QDoubleSpinBox* spinCancelTimeout_;
    QDoubleSpinBox* spinLegBPremium_;
    QSpinBox*       spinLegBMaxRetry_;
    QPushButton*    btnStartStop_;
    QPushButton*    btnRefresh_;
    QPushButton*    btnCloseNow_;
    QPushButton*    btnDuplicate_;
    QPushButton*    btnSave_;
    QPushButton*    btnLoad_;

    // 实时价格缓存（用于不开启交易也能计算价差）
    double bidPriceA_ = 0.0;
    double askPriceA_ = 0.0;
    double bidPriceB_ = 0.0;
    double askPriceB_ = 0.0;
    double lastPriceA_ = 0.0;
    double lastPriceB_ = 0.0;
    QString strategyKey_;
    StrategyPositionSnapshot localSnapshot_;
    bool hasLocalStrategyState_ = false;
    bool allowAccountPositionSync_ = true;
    bool restartPending_ = false;
    bool pendingAutoResume_ = false;
    bool errorDialogActive_ = false;
    QString previewLegA_;
    QString previewLegB_;
};
