#include "ArbitrageEngine.h"
#include "RiskManager.h"
#include "../gateway/CtpGateway.h"

#include <QDateTime>
#include <QDebug>
#include <QTimer>
#include <cfloat>
#include <climits>
#include <cmath>
#include <algorithm>

namespace {

bool isUsablePrice(double price)
{
    return std::isfinite(price) && price > 0.0 && price < DBL_MAX * 0.9;
}

double selectBookOrLastPrice(double bookPrice, double lastPrice)
{
    if (isUsablePrice(bookPrice)) {
        return bookPrice;
    }
    return isUsablePrice(lastPrice) ? lastPrice : 0.0;
}

QString prefixWindowMessage(int windowId, const QString& message)
{
    return QString::fromUtf8("[窗口%1] %2").arg(windowId).arg(message);
}

} // namespace

// ============================================================
// 构造
// ============================================================
ArbitrageEngine::ArbitrageEngine(CtpGateway* gateway,
                                 RiskManager* riskMgr,
                                 QObject* parent)
    : QObject(parent)
    , gateway_(gateway)
    , riskMgr_(riskMgr)
    , pnlKey_(QStringLiteral("engine_%1")
                  .arg(QString::number(reinterpret_cast<quintptr>(this), 16))
                  .toStdString())
{
}

// ============================================================
// 析构 -- 退订行情
// ============================================================
ArbitrageEngine::~ArbitrageEngine()
{
    if (riskMgr_) {
        riskMgr_->removeStrategyPnl(pnlKey_);
    }

    if (!param_.legA.empty()) {
        gateway_->unsubscribe(param_.legA);
    }
    if (!param_.legB.empty()) {
        gateway_->unsubscribe(param_.legB);
    }
}

// ============================================================
// 参数设置 -- 保存参数并订阅行情
// ============================================================
void ArbitrageEngine::setParam(const ArbitrageParam& param)
{
    const std::string oldLegA = param_.legA;
    const std::string oldLegB = param_.legB;

    // 取消旧的行情订阅
    if (!oldLegA.empty() && oldLegA != param.legA) {
        gateway_->unsubscribe(oldLegA);
    }
    if (!oldLegB.empty() && oldLegB != param.legB) {
        gateway_->unsubscribe(oldLegB);
    }

    param_ = param;

    // 订阅新的行情
    if (!param_.legA.empty() && param_.legA != oldLegA) {
        gateway_->subscribe(param_.legA);
    }
    if (!param_.legB.empty() && param_.legB != oldLegB) {
        gateway_->subscribe(param_.legB);
    }

    emitLogMessage(QString::fromUtf8("参数已更新: A=%1 B=%2")
                        .arg(QString::fromStdString(param_.legA))
                        .arg(QString::fromStdString(param_.legB)));
}

ArbitrageParam ArbitrageEngine::param() const
{
    return param_;
}

ArbitrageState ArbitrageEngine::state() const
{
    return state_;
}

void ArbitrageEngine::setWindowId(int id)
{
    windowId_ = id;
}

void ArbitrageEngine::emitLogMessage(const QString& msg)
{
    emit logMessage(prefixWindowMessage(windowId_, msg));
}

void ArbitrageEngine::emitErrorMessage(const QString& error)
{
    emit errorOccurred(prefixWindowMessage(windowId_, error));
}

// ============================================================
// 控制 -- 启动
// ============================================================
bool ArbitrageEngine::start()
{
    // 防止重复启动
    if (param_.isRunning) {
        emitLogMessage(QString::fromUtf8("引擎已在运行，忽略重复启动"));
        return false;
    }
    if (state_ == ArbitrageState::Stopping || manualCloseInProgress_) {
        emitLogMessage(QString::fromUtf8("引擎尚未完全停止，暂不能启动"));
        return false;
    }

    // 检查参数完整性
    if (param_.legA.empty() || param_.legB.empty()) {
        emitErrorMessage(QString::fromUtf8("A腿或B腿合约未设置"));
        return false;
    }
    if (param_.totalHandsA <= 0 || param_.totalHandsB <= 0) {
        emitErrorMessage(QString::fromUtf8("总手数必须大于0"));
        return false;
    }
    if (param_.batchA <= 0 || param_.batchB <= 0) {
        emitErrorMessage(QString::fromUtf8("单次手数必须大于0"));
        return false;
    }
    // A/B 腿单次手数不能低于对应合约的最小报单量
    if (contractA_.minOrderVolume > 1 && param_.batchA < contractA_.minOrderVolume) {
        emitErrorMessage(QString::fromUtf8("A腿单次手数(%1)小于合约最小报单量(%2)")
                             .arg(param_.batchA).arg(contractA_.minOrderVolume));
        return false;
    }
    if (contractB_.minOrderVolume > 1 && param_.batchB < contractB_.minOrderVolume) {
        emitErrorMessage(QString::fromUtf8("B腿单次手数(%1)小于合约最小报单量(%2)")
                             .arg(param_.batchB).arg(contractB_.minOrderVolume));
        return false;
    }
    // 部分成交风险提醒：A腿 1 手对应的B腿手数如果小于B腿最小报单量，部分成交必然导致单腿
    if (contractB_.minOrderVolume > 1 && param_.batchA > 0) {
        int minBFromOneA = param_.batchB / param_.batchA; // A腿仅成交1手时的B腿手数
        if (minBFromOneA < contractB_.minOrderVolume) {
            emitErrorMessage(QString::fromUtf8(
                "部分成交风险：A腿部分成交时，B腿手数可能低于最小报单量(%1)。"
                "建议调整A/B单次手数配比，确保最小成交单位≥%1手")
                    .arg(contractB_.minOrderVolume));
            return false;
        }
    }

    // 参数合理性校验（非零条件之间的关系）
    bool hasSellOpen = (param_.sellOpenPrice != 0.0);
    bool hasBuyOpen  = (param_.buyOpenPrice != 0.0);
    bool hasBuyClose = (param_.buyClosePrice != 0.0);
    bool hasSellClose = (param_.sellClosePrice != 0.0);
    // 卖开 > 买开（做空价高于做多价）
    if (hasSellOpen && hasBuyOpen && param_.sellOpenPrice <= param_.buyOpenPrice) {
        emitErrorMessage(QString::fromUtf8("参数错误：卖开价必须大于买开价"));
        return false;
    }
    // 买开 < 卖平（做多开仓价应低于做多平仓价）
    if (hasBuyOpen && hasSellClose && param_.buyOpenPrice >= param_.sellClosePrice) {
        emitErrorMessage(QString::fromUtf8("参数错误：买开价必须小于卖平价"));
        return false;
    }
    // 卖开 > 买平（做空开仓价应高于做空平仓价）
    if (hasSellOpen && hasBuyClose && param_.sellOpenPrice <= param_.buyClosePrice) {
        emitErrorMessage(QString::fromUtf8("参数错误：卖开价必须大于买平价"));
        return false;
    }

    param_.isRunning = true;
    cancelReason_ = CancelReason::None;

    // 如果有持仓，直接进入Holding状态等待平仓
    if (posLongA_ > 0 || posShortA_ > 0 ||
        posLongB_ > 0 || posShortB_ > 0) {
        setState(ArbitrageState::Holding);
        emitLogMessage(QString::fromUtf8("套利引擎已启动(有持仓): %1 - %2")
                            .arg(QString::fromStdString(param_.legA))
                            .arg(QString::fromStdString(param_.legB)));
    } else {
        setState(ArbitrageState::Idle);
        emitLogMessage(QString::fromUtf8("套利引擎已启动: %1 - %2")
                            .arg(QString::fromStdString(param_.legA))
                            .arg(QString::fromStdString(param_.legB)));
    }
    return true;
}

// ============================================================
// 控制 -- 停止
// ============================================================
void ArbitrageEngine::stop()
{
    if (state_ == ArbitrageState::Stopping) {
        emitLogMessage(QString::fromUtf8("引擎正在停止，忽略重复停止"));
        return;
    }

    param_.isRunning = false;

    // 撤销所有挂单
    auto pendingOrders = orderMgr_.getPendingOrders();

    if (pendingOrders.empty()) {
        // 无挂单，直接完成停止
        finalizeStop();
        return;
    }

    // 有挂单，发送撤单请求并等待确认
    for (const auto& order : pendingOrders) {
        gateway_->cancelOrder(
            contractA_.instrumentId == order.instrumentId
                ? contractA_.exchangeId
                : contractB_.exchangeId,
            order.orderSysId);
        riskMgr_->recordCancel(order.instrumentId);
    }

    cancelReason_ = CancelReason::Stop;
    setState(ArbitrageState::Stopping);
    emitLogMessage(QString::fromUtf8("套利引擎正在停止，等待撤单确认..."));
}

