#pragma once

#include "../common/Types.h"
#include "OrderManager.h"

#include <QObject>
#include <QString>

#include <map>
#include <set>
#include <string>

class CtpGateway;
class RiskManager;

// ============================================================
// ArbitrageEngine -- 套利引擎核心（每个套利窗口一个实例）
// 下单流程：先A后B顺序下单
// ============================================================
class ArbitrageEngine : public QObject {
    Q_OBJECT

public:
    ArbitrageEngine(CtpGateway* gateway,
                    RiskManager* riskMgr,
                    QObject* parent = nullptr);
    ~ArbitrageEngine() override;

    // ---- 参数与状态 ----
    void           setParam(const ArbitrageParam& param);
    ArbitrageParam param() const;
    ArbitrageState state() const;
    void setWindowId(int id);

    // ---- 控制 ----
    bool start();
    void stop();
    void closePositionsNow();
    void forceResetAfterDisconnect();

    // ---- 外部回调入口 ----
    void updateTick(const TickData& tick);
    void onOrderUpdate(const OrderInfo& order);
    void onOrderError(int orderRef, const QString& reason);
    void onTradeUpdate(const std::string& instrumentId,
                       char direction, char offsetFlag, double price, int volume,
                       int orderRef);

    // ---- 合约信息 ----
    void setContractA(const ContractInfo& info);
    void setContractB(const ContractInfo& info);

    // 手动设置持仓（关闭软件后重开恢复仓位）
    void setPosition(int longA, int shortA, int longB, int shortB);
    void setPositionSnapshot(const StrategyPositionSnapshot& snapshot);
    StrategyPositionSnapshot positionSnapshot() const;

signals:
    void stateChanged(ArbitrageState state);
    void spreadUpdated(double spread);
    void positionChanged(int longA, int shortA, int longB, int shortB);
    void positionSnapshotChanged(const StrategyPositionSnapshot& snapshot);
    void logMessage(const QString& msg);
    void errorOccurred(const QString& error);

private:
    // ---- 核心逻辑 ----
    void   onTickUpdate();
    double calcSpread() const;
public:
    double evalFormula(const std::string& formula, double a, double b) const;
private:
    double alignPrice(double price, double priceTick) const;

    // ---- 先A后B下单 ----
    void sendLegA(bool sellSpread, bool isOpen);
    void sendLegB();
    void retryLegB();
    double calcLegBPrice() const;
    void checkLegASpreadCondition();

    // ---- 发单 ----
    bool sendLegOrder(const std::string& instrument,
                      char direction, char offset,
                      double price, int volume);

    // ---- 挂单管理 ----
    void checkPendingOrders();
    void onCancelConfirmed(const OrderInfo& cancelledOrder);

    // ---- 平今/平昨判定（返回offset，maxVolume限制为该offset可平的最大手数） ----
    char determineOffsetFlag(const std::string& exchangeId,
                             char direction,
                             const std::string& instrumentId,
                             int& maxVolume) const;

    // ---- 状态切换 ----
    void setState(ArbitrageState newState);

    // ---- 停止收尾 ----
    void finalizeStop();
    void submitManualCloseOrders();
    bool sendTrackedOrder(const OrderRequest& req,
                          int* orderRefOut = nullptr,
                          bool manualCloseOrder = false);
    void sendManualCloseOrdersForLeg(const std::string& instrumentId,
                                     const ContractInfo& contract,
                                     const TickData& tick,
                                     int longPos, int shortPos,
                                     int todayLong, int todayShort);
    void finalizeManualCloseIfDone();
    bool ownsOrderRef(int orderRef) const;
    void emitPositionSignals();
    int currentDirectionPosA(bool sellSpread) const;
    int currentDirectionPosB(bool sellSpread) const;
    bool hasCompleteShortSpreadPosition() const;
    bool hasCompleteLongSpreadPosition() const;
    void scheduleContinuousCycleCheck();
    double calcLegUnrealizedPnl(int longPos, int shortPos,
                                double avgLongPrice, double avgShortPrice,
                                const TickData& tick,
                                const ContractInfo& contract) const;
    double currentTotalPnl() const;
    void syncRiskPnl();
    void seedMissingCostBasis();
    void emitLogMessage(const QString& msg);
    void emitErrorMessage(const QString& error);

    // ---- 撤单等待原因 ----
    enum class CancelReason {
        None,
        Timeout,        // A腿超时撤单
        SpreadInvalid,  // A腿价差不满足撤单
        LegBRetry,      // B腿撤单准备重报
        Stop,           // 停止引擎，等待撤单确认
    };

    // ---- 引擎状态 ----
    ArbitrageState state_ = ArbitrageState::Idle;
    ArbitrageParam param_;
    int windowId_ = 0;

    // ---- 行情 ----
    TickData tickA_;
    TickData tickB_;
    bool     hasTickA_ = false;
    bool     hasTickB_ = false;
    qint64   lastTickTimeA_ = 0;  // 最近A腿tick时间戳(ms)，用于开盘保护
    qint64   lastTickTimeB_ = 0;

    // ---- 持仓跟踪 ----
    int posLongA_    = 0;
    int posShortA_   = 0;
    int posLongB_    = 0;
    int posShortB_   = 0;
    int todayLongA_  = 0;   // 今仓，用于平今/平昨判断
    int todayShortA_ = 0;
    int todayLongB_  = 0;
    int todayShortB_ = 0;
    double avgLongPriceA_ = 0.0;
    double avgShortPriceA_ = 0.0;
    double avgLongPriceB_ = 0.0;
    double avgShortPriceB_ = 0.0;
    double realizedPnl_ = 0.0;

    // ---- 轮次跟踪 ----
    int completedOpenRounds_ = 0;

    // ---- 撤单等待状态 ----
    CancelReason cancelReason_ = CancelReason::None;

    // ---- 先A后B流程状态 ----
    bool   isOpenAction_     = true;   // 当前是开仓还是平仓
    bool   sellSpread_       = true;   // 当前是做空价差还是做多价差
    int    legBRetryCount_   = 0;      // B腿已重报次数
    char   legBDirection_    = '0';    // B腿方向 '0'=买 '1'=卖
    char   legBOffset_       = '0';    // B腿开平标志
    int    legBVolume_       = 0;      // B腿目标手数
    int    legAFilledVolume_ = 0;      // A腿实际成交量（用于部分成交时发B腿）
    bool   manualCloseRequested_ = false;
    bool   manualCloseInProgress_ = false;
    std::set<int> manualCloseOrderRefs_;
    std::set<int> manualCloseFallbackHandledRefs_;
    std::set<int> legFallbackHandledRefs_;  // A/B腿平今↔平昨 fallback 去重（CTP双回调）

    // ---- 当前批次的挂单跟踪 ----
    struct PendingLeg {
        int         orderRef = 0;
        std::string instrumentId;
        char        direction = '0';
        char        offset    = '0';
        int         volume    = 0;
        bool        filled    = false;
        bool        cancelled = false;
    };
    PendingLeg pendingLegA_;
    PendingLeg pendingLegB_;
    bool       hasPendingLegA_ = false;
    bool       hasPendingLegB_ = false;
    bool       continuousCycleCheckScheduled_ = false;

    // ---- 合约信息 ----
    ContractInfo contractA_;
    ContractInfo contractB_;

    // ---- 订单管理 ----
    OrderManager orderMgr_;

    // ---- 依赖 ----
    CtpGateway*  gateway_;
    RiskManager* riskMgr_;
    std::string pnlKey_;
};
