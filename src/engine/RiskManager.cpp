#include "RiskManager.h"

#include <algorithm>

// ============================================================
// 构造
// ============================================================
RiskManager::RiskManager(const RiskConfig& config, QObject* parent)
    : QObject(parent)
    , config_(config)
{
}

// ============================================================
// 涨跌停检查
// ============================================================
bool RiskManager::isAtLimitPrice(const TickData& tick, char direction) const
{
    std::lock_guard<std::mutex> lock(mutex_);
    if (!config_.enableLimitCheck) {
        return false;
    }

    if (direction == '0') {
        // 买入 -> 检查是否涨停
        // 卖一价 <= 0（无卖盘）或 涨停价有效且卖一价>=涨停价
        if (tick.askPrice1 <= 0.0 ||
            (tick.upperLimit > 0.0 && tick.askPrice1 >= tick.upperLimit)) {
            return true;
        }
    } else {
        // 卖出 -> 检查是否跌停
        // 买一价 <= 0（无买盘）或 跌停价有效且买一价<=跌停价
        if (tick.bidPrice1 <= 0.0 ||
            (tick.lowerLimit > 0.0 && tick.bidPrice1 <= tick.lowerLimit)) {
            return true;
        }
    }

    return false;
}

// ============================================================
// 总亏损管理
// ============================================================
void RiskManager::addPnl(double pnl)
{
    bool shouldStop = false;
    QString reason;
    double total = 0.0;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        totalPnl_ += pnl;
        total = totalPnl_;
        for (const auto& [key, value] : strategyPnls_) {
            total += value;
        }
        if (total < -config_.maxTotalLoss && !totalLossStopLatched_) {
            shouldStop = true;
            totalLossStopLatched_ = true;
            reason = QString::fromUtf8("总亏损 %1 超过上限 -%2，已暂停策略，请视情况执行一键清仓")
                         .arg(total, 0, 'f', 2)
                         .arg(config_.maxTotalLoss, 0, 'f', 2);
        } else if (total >= -config_.maxTotalLoss) {
            totalLossStopLatched_ = false;
        }
    }
    if (shouldStop) {
        emit forceStop(reason);
    }
}

void RiskManager::setStrategyPnl(const std::string& strategyId, double pnl)
{
    bool shouldStop = false;
    QString reason;
    double total = 0.0;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        strategyPnls_[strategyId] = pnl;
        total = totalPnl_;
        for (const auto& [key, value] : strategyPnls_) {
            total += value;
        }
        if (total < -config_.maxTotalLoss && !totalLossStopLatched_) {
            shouldStop = true;
            totalLossStopLatched_ = true;
            reason = QString::fromUtf8("总亏损 %1 超过上限 -%2，已暂停策略，请视情况执行一键清仓")
                         .arg(total, 0, 'f', 2)
                         .arg(config_.maxTotalLoss, 0, 'f', 2);
        } else if (total >= -config_.maxTotalLoss) {
            totalLossStopLatched_ = false;
        }
    }
    if (shouldStop) {
        emit forceStop(reason);
    }
}

void RiskManager::removeStrategyPnl(const std::string& strategyId)
{
    std::lock_guard<std::mutex> lock(mutex_);
    strategyPnls_.erase(strategyId);
    double total = totalPnl_;
    for (const auto& [key, value] : strategyPnls_) {
        total += value;
    }
    if (total >= -config_.maxTotalLoss) {
        totalLossStopLatched_ = false;
    }
}

double RiskManager::totalPnl() const
{
    std::lock_guard<std::mutex> lock(mutex_);
    double total = totalPnl_;
    for (const auto& [key, value] : strategyPnls_) {
        total += value;
    }
    return total;
}

bool RiskManager::isTotalLossExceeded() const
{
    std::lock_guard<std::mutex> lock(mutex_);
    double total = totalPnl_;
    for (const auto& [key, value] : strategyPnls_) {
        total += value;
    }
    return total < -config_.maxTotalLoss;
}

// ============================================================
// 下单频率限制（滑动窗口1秒）
// ============================================================
void RiskManager::recordOrderSent()
{
    std::lock_guard<std::mutex> lock(mutex_);
    int64_t now = QDateTime::currentMSecsSinceEpoch();
    recentOrderTimes_.push_back(now);

    // 清理超过1秒的记录
    int64_t cutoff = now - 1000;
    while (!recentOrderTimes_.empty() && recentOrderTimes_.front() < cutoff) {
        recentOrderTimes_.pop_front();
    }
}

bool RiskManager::isOrderFrequencyExceeded() const
{
    std::lock_guard<std::mutex> lock(mutex_);
    int64_t now = QDateTime::currentMSecsSinceEpoch();
    int64_t cutoff = now - 1000;

    // 统计1秒窗口内的订单数
    int count = 0;
    for (auto it = recentOrderTimes_.rbegin(); it != recentOrderTimes_.rend(); ++it) {
        if (*it >= cutoff) {
            ++count;
        } else {
            break;
        }
    }

    return count >= config_.maxOrdersPerSecond;
}

// ============================================================
// 撤单次数限制
// ============================================================
void RiskManager::recordCancel(const std::string& instrumentId)
{
    bool shouldAlert = false;
    QString msg;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        cancelCounts_[instrumentId]++;
        int current = cancelCounts_[instrumentId];
        if (current >= config_.maxCancelCount) {
            shouldAlert = true;
            msg = QString::fromUtf8("合约 %1 撤单次数 %2 达到上限 %3")
                      .arg(QString::fromStdString(instrumentId))
                      .arg(current)
                      .arg(config_.maxCancelCount);
        }
    }
    if (shouldAlert) {
        emit riskAlert(msg);
    }
}

bool RiskManager::isCancelExceeded(const std::string& instrumentId) const
{
    std::lock_guard<std::mutex> lock(mutex_);
    auto it = cancelCounts_.find(instrumentId);
    if (it == cancelCounts_.end()) {
        return false;
    }
    return it->second >= config_.maxCancelCount;
}

// ============================================================
// 每日重置
// ============================================================
void RiskManager::resetDaily()
{
    std::lock_guard<std::mutex> lock(mutex_);
    totalPnl_ = 0.0;
    totalLossStopLatched_ = false;
    recentOrderTimes_.clear();
    cancelCounts_.clear();
    strategyPnls_.clear();
}

// ============================================================
// 配置热更新
// ============================================================
void RiskManager::updateConfig(const RiskConfig& config)
{
    std::lock_guard<std::mutex> lock(mutex_);
    config_ = config;
    double total = totalPnl_;
    for (const auto& [key, value] : strategyPnls_) {
        total += value;
    }
    totalLossStopLatched_ = (total < -config_.maxTotalLoss);
}

// ============================================================
// 当前配置访问
// ============================================================
RiskConfig RiskManager::config() const
{
    std::lock_guard<std::mutex> lock(mutex_);
    return config_;
}