void ArbitrageEngine::closePositionsNow()
{
    manualCloseRequested_ = true;
    manualCloseInProgress_ = false;
    manualCloseOrderRefs_.clear();
    manualCloseFallbackHandledRefs_.clear();
    stop();
}

void ArbitrageEngine::forceResetAfterDisconnect()
{
    param_.isRunning = false;
    completedOpenRounds_ = 0;
    cancelReason_ = CancelReason::None;

    hasPendingLegA_ = false;
    hasPendingLegB_ = false;
    pendingLegA_ = PendingLeg{};
    pendingLegB_ = PendingLeg{};

    legBRetryCount_ = 0;
    legBDirection_ = '0';
    legBOffset_ = '0';
    legBVolume_ = 0;
    legAFilledVolume_ = 0;

    manualCloseRequested_ = false;
    manualCloseInProgress_ = false;
    manualCloseOrderRefs_.clear();
    manualCloseFallbackHandledRefs_.clear();
    legFallbackHandledRefs_.clear();
    continuousCycleCheckScheduled_ = false;

    orderMgr_.clear();

    if (state_ != ArbitrageState::Stopped) {
        setState(ArbitrageState::Stopped);
        emitLogMessage(QString::fromUtf8("连接已断开，挂起状态已强制重置为停止"));
    }
}

// ============================================================
// 停止收尾 -- 撤单确认后清理
// ============================================================
void ArbitrageEngine::finalizeStop()
{
    completedOpenRounds_ = 0;
    hasPendingLegA_ = false;
    hasPendingLegB_ = false;
    cancelReason_ = CancelReason::None;
    legBRetryCount_ = 0;
    legBVolume_ = 0;
    legAFilledVolume_ = 0;

    if (manualCloseRequested_) {
        submitManualCloseOrders();
        return;
    }

    manualCloseOrderRefs_.clear();
    manualCloseFallbackHandledRefs_.clear();
    setState(ArbitrageState::Stopped);
    emitLogMessage(QString::fromUtf8("套利引擎已停止"));
}

void ArbitrageEngine::submitManualCloseOrders()
{
    manualCloseRequested_ = false;
    manualCloseInProgress_ = true;
    manualCloseOrderRefs_.clear();
    manualCloseFallbackHandledRefs_.clear();

    setState(ArbitrageState::Closing);
    emitLogMessage(QString::fromUtf8("策略已暂停，开始一键清仓"));

    sendManualCloseOrdersForLeg(param_.legA, contractA_, tickA_,
                                posLongA_, posShortA_,
                                todayLongA_, todayShortA_);
    sendManualCloseOrdersForLeg(param_.legB, contractB_, tickB_,
                                posLongB_, posShortB_,
                                todayLongB_, todayShortB_);

    finalizeManualCloseIfDone();
}

bool ArbitrageEngine::sendTrackedOrder(const OrderRequest& req,
                                       int* orderRefOut,
                                       bool manualCloseOrder)
{
    int orderRef = gateway_->sendOrder(req);
    if (orderRef <= 0) {
        return false;
    }

    OrderRequest tracked = req;
    tracked.orderRef = orderRef;
    orderMgr_.addOrder(orderRef, tracked);
    riskMgr_->recordOrderSent();
    if (manualCloseOrder) {
        manualCloseOrderRefs_.insert(orderRef);
    }
    if (orderRefOut) {
        *orderRefOut = orderRef;
    }
    return true;
}

void ArbitrageEngine::sendManualCloseOrdersForLeg(const std::string& instrumentId,
                                                  const ContractInfo& contract,
                                                  const TickData& tick,
                                                  int longPos, int shortPos,
                                                  int todayLong, int todayShort)
{
    auto priceForDirection = [&](char direction) -> double {
        double rawPrice = 0.0;
        if (direction == '0') {
            rawPrice = selectBookOrLastPrice(tick.askPrice1, tick.lastPrice);
        } else {
            rawPrice = selectBookOrLastPrice(tick.bidPrice1, tick.lastPrice);
        }
        if (rawPrice <= 0.0) {
            return 0.0;
        }
        return alignPrice(rawPrice, contract.priceTick);
    };

    auto sendChunk = [&](char direction, char offset, int volume) {
        if (volume <= 0) {
            return;
        }

        double price = priceForDirection(direction);
        if (price <= 0.0) {
            emitErrorMessage(QString::fromUtf8("一键清仓失败: %1 无有效行情，无法发平仓单")
                                   .arg(QString::fromStdString(instrumentId)));
            return;
        }

        OrderRequest req;
        req.instrumentId = instrumentId;
        req.direction = direction;
        req.offsetFlag = offset;
        req.price = price;
        req.volume = volume;

        if (!sendTrackedOrder(req, nullptr, true)) {
            emitErrorMessage(QString::fromUtf8("一键清仓报单失败: %1")
                                   .arg(QString::fromStdString(instrumentId)));
        }
    };

    bool splitCloseToday =
        contract.exchangeId == "SHFE" || contract.exchangeId == "INE";

    if (shortPos > 0) {
        if (!splitCloseToday) {
            sendChunk('0', '1', shortPos);
        } else {
            int yesterdayShort = std::max(0, shortPos - todayShort);
            if (yesterdayShort > 0) {
                sendChunk('0', '1', yesterdayShort);
            }
            if (todayShort > 0) {
                sendChunk('0', '3', std::min(shortPos, todayShort));
            }
        }
    }

    if (longPos > 0) {
        if (!splitCloseToday) {
            sendChunk('1', '1', longPos);
        } else {
            int yesterdayLong = std::max(0, longPos - todayLong);
            if (yesterdayLong > 0) {
                sendChunk('1', '1', yesterdayLong);
            }
            if (todayLong > 0) {
                sendChunk('1', '3', std::min(longPos, todayLong));
            }
        }
    }
}

void ArbitrageEngine::finalizeManualCloseIfDone()
{
    if (!manualCloseInProgress_) {
        return;
    }

    if (orderMgr_.hasPendingOrders()) {
        return;
    }

    manualCloseInProgress_ = false;
    manualCloseOrderRefs_.clear();
    manualCloseFallbackHandledRefs_.clear();

    if (posLongA_ == 0 && posShortA_ == 0 &&
        posLongB_ == 0 && posShortB_ == 0) {
        completedOpenRounds_ = 0;
        setState(ArbitrageState::Stopped);
        emitLogMessage(QString::fromUtf8("一键清仓完成，策略已暂停"));
    } else {
        setState(ArbitrageState::Stopped);
        emitErrorMessage(QString::fromUtf8("一键清仓结束，但仍有残余持仓，请人工检查"));
    }
}

// ============================================================
// 合约信息设置
// ============================================================
void ArbitrageEngine::setContractA(const ContractInfo& info)
{
    contractA_ = info;
}

void ArbitrageEngine::setContractB(const ContractInfo& info)
{
    contractB_ = info;
}

void ArbitrageEngine::setPosition(int longA, int shortA, int longB, int shortB)
{
    StrategyPositionSnapshot snapshot;
    snapshot.longA = longA;
    snapshot.shortA = shortA;
    snapshot.longB = longB;
    snapshot.shortB = shortB;
    setPositionSnapshot(snapshot);
}

void ArbitrageEngine::setPositionSnapshot(
    const StrategyPositionSnapshot& snapshot)
{
    StrategyPositionSnapshot normalized = snapshot;
    const QString currentTradingDay = gateway_->currentTradingDay().trimmed();
    const QString snapshotTradingDay =
        QString::fromStdString(snapshot.tradingDay).trimmed();
    if (!currentTradingDay.isEmpty()
        && (snapshotTradingDay.isEmpty()
            || snapshotTradingDay != currentTradingDay)) {
        normalized.todayLongA = 0;
        normalized.todayShortA = 0;
        normalized.todayLongB = 0;
        normalized.todayShortB = 0;
        normalized.tradingDay = currentTradingDay.toStdString();
    }

    posLongA_ = normalized.longA;
    posShortA_ = normalized.shortA;
    posLongB_ = normalized.longB;
    posShortB_ = normalized.shortB;
    todayLongA_ = normalized.todayLongA;
    todayShortA_ = normalized.todayShortA;
    todayLongB_ = normalized.todayLongB;
    todayShortB_ = normalized.todayShortB;
    avgLongPriceA_ = normalized.avgLongPriceA;
    avgShortPriceA_ = normalized.avgShortPriceA;
    avgLongPriceB_ = normalized.avgLongPriceB;
    avgShortPriceB_ = normalized.avgShortPriceB;
    realizedPnl_ = normalized.realizedPnl;

    emitPositionSignals();
}

