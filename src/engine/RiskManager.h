#pragma once

#include "../common/Types.h"

#include <QObject>
#include <QString>
#include <QDateTime>

#include <deque>
#include <map>
#include <mutex>
#include <string>

// ============================================================
// RiskManager -- 全局风控管理器（所有套利引擎共享）
// ============================================================
class RiskManager : public QObject {
    Q_OBJECT

public:
    explicit RiskManager(const RiskConfig& config, QObject* parent = nullptr);

    // ---- 涨跌停检查 ----
    // direction: '0'=买, '1'=卖
    // 买入时：askPrice1 >= upperLimit 或 askPrice1 <= 0 -> 涨停，不能买
    // 卖出时：bidPrice1 <= lowerLimit 或 bidPrice1 <= 0 -> 跌停，不能卖
    bool isAtLimitPrice(const TickData& tick, char direction) const;

    // ---- 总亏损管理 ----
    void   addPnl(double pnl);
    void   setStrategyPnl(const std::string& strategyId, double pnl);
    void   removeStrategyPnl(const std::string& strategyId);
    double totalPnl() const;
    bool   isTotalLossExceeded() const;

    // ---- 下单频率限制（滑动窗口1秒内） ----
    void recordOrderSent();
    bool isOrderFrequencyExceeded() const;

    // ---- 撤单次数限制 ----
    void recordCancel(const std::string& instrumentId);
    bool isCancelExceeded(const std::string& instrumentId) const;

    // ---- 每日重置 ----
    void resetDaily();

    // ---- 配置热更新 ----
    void updateConfig(const RiskConfig& config);

    // ---- 当前配置访问 ----
    RiskConfig config() const;

signals:
    void riskAlert(const QString& message);
    void forceStop(const QString& reason);

private:
    RiskConfig config_;
    double     totalPnl_ = 0.0;
    bool       totalLossStopLatched_ = false;

    // 滑动窗口：记录最近下单时间戳（毫秒）
    std::deque<int64_t> recentOrderTimes_;

    // 每合约撤单计数
    std::map<std::string, int> cancelCounts_;
    std::map<std::string, double> strategyPnls_;

    mutable std::mutex mutex_;
};