StrategyPositionSnapshot ArbitrageEngine::positionSnapshot() const
{
    StrategyPositionSnapshot snapshot;
    snapshot.longA = posLongA_;
    snapshot.shortA = posShortA_;
    snapshot.longB = posLongB_;
    snapshot.shortB = posShortB_;
    snapshot.todayLongA = todayLongA_;
    snapshot.todayShortA = todayShortA_;
    snapshot.todayLongB = todayLongB_;
    snapshot.todayShortB = todayShortB_;
    snapshot.avgLongPriceA = avgLongPriceA_;
    snapshot.avgShortPriceA = avgShortPriceA_;
    snapshot.avgLongPriceB = avgLongPriceB_;
    snapshot.avgShortPriceB = avgShortPriceB_;
    snapshot.realizedPnl = realizedPnl_;
    snapshot.tradingDay = gateway_->currentTradingDay().trimmed().toStdString();
    return snapshot;
}

// ============================================================
// 外部回调 -- Tick行情更新
// ============================================================
void ArbitrageEngine::updateTick(const TickData& tick)
{
    if (tick.instrumentId == param_.legA) {
        tickA_    = tick;
        hasTickA_ = true;
        lastTickTimeA_ = QDateTime::currentMSecsSinceEpoch();
        // 更新合约涨跌停价
        contractA_.upperLimit = tick.upperLimit;
        contractA_.lowerLimit = tick.lowerLimit;
    } else if (tick.instrumentId == param_.legB) {
        tickB_    = tick;
        hasTickB_ = true;
        lastTickTimeB_ = QDateTime::currentMSecsSinceEpoch();
        contractB_.upperLimit = tick.upperLimit;
        contractB_.lowerLimit = tick.lowerLimit;
    } else {
        return; // 不相关的合约
    }

    seedMissingCostBasis();
    syncRiskPnl();
    onTickUpdate();
}

// ============================================================
// 核心逻辑 -- tick到达后的主逻辑（先A后B流程）
// ============================================================
void ArbitrageEngine::onTickUpdate()
{
    // 1. 必须有双腿行情且引擎运行中
    if (!hasTickA_ || !hasTickB_) {
        return;
    }
    if (!param_.isRunning) {
        return;
    }

    // 开盘保护（仅Idle状态）：两腿行情不能相差太久（防止一腿已开盘另一腿还在集合竞价）
    if (state_ == ArbitrageState::Idle) {
        constexpr qint64 kMaxTickGapMs = 10000; // 10秒
        qint64 now = QDateTime::currentMSecsSinceEpoch();
        if (now - lastTickTimeA_ > kMaxTickGapMs || now - lastTickTimeB_ > kMaxTickGapMs) {
            return;
        }
    }

    // 2. 计算价差
    double spread = calcSpread();
    emit spreadUpdated(spread);

    // 3. 风控检查
    if (riskMgr_->isTotalLossExceeded()) {
        emitLogMessage(QString::fromUtf8("总亏损超限，已暂停策略"));
        stop();
        return;
    }
    if (riskMgr_->isOrderFrequencyExceeded()) {
        return;
    }

    // 4. 如果正在等待撤单确认，不做任何操作
    if (cancelReason_ != CancelReason::None) {
        return;
    }

    // 5. 根据状态处理
    switch (state_) {
    case ArbitrageState::Idle: {
        // 检查是否还有剩余目标手数
        if (std::max(posLongA_, posShortA_) >= param_.totalHandsA &&
            std::max(posLongB_, posShortB_) >= param_.totalHandsB) {
            return;
        }

        // 检查开仓条件
        if (spread > param_.sellOpenPrice && param_.sellOpenPrice != 0.0) {
            // 做空价差: 先卖A
            sendLegA(true, true);
        } else if (spread < param_.buyOpenPrice && param_.buyOpenPrice != 0.0) {
            // 做多价差: 先买A
            sendLegA(false, true);
        }
        break;
    }

    case ArbitrageState::Holding: {
        // 持仓为0时自动回到Idle继续循环
        if (posLongA_ == 0 && posShortA_ == 0 &&
            posLongB_ == 0 && posShortB_ == 0) {
            completedOpenRounds_ = 0;
            setState(ArbitrageState::Idle);
            emitLogMessage(QString::fromUtf8("持仓已清，回到空闲状态"));
            break;
        }
        // 已持仓且目标总手提高时，只要开仓条件仍满足，直接补齐，不需要先平再开。
        if (hasCompleteShortSpreadPosition()) {
            const bool needTopUp =
                posShortA_ < param_.totalHandsA || posLongB_ < param_.totalHandsB;
            if (needTopUp && param_.sellOpenPrice != 0.0
                && spread > param_.sellOpenPrice) {
                sendLegA(true, true);
                break;
            }
        } else if (hasCompleteLongSpreadPosition()) {
            const bool needTopUp =
                posLongA_ < param_.totalHandsA || posShortB_ < param_.totalHandsB;
            if (needTopUp && param_.buyOpenPrice != 0.0
                && spread < param_.buyOpenPrice) {
                sendLegA(false, true);
                break;
            }
        }
        // 检查平仓条件
        if (posShortA_ > 0 && param_.buyClosePrice != 0.0 && spread < param_.buyClosePrice) {
            // 空头平仓: 先买A
            sendLegA(false, false);
        } else if (posLongA_ > 0 && param_.sellClosePrice != 0.0 && spread > param_.sellClosePrice) {
            // 多头平仓: 先卖A
            sendLegA(true, false);
        }
        break;
    }

    case ArbitrageState::WaitingLegA: {
        // 检查价差条件是否仍满足
        checkLegASpreadCondition();
        // 检查A腿超时
        checkPendingOrders();
        break;
    }

    case ArbitrageState::WaitingLegB: {
        // B腿用超时判断：超过cancelTimeout秒未成交才撤单重报
        // 不能每个tick都撤，否则B腿刚发出去还没来得及成交就被撤了
        checkPendingOrders();
        break;
    }

    default:
        break;
    }
}

// ============================================================
// 发送A腿报单
// sellSpread: true=做空价差(卖A) false=做多价差(买A)
// isOpen: true=开仓 false=平仓
// ============================================================
void ArbitrageEngine::sendLegA(bool sellSpread, bool isOpen)
{
    // 缓存当前操作上下文
    isOpenAction_ = isOpen;
    sellSpread_   = sellSpread;
    legBRetryCount_ = 0;
    legAFilledVolume_ = 0;
    legFallbackHandledRefs_.clear();

    // 确定A腿方向和手数
    char dirA = sellSpread ? '1' : '0'; // 做空价差卖A，做多价差买A
    char offsetA = '0'; // 默认开仓
    int  volumeA = 0;

    if (isOpen) {
        // 开仓
        offsetA = '0';
        int remainA = std::max(0, param_.totalHandsA - currentDirectionPosA(sellSpread));
        volumeA = std::min(param_.batchA, remainA);
    } else {
        // 平仓 - 需要determineOffsetFlag
        int maxVolumeA = 0;
        offsetA = determineOffsetFlag(contractA_.exchangeId, dirA, param_.legA, maxVolumeA);

        int posA = sellSpread ? posLongA_ : posShortA_;
        volumeA = std::min({param_.batchA, posA, maxVolumeA});
    }

    if (volumeA <= 0) {
        return;
    }

    // 预计算B腿参数并缓存
    char dirB = sellSpread ? '0' : '1'; // A卖则B买，A买则B卖
    legBDirection_ = dirB;

    if (isOpen) {
        legBOffset_ = '0';
        int remainB = std::max(0, param_.totalHandsB - currentDirectionPosB(sellSpread));
        legBVolume_ = std::min(param_.batchB, remainB);
    } else {
        int maxVolumeB = 0;
        legBOffset_ = determineOffsetFlag(contractB_.exchangeId, dirB, param_.legB, maxVolumeB);

        int posB = sellSpread ? posShortB_ : posLongB_;
        legBVolume_ = std::min({param_.batchB, posB, maxVolumeB});
    }

    if (legBVolume_ <= 0) {
        return;
    }

    // 涨跌停预检（A+B都检查）
    if (riskMgr_->isAtLimitPrice(tickA_, dirA)) {
        emitLogMessage(QString::fromUtf8("A腿 %1 %2，无法%3")
                            .arg(QString::fromStdString(param_.legA))
                            .arg(dirA == '1' ? QString::fromUtf8("跌停") : QString::fromUtf8("涨停"))
                            .arg(dirA == '1' ? QString::fromUtf8("卖出") : QString::fromUtf8("买入")));
        return;
    }
    if (riskMgr_->isAtLimitPrice(tickB_, dirB)) {
        emitLogMessage(QString::fromUtf8("B腿 %1 %2，无法%3")
                            .arg(QString::fromStdString(param_.legB))
                            .arg(dirB == '1' ? QString::fromUtf8("跌停") : QString::fromUtf8("涨停"))
                            .arg(dirB == '1' ? QString::fromUtf8("卖出") : QString::fromUtf8("买入")));
        return;
    }

    // A腿价格：用对手价（卖出用bidPrice1，买入用askPrice1）
    double priceA = 0.0;
    if (dirA == '1') {
        priceA = alignPrice(
            selectBookOrLastPrice(tickA_.bidPrice1, tickA_.lastPrice),
            contractA_.priceTick);
    } else {
        priceA = alignPrice(
            selectBookOrLastPrice(tickA_.askPrice1, tickA_.lastPrice),
            contractA_.priceTick);
    }
    if (priceA <= 0.0) {
        emitLogMessage(QString::fromUtf8("A腿盘口无有效价格，跳过本次触发"));
        return;
    }

    qDebug() << QString::fromUtf8("[Engine] [窗口%1] sendLegA: %2 dir=%3 bid=%4 ask=%5 last=%6 → priceA=%7")
                    .arg(windowId_)
                    .arg(QString::fromStdString(param_.legA))
                    .arg(dirA)
                    .arg(tickA_.bidPrice1, 0, 'f', 4)
                    .arg(tickA_.askPrice1, 0, 'f', 4)
                    .arg(tickA_.lastPrice, 0, 'f', 4)
                    .arg(priceA, 0, 'f', 4);

    emitLogMessage(QString::fromUtf8("%1(A腿): %2 %3@%4 x%5")
                        .arg(isOpen ? QString::fromUtf8("开仓") : QString::fromUtf8("平仓"))
                        .arg(dirA == '0' ? QString::fromUtf8("买A") : QString::fromUtf8("卖A"))
                        .arg(QString::fromStdString(param_.legA))
                        .arg(priceA, 0, 'f', 2)
                        .arg(volumeA));

    // 发A腿
    if (!sendLegOrder(param_.legA, dirA, offsetA, priceA, volumeA)) {
        if (isOpenAction_) {
            setState(ArbitrageState::Idle);
        } else {
            setState(ArbitrageState::Holding);
        }
        return;
    }

    setState(ArbitrageState::WaitingLegA);
}

// ============================================================
// 发送B腿报单（A腿成交后调用）
// ============================================================
void ArbitrageEngine::sendLegB()
{
    // 使用A腿实际成交量按比例计算B腿手数
    // 如果A腿部分成交，B腿也按比例缩减
    int actualBVolume = legAFilledVolume_;
    if (param_.batchA > 0 && param_.batchB > 0) {
        // 按比例: B手数 = A成交量 * (batchB / batchA)
        actualBVolume = legAFilledVolume_ * param_.batchB / param_.batchA;
    }
    if (actualBVolume <= 0) {
        actualBVolume = 1;
    }

    // 平仓时再次检查offset和可平手数（因为可能有多次部分成交）
    if (!isOpenAction_) {
        int maxVolumeB = 0;
        legBOffset_ = determineOffsetFlag(contractB_.exchangeId, legBDirection_, param_.legB, maxVolumeB);
        actualBVolume = std::min(actualBVolume, maxVolumeB);
        if (actualBVolume <= 0) {
            emitLogMessage(QString::fromUtf8("B腿无可平持仓，跳过"));
            setState(ArbitrageState::Holding);
            return;
        }
    }

    // 校验B腿最小报单量（在最终手数确定后校验，覆盖开仓和平仓缩量场景）
    if (contractB_.minOrderVolume > 1 && actualBVolume < contractB_.minOrderVolume) {
        emitErrorMessage(QString::fromUtf8(
            "B腿实际手数%1低于最小报单量%2手，无法自动对冲，请人工处理")
                .arg(actualBVolume).arg(contractB_.minOrderVolume));
        param_.isRunning = false;
        hasPendingLegA_ = false;
        hasPendingLegB_ = false;
        cancelReason_ = CancelReason::None;
        setState(ArbitrageState::Error);
        return;
    }

    legBVolume_ = actualBVolume;

    // 计算B腿价格
    double priceB = calcLegBPrice();

    emitLogMessage(QString::fromUtf8("%1(B腿): %2 %3@%4 x%5 (重报#%6)")
                        .arg(isOpenAction_ ? QString::fromUtf8("开仓") : QString::fromUtf8("平仓"))
                        .arg(legBDirection_ == '0' ? QString::fromUtf8("买B") : QString::fromUtf8("卖B"))
                        .arg(QString::fromStdString(param_.legB))
                        .arg(priceB, 0, 'f', 2)
                        .arg(legBVolume_)
                        .arg(legBRetryCount_));

    if (!sendLegOrder(param_.legB, legBDirection_, legBOffset_, priceB, legBVolume_)) {
        cancelReason_ = CancelReason::None;
        hasPendingLegB_ = false;
        param_.isRunning = false;
        setState(ArbitrageState::Error);
        emitLogMessage(QString::fromUtf8("B腿发单失败，策略进入异常状态"));
        return;
    }

    setState(ArbitrageState::WaitingLegB);
}

// ============================================================
// B腿重报
// ============================================================
void ArbitrageEngine::retryLegB()
{
    legBRetryCount_++;

    if (legBRetryCount_ >= param_.legBMaxRetry) {
        emitErrorMessage(QString::fromUtf8("B腿重报次数已达上限(%1次)，策略暂停")
                               .arg(param_.legBMaxRetry));
        param_.isRunning = false;
        hasPendingLegA_ = false;
        hasPendingLegB_ = false;
        cancelReason_ = CancelReason::None;
        legBRetryCount_ = 0;
        legBVolume_ = 0;
        setState(ArbitrageState::Error);
        return;
    }

    // 使用剩余未成交量重报
    OrderInfo lastBOrder = orderMgr_.getOrder(pendingLegB_.orderRef);
    int retryVolume = lastBOrder.volumeRemain;
    if (retryVolume <= 0) {
        // 撤单前已成交，无需重报
        cancelReason_ = CancelReason::None;
        hasPendingLegB_ = false;

        // 检查是否完成
        if (isOpenAction_) {
            completedOpenRounds_++;
            emitLogMessage(QString::fromUtf8("开仓完成(B腿撤前已成交)，已完成 %1 轮")
                                .arg(completedOpenRounds_));
            setState(ArbitrageState::Holding);
        } else {
            emitLogMessage(QString::fromUtf8("平仓完成(B腿撤前已成交)"));
            if (posLongA_ > 0 || posShortA_ > 0 ||
                posLongB_ > 0 || posShortB_ > 0) {
                setState(ArbitrageState::Holding);
            } else {
                completedOpenRounds_ = 0;
                setState(ArbitrageState::Idle);
            }
        }
        return;
    }

    // 校验B腿最小报单量
    if (contractB_.minOrderVolume > 1 && retryVolume < contractB_.minOrderVolume) {
        emitErrorMessage(QString::fromUtf8(
            "B腿剩余%1手低于最小报单量%2手，无法重报，请人工处理")
                .arg(retryVolume).arg(contractB_.minOrderVolume));
        param_.isRunning = false;
        hasPendingLegA_ = false;
        hasPendingLegB_ = false;
        cancelReason_ = CancelReason::None;
        legBRetryCount_ = 0;
        legBVolume_ = 0;
        setState(ArbitrageState::Error);
        return;
    }

    // 更新B腿手数为剩余量
    legBVolume_ = retryVolume;
    hasPendingLegB_ = false;

    double priceB = calcLegBPrice();

    emitLogMessage(QString::fromUtf8("B腿重报(第%1次): %2 %3@%4 x%5")
                        .arg(legBRetryCount_)
                        .arg(legBDirection_ == '0' ? QString::fromUtf8("买B") : QString::fromUtf8("卖B"))
                        .arg(QString::fromStdString(param_.legB))
                        .arg(priceB, 0, 'f', 2)
                        .arg(legBVolume_));

    cancelReason_ = CancelReason::None;
    if (!sendLegOrder(param_.legB, legBDirection_, legBOffset_, priceB, legBVolume_)) {
        hasPendingLegB_ = false;
        param_.isRunning = false;
        setState(ArbitrageState::Error);
        emitLogMessage(QString::fromUtf8("B腿重报失败，策略进入异常状态"));
        return;
    }

    setState(ArbitrageState::WaitingLegB);
}

// ============================================================
// 计算B腿价格（最新价 + 加价）
// ============================================================
double ArbitrageEngine::calcLegBPrice() const
{
    double lastPrice = tickB_.lastPrice;
    double premium = param_.legBPremiumPct * (legBRetryCount_ + 1);

    double price = 0.0;
    if (legBDirection_ == '0') {
        // 买入加价
        price = lastPrice * (1.0 + premium);
    } else {
        // 卖出减价
        price = lastPrice * (1.0 - premium);
    }

    return alignPrice(price, contractB_.priceTick);
}

// ============================================================
// 检查A腿等待期间价差条件是否仍满足
// ============================================================
void ArbitrageEngine::checkLegASpreadCondition()
{
    double spread = calcSpread();

    bool conditionStillMet = false;

    if (isOpenAction_) {
        if (sellSpread_) {
            // 做空价差开仓：需要 spread > sellOpenPrice
            conditionStillMet = (spread > param_.sellOpenPrice && param_.sellOpenPrice != 0.0);
        } else {
            // 做多价差开仓：需要 spread < buyOpenPrice
            conditionStillMet = (spread < param_.buyOpenPrice && param_.buyOpenPrice != 0.0);
        }
    } else {
        if (sellSpread_) {
            // 多头平仓（卖价差）：需要 spread > sellClosePrice
            conditionStillMet = (spread > param_.sellClosePrice && param_.sellClosePrice != 0.0);
        } else {
            // 空头平仓（买价差）：需要 spread < buyClosePrice
            conditionStillMet = (spread < param_.buyClosePrice && param_.buyClosePrice != 0.0);
        }
    }

    if (!conditionStillMet) {
        // 价差条件不满足，撤A腿
        if (hasPendingLegA_ && !pendingLegA_.filled && !pendingLegA_.cancelled) {
            OrderInfo legAOrder = orderMgr_.getOrder(pendingLegA_.orderRef);
            if (!legAOrder.orderSysId.empty()) {
                if (riskMgr_->isCancelExceeded(pendingLegA_.instrumentId)) {
                    emitLogMessage(QString::fromUtf8("A腿撤单次数已达上限，继续等待"));
                    return;
                }

                gateway_->cancelOrder(contractA_.exchangeId, legAOrder.orderSysId);
                riskMgr_->recordCancel(pendingLegA_.instrumentId);
                cancelReason_ = CancelReason::SpreadInvalid;

                emitLogMessage(QString::fromUtf8("价差条件不满足，撤A腿"));
            }
        }
    }
}

// ============================================================
// 发送单腿报单
// ============================================================
bool ArbitrageEngine::sendLegOrder(const std::string& instrument,
                                   char direction, char offset,
                                   double price, int volume)
{
    OrderRequest req;
    req.instrumentId = instrument;
    req.direction    = direction;
    req.offsetFlag   = offset;
    req.price        = price;
    req.volume       = volume;

    int orderRef = 0;
    if (!sendTrackedOrder(req, &orderRef, false)) {
        emitErrorMessage(QString::fromUtf8("报单发送失败: %1")
                               .arg(QString::fromStdString(instrument)));
        return false;
    }

    // 记录到 pendingLeg 跟踪
    PendingLeg leg;
    leg.orderRef     = orderRef;
    leg.instrumentId = instrument;
    leg.direction    = direction;
    leg.offset       = offset;
    leg.volume       = volume;
    leg.filled       = false;
    leg.cancelled    = false;

    if (instrument == param_.legA) {
        pendingLegA_    = leg;
        hasPendingLegA_ = true;
    } else {
        pendingLegB_    = leg;
        hasPendingLegB_ = true;
    }

    return true;
}

// ============================================================
// 外部回调 -- 委托状态更新
// ============================================================
void ArbitrageEngine::onOrderUpdate(const OrderInfo& order)
{
    // 同合约多窗口场景下，必须先按 orderRef 过滤，只处理本窗口发出的单。
    if (!ownsOrderRef(order.orderRef)) {
        return;
    }

    // 双重保护：即使 orderRef 命中，也要求合约仍属于当前策略。
    if (order.instrumentId != param_.legA && order.instrumentId != param_.legB) {
        return;
    }

    orderMgr_.updateOrder(order);

    // 更新 pendingLeg 状态
    if (hasPendingLegA_ && order.orderRef == pendingLegA_.orderRef) {
        if (order.status == '0') { // 全部成交
            pendingLegA_.filled = true;
        } else if (order.status == '5') { // 已撤单
            pendingLegA_.cancelled = true;
        }
    }
    if (hasPendingLegB_ && order.orderRef == pendingLegB_.orderRef) {
        if (order.status == '0') {
            pendingLegB_.filled = true;
        } else if (order.status == '5') {
            pendingLegB_.cancelled = true;
        }
    }

    if (manualCloseInProgress_ && order.status == '5' && order.volumeTraded == 0) {
        emitLogMessage(QString::fromUtf8("一键清仓单被撤/拒: ref=%1 %2")
                            .arg(order.orderRef)
                            .arg(QString::fromStdString(order.instrumentId)));
    }

    // 检查是否被拒绝
    if (order.status == '5' && order.volumeTraded == 0) {
        emitLogMessage(QString::fromUtf8("报单被拒/已撤: ref=%1 %2 %3")
                            .arg(order.orderRef)
                            .arg(QString::fromStdString(order.instrumentId))
                            .arg(order.direction == '0'
                                     ? QString::fromUtf8("买")
                                     : QString::fromUtf8("卖")));
    }

    // ---- 成交优先：A腿或B腿成交必须优先处理（不管cancelReason_状态）----
    // 解决：发了撤单但同时成交，撤单被拒，成交回报必须正常处理
    if (state_ == ArbitrageState::WaitingLegA &&
        hasPendingLegA_ && order.orderRef == pendingLegA_.orderRef &&
        pendingLegA_.filled) {
        cancelReason_ = CancelReason::None;
        legAFilledVolume_ = order.volumeTraded;
        hasPendingLegA_ = false;

        emitLogMessage(QString::fromUtf8("A腿全部成交(%1手)，准备发B腿")
                            .arg(legAFilledVolume_));
        sendLegB();
        return;
    }

    if (state_ == ArbitrageState::WaitingLegB &&
        hasPendingLegB_ && order.orderRef == pendingLegB_.orderRef &&
        pendingLegB_.filled) {
        cancelReason_ = CancelReason::None;
        hasPendingLegB_ = false;
        legBRetryCount_ = 0;

        if (isOpenAction_) {
            completedOpenRounds_++;
            emitLogMessage(QString::fromUtf8("开仓完成(AB双腿)，已完成 %1 轮")
                                .arg(completedOpenRounds_));
            setState(ArbitrageState::Holding);
            scheduleContinuousCycleCheck();
        } else {
            emitLogMessage(QString::fromUtf8("平仓完成(AB双腿)"));
            if (posLongA_ > 0 || posShortA_ > 0 ||
                posLongB_ > 0 || posShortB_ > 0) {
                setState(ArbitrageState::Holding);
            } else {
                completedOpenRounds_ = 0;
                setState(ArbitrageState::Idle);
            }
            scheduleContinuousCycleCheck();
        }
        return;
    }

    // 如果正在等待撤单确认，处理确认逻辑
    if (cancelReason_ != CancelReason::None && order.status == '5') {
        onCancelConfirmed(order);
        return;
    }

    // 正常流程：如果正在等待撤单确认中，不继续处理
    if (cancelReason_ != CancelReason::None) {
        return;
    }

    // ---- WaitingLegA: A腿成交 → 发B腿 ----
    if (state_ == ArbitrageState::WaitingLegA &&
        hasPendingLegA_ && order.orderRef == pendingLegA_.orderRef) {

        if (pendingLegA_.filled) {
            // A腿全部成交（可能同时有撤单请求被拒，强制重置cancelReason）
            cancelReason_ = CancelReason::None;
            legAFilledVolume_ = order.volumeTraded;
            hasPendingLegA_ = false;

            emitLogMessage(QString::fromUtf8("A腿全部成交(%1手)，准备发B腿")
                                .arg(legAFilledVolume_));
            sendLegB();
            return;
        }

        if (pendingLegA_.cancelled) {
            PendingLeg cancelledLeg = pendingLegA_;
            hasPendingLegA_ = false;
            cancelReason_ = CancelReason::None;

            if (order.volumeTraded > 0) {
                legAFilledVolume_ = order.volumeTraded;
                emitLogMessage(QString::fromUtf8("A腿撤单/拒单前已成交(%1手)，继续发B腿对冲")
                                    .arg(legAFilledVolume_));
                sendLegB();
                return;
            }

            if (isOpenAction_) {
                setState(ArbitrageState::Idle);
                emitErrorMessage(
                    QString::fromUtf8("A腿报单被撤/拒: ref=%1 %2，已回到空闲状态等待后续行情")
                        .arg(cancelledLeg.orderRef)
                        .arg(QString::fromStdString(cancelledLeg.instrumentId)));
                scheduleContinuousCycleCheck();
            } else {
                param_.isRunning = false;
                setState(ArbitrageState::Error);
                emitErrorMessage(
                    QString::fromUtf8("A腿平仓单被撤/拒: ref=%1 %2，策略已暂停，请人工处理或执行一键清仓")
                        .arg(cancelledLeg.orderRef)
                        .arg(QString::fromStdString(cancelledLeg.instrumentId)));
            }
            return;
        }
    }

    // ---- WaitingLegB: B腿成交 → 完成 ----
    if (state_ == ArbitrageState::WaitingLegB &&
        hasPendingLegB_ && order.orderRef == pendingLegB_.orderRef) {

        if (pendingLegB_.filled) {
            // B腿全部成交 → 完成（强制重置cancelReason）
            cancelReason_ = CancelReason::None;
            hasPendingLegB_ = false;
            legBRetryCount_ = 0;

            if (isOpenAction_) {
                completedOpenRounds_++;
                emitLogMessage(QString::fromUtf8("开仓完成(AB双腿)，已完成 %1 轮")
                                    .arg(completedOpenRounds_));
                setState(ArbitrageState::Holding);
                scheduleContinuousCycleCheck();
            } else {
                emitLogMessage(QString::fromUtf8("平仓完成(AB双腿)"));
                if (posLongA_ > 0 || posShortA_ > 0 ||
                    posLongB_ > 0 || posShortB_ > 0) {
                    setState(ArbitrageState::Holding);
                } else {
                    completedOpenRounds_ = 0;
                    setState(ArbitrageState::Idle);
                }
                scheduleContinuousCycleCheck();
            }
            return;
        }

        if (pendingLegB_.cancelled) {
            PendingLeg cancelledLeg = pendingLegB_;
            hasPendingLegB_ = false;
            cancelReason_ = CancelReason::None;
            legBRetryCount_ = 0;
            param_.isRunning = false;
            setState(ArbitrageState::Error);
            emitErrorMessage(
                QString::fromUtf8("B腿报单被撤/拒: ref=%1 %2，可能形成单腿，请人工处理或执行一键清仓")
                    .arg(cancelledLeg.orderRef)
                    .arg(QString::fromStdString(cancelledLeg.instrumentId)));
            return;
        }
    }

    finalizeManualCloseIfDone();
}

void ArbitrageEngine::onOrderError(int orderRef, const QString& reason)
{
    if (!ownsOrderRef(orderRef)) {
        return;
    }

    OrderInfo order = orderMgr_.getOrder(orderRef);
    if (order.orderRef != 0) {
        order.status = '5';
        if (order.volumeTotal > 0) {
            order.volumeRemain = std::max(0, order.volumeTotal - order.volumeTraded);
        }
        orderMgr_.updateOrder(order);
    }

    if (manualCloseInProgress_) {
        const bool closeTodayRejected =
            order.offsetFlag == '3'
            && reason.contains(QString::fromUtf8("平今仓位不足"));
        const bool closeYesterdayRejected =
            order.offsetFlag == '1'
            && (reason.contains(QString::fromUtf8("无法平昨"))
                || reason.contains(QString::fromUtf8("平昨仓位不足"))
                || reason.contains(QString::fromUtf8("多仓不足"))
                || reason.contains(QString::fromUtf8("空仓不足")));
        if ((closeTodayRejected || closeYesterdayRejected)
            && manualCloseFallbackHandledRefs_.insert(orderRef).second) {
            OrderRequest retryReq;
            retryReq.instrumentId = order.instrumentId;
            retryReq.direction = order.direction;
            retryReq.offsetFlag = closeTodayRejected ? '1' : '3';
            retryReq.price = order.price;
            retryReq.volume = order.volumeRemain > 0 ? order.volumeRemain : order.volumeTotal;

            if (retryReq.volume > 0 && sendTrackedOrder(retryReq, nullptr, true)) {
                emitLogMessage(QString::fromUtf8("一键清仓%1，改用%2重试: ref=%3 %4")
                                    .arg(closeTodayRejected ? QString::fromUtf8("平今仓位不足") : QString::fromUtf8("平昨仓位不足"))
                                    .arg(closeTodayRejected ? QString::fromUtf8("平昨") : QString::fromUtf8("平今"))
                                    .arg(orderRef)
                                    .arg(QString::fromStdString(order.instrumentId)));
                return;
            }
        }

        emitErrorMessage(QString::fromUtf8("一键清仓报单异常: ref=%1 %2")
                               .arg(orderRef).arg(reason));
        finalizeManualCloseIfDone();
        return;
    }

    if (hasPendingLegA_ && orderRef == pendingLegA_.orderRef) {
        PendingLeg failedLeg = pendingLegA_;
        hasPendingLegA_ = false;
        cancelReason_ = CancelReason::None;

        if (!isOpenAction_) {
            const bool closeTodayRejected =
                failedLeg.offset == '3'
                && reason.contains(QString::fromUtf8("平今仓位不足"));
            const bool closeYesterdayRejected =
                failedLeg.offset == '1'
                && (reason.contains(QString::fromUtf8("无法平昨"))
                    || reason.contains(QString::fromUtf8("平昨仓位不足"))
                    || reason.contains(QString::fromUtf8("多仓不足"))
                    || reason.contains(QString::fromUtf8("空仓不足")));
            if ((closeTodayRejected || closeYesterdayRejected)
                && legFallbackHandledRefs_.insert(orderRef).second) {
                char fallbackOffset = closeTodayRejected ? '1' : '3';
                double fallbackPrice = 0.0;
                if (failedLeg.direction == '1') {
                    fallbackPrice = alignPrice(tickA_.bidPrice1, contractA_.priceTick);
                } else {
                    fallbackPrice = alignPrice(tickA_.askPrice1, contractA_.priceTick);
                }

                if (fallbackPrice > 0.0
                    && sendLegOrder(param_.legA,
                                    failedLeg.direction,
                                    fallbackOffset,
                                    fallbackPrice,
                                    failedLeg.volume)) {
                    emitLogMessage(QString::fromUtf8("A腿%1，改用%2重试")
                                        .arg(closeTodayRejected ? QString::fromUtf8("平今仓位不足") : QString::fromUtf8("平昨仓位不足"))
                                        .arg(closeTodayRejected ? QString::fromUtf8("平昨") : QString::fromUtf8("平今")));
                    setState(ArbitrageState::WaitingLegA);
                    return;
                }
            }

            param_.isRunning = false;
            setState(ArbitrageState::Error);
            emitErrorMessage(
                QString::fromUtf8("A腿平仓报单失败，策略已暂停，请人工处理或执行一键清仓。\n%1")
                    .arg(reason));
            return;
        }

        setState(ArbitrageState::Idle);
        emitErrorMessage(QString::fromUtf8("A腿报单失败: %1").arg(reason));
        return;
    }

    if (hasPendingLegB_ && orderRef == pendingLegB_.orderRef) {
        PendingLeg failedLeg = pendingLegB_;
        hasPendingLegB_ = false;
        cancelReason_ = CancelReason::None;
        legBRetryCount_ = 0;

        if (!isOpenAction_) {
            const bool closeTodayRejected =
                failedLeg.offset == '3'
                && reason.contains(QString::fromUtf8("平今仓位不足"));
            const bool closeYesterdayRejected =
                failedLeg.offset == '1'
                && (reason.contains(QString::fromUtf8("无法平昨"))
                    || reason.contains(QString::fromUtf8("平昨仓位不足"))
                    || reason.contains(QString::fromUtf8("多仓不足"))
                    || reason.contains(QString::fromUtf8("空仓不足")));
            if ((closeTodayRejected || closeYesterdayRejected)
                && legFallbackHandledRefs_.insert(orderRef).second) {
                char fallbackOffset = closeTodayRejected ? '1' : '3';
                double fallbackPrice = 0.0;
                if (failedLeg.direction == '1') {
                    fallbackPrice = alignPrice(tickB_.bidPrice1, contractB_.priceTick);
                } else {
                    fallbackPrice = alignPrice(tickB_.askPrice1, contractB_.priceTick);
                }

                if (fallbackPrice > 0.0
                    && sendLegOrder(param_.legB,
                                    failedLeg.direction,
                                    fallbackOffset,
                                    fallbackPrice,
                                    failedLeg.volume)) {
                    emitLogMessage(QString::fromUtf8("B腿%1，改用%2重试")
                                        .arg(closeTodayRejected ? QString::fromUtf8("平今仓位不足") : QString::fromUtf8("平昨仓位不足"))
                                        .arg(closeTodayRejected ? QString::fromUtf8("平昨") : QString::fromUtf8("平今")));
                    setState(ArbitrageState::WaitingLegB);
                    return;
                }
            }
        }

        param_.isRunning = false;
        setState(ArbitrageState::Error);
        emitErrorMessage(
            QString::fromUtf8("B腿报单失败，可能形成单腿，请人工处理或执行一键清仓。\n%1")
                .arg(reason));
    }
}

// ============================================================
// 撤单确认后的处理
// ============================================================
void ArbitrageEngine::onCancelConfirmed(const OrderInfo& cancelledOrder)
{
    if (cancelReason_ == CancelReason::Stop) {
        // 停止模式：等所有挂单都结束后收尾
        if (!orderMgr_.hasPendingOrders()) {
            finalizeStop();
        }
        return;
    }

    if (cancelReason_ == CancelReason::SpreadInvalid ||
        cancelReason_ == CancelReason::Timeout) {
        // A腿被撤（价差不满足或超时）
        // 检查A腿是否有部分成交
        int traded = cancelledOrder.volumeTraded;

        cancelReason_ = CancelReason::None;
        hasPendingLegA_ = false;

        if (traded > 0) {
            // A腿有部分成交，按成交量发B腿
            legAFilledVolume_ = traded;
            emitLogMessage(QString::fromUtf8("A腿部分成交(%1手)，发B腿对冲")
                                .arg(traded));
            sendLegB();
        } else {
            // A腿完全没成交，干净回退
            if (isOpenAction_) {
                setState(ArbitrageState::Idle);
                emitLogMessage(QString::fromUtf8("A腿撤单(无成交)，回到空闲状态"));
            } else {
                setState(ArbitrageState::Holding);
                emitLogMessage(QString::fromUtf8("A腿撤单(无成交)，回到持仓状态"));
            }
        }
        return;
    }

    if (cancelReason_ == CancelReason::LegBRetry) {
        // B腿撤单确认 → 重报
        retryLegB();
        return;
    }
}

// ============================================================
// 外部回调 -- 成交回报
// ============================================================
void ArbitrageEngine::onTradeUpdate(const std::string& instrumentId,
                                    char direction, char offsetFlag,
                                    double price, int volume,
                                    int orderRef)
{
    // 同合约多窗口场景下，成交归属必须严格按 orderRef 隔离。
    if (!ownsOrderRef(orderRef)) {
        return;
    }

    if (instrumentId != param_.legA && instrumentId != param_.legB) {
        return;
    }

    // 通过成交回报的 offsetFlag 直接判断开/平
    bool isClose = (offsetFlag == '1' || offsetFlag == '3' || offsetFlag == '4');

    auto applyPnl = [&](int& longPos, int& shortPos,
                        int& todayLong, int& todayShort,
                        double& avgLongPrice, double& avgShortPrice,
                        const ContractInfo& contract) {
        double multiplier = contract.volumeMultiple > 0
                                ? static_cast<double>(contract.volumeMultiple)
                                : 1.0;
        bool isCloseToday = (offsetFlag == '3');

        if (isClose) {
            if (direction == '0') {
                int closeVolume = std::min(shortPos, volume);
                if (closeVolume > 0 && avgShortPrice > 0.0) {
                    realizedPnl_ +=
                        (avgShortPrice - price) * closeVolume * multiplier;
                }
                shortPos -= closeVolume;
                if (isCloseToday) {
                    todayShort -= closeVolume;
                }
                if (shortPos <= 0) {
                    shortPos = 0;
                    todayShort = 0;
                    avgShortPrice = 0.0;
                }
            } else {
                int closeVolume = std::min(longPos, volume);
                if (closeVolume > 0 && avgLongPrice > 0.0) {
                    realizedPnl_ +=
                        (price - avgLongPrice) * closeVolume * multiplier;
                }
                longPos -= closeVolume;
                if (isCloseToday) {
                    todayLong -= closeVolume;
                }
                if (longPos <= 0) {
                    longPos = 0;
                    todayLong = 0;
                    avgLongPrice = 0.0;
                }
            }
        } else {
            if (direction == '0') {
                int newLongPos = longPos + volume;
                if (newLongPos > 0) {
                    avgLongPrice =
                        ((avgLongPrice * longPos) + (price * volume)) / newLongPos;
                }
                longPos = newLongPos;
                todayLong += volume;
            } else {
                int newShortPos = shortPos + volume;
                if (newShortPos > 0) {
                    avgShortPrice =
                        ((avgShortPrice * shortPos) + (price * volume)) / newShortPos;
                }
                shortPos = newShortPos;
                todayShort += volume;
            }
        }
    };

    if (instrumentId == param_.legA) {
        applyPnl(posLongA_, posShortA_, todayLongA_, todayShortA_,
                 avgLongPriceA_, avgShortPriceA_, contractA_);
    } else if (instrumentId == param_.legB) {
        applyPnl(posLongB_, posShortB_, todayLongB_, todayShortB_,
                 avgLongPriceB_, avgShortPriceB_, contractB_);
    }

    // 确保持仓不为负（安全保护）
    auto clampZero = [this](int& v, const char* name) {
        if (v < 0) {
            emitLogMessage(QString::fromUtf8("警告: %1 出现负值 %2，已修正为0")
                                .arg(QString::fromUtf8(name)).arg(v));
            v = 0;
        }
    };
    clampZero(posLongA_,    "posLongA");
    clampZero(posShortA_,   "posShortA");
    clampZero(posLongB_,    "posLongB");
    clampZero(posShortB_,   "posShortB");
    clampZero(todayLongA_,  "todayLongA");
    clampZero(todayShortA_, "todayShortA");
    clampZero(todayLongB_,  "todayLongB");
    clampZero(todayShortB_, "todayShortB");

    emitPositionSignals();
    emitLogMessage(QString::fromUtf8("成交: %1 %2 %3@%4 x%5")
                        .arg(QString::fromStdString(instrumentId))
                        .arg(direction == '0' ? QString::fromUtf8("买")
                                              : QString::fromUtf8("卖"))
                        .arg(isClose ? QString::fromUtf8("平") : QString::fromUtf8("开"))
                        .arg(price, 0, 'f', 2)
                        .arg(volume));
    finalizeManualCloseIfDone();
}

// ============================================================
// 检查挂单超时（仅用于A腿）
// ============================================================
void ArbitrageEngine::checkPendingOrders()
{
    auto timeoutRefs = orderMgr_.getTimeoutOrders(param_.cancelTimeout);
    if (timeoutRefs.empty()) {
        return;
    }

    for (int ref : timeoutRefs) {
        // A腿超时
        if (state_ == ArbitrageState::WaitingLegA &&
            hasPendingLegA_ && ref == pendingLegA_.orderRef) {
            OrderInfo order = orderMgr_.getOrder(ref);
            if (riskMgr_->isCancelExceeded(order.instrumentId)) {
                emitLogMessage(QString::fromUtf8("A腿 %1 撤单次数已达上限，继续等待")
                                    .arg(QString::fromStdString(order.instrumentId)));
                return;
            }
            if (!order.orderSysId.empty()) {
                gateway_->cancelOrder(contractA_.exchangeId, order.orderSysId);
                riskMgr_->recordCancel(order.instrumentId);
                cancelReason_ = CancelReason::Timeout;
                emitLogMessage(QString::fromUtf8("A腿超时撤单: ref=%1 %2")
                                    .arg(ref)
                                    .arg(QString::fromStdString(order.instrumentId)));
            }
            return;
        }

        // B腿超时 → 撤单准备重报
        if (state_ == ArbitrageState::WaitingLegB &&
            hasPendingLegB_ && ref == pendingLegB_.orderRef) {
            OrderInfo order = orderMgr_.getOrder(ref);
            if (riskMgr_->isCancelExceeded(order.instrumentId)) {
                emitLogMessage(QString::fromUtf8("B腿 %1 撤单次数已达上限，等待成交")
                                    .arg(QString::fromStdString(order.instrumentId)));
                return;
            }
            if (legBRetryCount_ >= param_.legBMaxRetry) {
                setState(ArbitrageState::Error);
                param_.isRunning = false;
                emitErrorMessage(QString::fromUtf8("B腿重报超过最大次数%1，策略已暂停")
                                       .arg(param_.legBMaxRetry));
                return;
            }
            if (!order.orderSysId.empty()) {
                gateway_->cancelOrder(contractB_.exchangeId, order.orderSysId);
                riskMgr_->recordCancel(order.instrumentId);
                cancelReason_ = CancelReason::LegBRetry;
                emitLogMessage(QString::fromUtf8("B腿超时撤单，准备第%1次重报")
                                    .arg(legBRetryCount_ + 1));
            }
            return;
        }
    }
}

// ============================================================
// 计算价差
// ============================================================
double ArbitrageEngine::calcSpread() const
{
    double priceA = selectBookOrLastPrice(tickA_.askPrice1, tickA_.lastPrice);
    double priceB = selectBookOrLastPrice(tickB_.askPrice1, tickB_.lastPrice);

    if (priceA <= 0.0 || priceB <= 0.0) {
        return 0.0;
    }
    return evalFormula(param_.spreadFormula, priceA, priceB);
}

bool ArbitrageEngine::ownsOrderRef(int orderRef) const
{
    if (orderRef <= 0) {
        return false;
    }

    if (hasPendingLegA_ && orderRef == pendingLegA_.orderRef) {
        return true;
    }
    if (hasPendingLegB_ && orderRef == pendingLegB_.orderRef) {
        return true;
    }
    if (manualCloseOrderRefs_.count(orderRef) > 0) {
        return true;
    }

    return orderMgr_.getOrder(orderRef).orderRef != 0;
}

void ArbitrageEngine::emitPositionSignals()
{
    emit positionChanged(posLongA_, posShortA_, posLongB_, posShortB_);
    emit positionSnapshotChanged(positionSnapshot());
    syncRiskPnl();
}

int ArbitrageEngine::currentDirectionPosA(bool sellSpread) const
{
    return sellSpread ? posShortA_ : posLongA_;
}

int ArbitrageEngine::currentDirectionPosB(bool sellSpread) const
{
    return sellSpread ? posLongB_ : posShortB_;
}

bool ArbitrageEngine::hasCompleteShortSpreadPosition() const
{
    return posShortA_ > 0 && posLongB_ > 0
           && posLongA_ == 0 && posShortB_ == 0;
}

bool ArbitrageEngine::hasCompleteLongSpreadPosition() const
{
    return posLongA_ > 0 && posShortB_ > 0
           && posShortA_ == 0 && posLongB_ == 0;
}

void ArbitrageEngine::scheduleContinuousCycleCheck()
{
    if (continuousCycleCheckScheduled_) {
        return;
    }

    continuousCycleCheckScheduled_ = true;
    QTimer::singleShot(50, this, [this]() {
        continuousCycleCheckScheduled_ = false;

        if (!param_.isRunning || manualCloseInProgress_
            || cancelReason_ != CancelReason::None
            || hasPendingLegA_ || hasPendingLegB_) {
            return;
        }

        if (state_ != ArbitrageState::Idle && state_ != ArbitrageState::Holding) {
            return;
        }

        onTickUpdate();
    });
}

double ArbitrageEngine::calcLegUnrealizedPnl(
    int longPos, int shortPos,
    double avgLongPrice, double avgShortPrice,
    const TickData& tick, const ContractInfo& contract) const
{
    if (tick.lastPrice <= 0.0) {
        return 0.0;
    }

    double multiplier = contract.volumeMultiple > 0
                            ? static_cast<double>(contract.volumeMultiple)
                            : 1.0;
    double pnl = 0.0;
    if (longPos > 0 && avgLongPrice > 0.0) {
        pnl += (tick.lastPrice - avgLongPrice) * longPos * multiplier;
    }
    if (shortPos > 0 && avgShortPrice > 0.0) {
        pnl += (avgShortPrice - tick.lastPrice) * shortPos * multiplier;
    }
    return pnl;
}

double ArbitrageEngine::currentTotalPnl() const
{
    return realizedPnl_
           + calcLegUnrealizedPnl(posLongA_, posShortA_,
                                  avgLongPriceA_, avgShortPriceA_,
                                  tickA_, contractA_)
           + calcLegUnrealizedPnl(posLongB_, posShortB_,
                                  avgLongPriceB_, avgShortPriceB_,
                                  tickB_, contractB_);
}

void ArbitrageEngine::syncRiskPnl()
{
    if (!riskMgr_) {
        return;
    }

    riskMgr_->setStrategyPnl(pnlKey_, currentTotalPnl());
}

void ArbitrageEngine::seedMissingCostBasis()
{
    if (posLongA_ > 0 && avgLongPriceA_ <= 0.0 && tickA_.lastPrice > 0.0) {
        avgLongPriceA_ = tickA_.lastPrice;
    }
    if (posShortA_ > 0 && avgShortPriceA_ <= 0.0 && tickA_.lastPrice > 0.0) {
        avgShortPriceA_ = tickA_.lastPrice;
    }
    if (posLongB_ > 0 && avgLongPriceB_ <= 0.0 && tickB_.lastPrice > 0.0) {
        avgLongPriceB_ = tickB_.lastPrice;
    }
    if (posShortB_ > 0 && avgShortPriceB_ <= 0.0 && tickB_.lastPrice > 0.0) {
        avgShortPriceB_ = tickB_.lastPrice;
    }
}

// ============================================================
// 公式求值器 -- 支持A、B变量和四则运算
// 示例: "A-B", "A-2*B", "A*3-B*2", "(A-B)/2"
// ============================================================
double ArbitrageEngine::evalFormula(const std::string& formula,
                                    double a, double b) const
{
    if (formula.empty()) {
        return a - b; // 默认A-B
    }

    // 简单递归下降解析器
    struct Parser {
        const std::string& expr;
        size_t pos;
        double A, B;

        Parser(const std::string& e, double a, double b)
            : expr(e), pos(0), A(a), B(b) {}

        void skipSpaces() {
            while (pos < expr.size() && expr[pos] == ' ') ++pos;
        }

        // number | A | B | (expr)
        double parsePrimary() {
            skipSpaces();
            if (pos >= expr.size()) return 0.0;

            // 括号
            if (expr[pos] == '(') {
                ++pos;
                double val = parseAddSub();
                skipSpaces();
                if (pos < expr.size() && expr[pos] == ')') ++pos;
                return val;
            }

            // 变量 A/B
            if (expr[pos] == 'A' || expr[pos] == 'a') {
                ++pos;
                return A;
            }
            if (expr[pos] == 'B' || expr[pos] == 'b') {
                ++pos;
                return B;
            }

            // 数字（不处理符号，符号由 parseAddSub 处理）
            size_t start = pos;
            bool hasDigit = false;
            while (pos < expr.size() && (std::isdigit(expr[pos]) || expr[pos] == '.')) {
                hasDigit = true;
                ++pos;
            }
            if (hasDigit) {
                return std::stod(expr.substr(start, pos - start));
            }

            return 0.0;
        }

        // 乘除
        double parseMulDiv() {
            double left = parsePrimary();
            while (true) {
                skipSpaces();
                if (pos >= expr.size()) break;
                char op = expr[pos];
                if (op == '*' || op == '/') {
                    ++pos;
                    double right = parsePrimary();
                    if (op == '*') {
                        left *= right;
                    } else {
                        left = (right != 0.0) ? left / right : 0.0;
                    }
                } else {
                    break;
                }
            }
            return left;
        }

        // 加减（支持前导负号如 -A+B）
        double parseAddSub() {
            skipSpaces();
            double left = 0.0;
            if (pos < expr.size() && expr[pos] == '-') {
                ++pos;
                left = -parseMulDiv();
            } else {
                if (pos < expr.size() && expr[pos] == '+') ++pos;
                left = parseMulDiv();
            }
            while (true) {
                skipSpaces();
                if (pos >= expr.size()) break;
                char op = expr[pos];
                if (op == '+' || op == '-') {
                    ++pos;
                    double right = parseMulDiv();
                    if (op == '+') left += right;
                    else left -= right;
                } else {
                    break;
                }
            }
            return left;
        }

        double eval() { return parseAddSub(); }
    };

    Parser p(formula, a, b);
    return p.eval();
}

// ============================================================
// 价格对齐到最小变动价位
// ============================================================
double ArbitrageEngine::alignPrice(double price, double priceTick) const
{
    if (priceTick <= 0.0) {
        return price;
    }
    return std::round(price / priceTick) * priceTick;
}

// ============================================================
// 平今/平昨判定（SHFE/INE拆单保护）
// direction: '0'=买平（平空头）, '1'=卖平（平多头）
// maxVolume: 输出参数，该offset可平的最大手数
// ============================================================
char ArbitrageEngine::determineOffsetFlag(const std::string& exchangeId,
                                          char direction,
                                          const std::string& instrumentId,
                                          int& maxVolume) const
{
    maxVolume = INT_MAX; // 默认不限制

    // 上期所和能源中心需要区分平今/平昨
    if (exchangeId == "SHFE" || exchangeId == "INE") {
        int totalPos = 0, todayPos = 0;

        if (instrumentId == param_.legA) {
            if (direction == '0') {
                // 买平 -> 平空头
                totalPos = posShortA_;
                todayPos = todayShortA_;
            } else {
                // 卖平 -> 平多头
                totalPos = posLongA_;
                todayPos = todayLongA_;
            }
        } else {
            if (direction == '0') {
                totalPos = posShortB_;
                todayPos = todayShortB_;
            } else {
                totalPos = posLongB_;
                todayPos = todayLongB_;
            }
        }

        int yestPos = totalPos - todayPos;
        if (yestPos < 0) yestPos = 0;

        if (yestPos > 0) {
            // 优先平昨，限制手数不超过昨仓
            maxVolume = yestPos;
            return '1'; // 平昨
        }
        // 无昨仓，用平今
        maxVolume = todayPos;
        return '3'; // 平今
    }

    // 其他交易所统一用 '1'（平仓），交易所自动处理
    return '1';
}

// ============================================================
// 状态切换
// ============================================================
void ArbitrageEngine::setState(ArbitrageState newState)
{
    if (state_ != newState) {
        state_ = newState;
        emit stateChanged(newState);
    }
}
