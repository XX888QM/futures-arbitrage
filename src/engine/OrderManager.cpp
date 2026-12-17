#include "OrderManager.h"

// CTP 委托状态常量
// '0' = 全部成交
// '5' = 已撤单
// 'a' = 未知（已报入，等待回报）
// '1' = 部分成交还在队列
// '3' = 未成交还在队列
static constexpr char ORDER_STATUS_ALL_TRADED    = '0';
static constexpr char ORDER_STATUS_CANCELLED     = '5';
static constexpr char ORDER_STATUS_PART_TRADED   = '1';
static constexpr char ORDER_STATUS_NO_TRADE      = '3';
static constexpr char ORDER_STATUS_UNKNOWN       = 'a';

// ============================================================
// 构造
// ============================================================
OrderManager::OrderManager(QObject* parent)
    : QObject(parent)
{
}

// ============================================================
// 判断订单是否处于"未完成"状态
// ============================================================
bool OrderManager::isPending(const OrderInfo& order)
{
    // 全部成交或已撤单视为"完成"
    if (order.status == ORDER_STATUS_ALL_TRADED ||
        order.status == ORDER_STATUS_CANCELLED) {
        return false;
    }
    // 剩余量为0也视为完成
    if (order.volumeRemain <= 0 && order.volumeTotal > 0) {
        return false;
    }
    return true;
}

// ============================================================
// 记录新报单
// ============================================================
void OrderManager::addOrder(int orderRef, const OrderRequest& req)
{
    std::lock_guard<std::mutex> lock(mutex_);

    OrderInfo info;
    info.orderRef     = orderRef;
    info.instrumentId = req.instrumentId;
    info.direction    = req.direction;
    info.offsetFlag   = req.offsetFlag;
    info.price        = req.price;
    info.volumeTotal  = req.volume;
    info.volumeTraded = 0;
    info.volumeRemain = req.volume;
    info.status       = ORDER_STATUS_UNKNOWN;
    info.insertTime   = QDateTime::currentMSecsSinceEpoch();

    orders_[orderRef] = info;
}

// ============================================================
// 更新委托状态（CTP回报）
// ============================================================
void OrderManager::updateOrder(const OrderInfo& info)
{
    char finalStatus = '\0';
    int  ref = 0;

    {
        std::lock_guard<std::mutex> lock(mutex_);

        auto it = orders_.find(info.orderRef);
        if (it == orders_.end()) {
            // 未知订单，直接存入
            orders_[info.orderRef] = info;
            return;
        }

        // 更新可变字段，保留原始的 insertTime
        int64_t originalInsertTime = it->second.insertTime;

        it->second.orderSysId   = info.orderSysId;
        it->second.status       = info.status;
        it->second.volumeTraded = info.volumeTraded;
        it->second.volumeRemain = info.volumeRemain;
        it->second.insertTime   = originalInsertTime;

        finalStatus = info.status;
        ref         = info.orderRef;
    }
    // mutex 已释放，安全发射信号

    if (finalStatus == ORDER_STATUS_ALL_TRADED) {
        emit orderFilled(ref);
    } else if (finalStatus == ORDER_STATUS_CANCELLED) {
        emit orderCancelled(ref);
    }
}

// ============================================================
// 查询单个订单
// ============================================================
OrderInfo OrderManager::getOrder(int orderRef) const
{
    std::lock_guard<std::mutex> lock(mutex_);
    auto it = orders_.find(orderRef);
    if (it != orders_.end()) {
        return it->second;
    }
    return OrderInfo{};
}

// ============================================================
// 获取所有未完成订单
// ============================================================
std::vector<OrderInfo> OrderManager::getPendingOrders() const
{
    std::lock_guard<std::mutex> lock(mutex_);

    std::vector<OrderInfo> result;
    for (const auto& [ref, order] : orders_) {
        if (isPending(order)) {
            result.push_back(order);
        }
    }
    return result;
}

// ============================================================
// 按合约查询订单
// ============================================================
std::vector<OrderInfo> OrderManager::getOrdersByInstrument(
    const std::string& instrumentId) const
{
    std::lock_guard<std::mutex> lock(mutex_);

    std::vector<OrderInfo> result;
    for (const auto& [ref, order] : orders_) {
        if (order.instrumentId == instrumentId) {
            result.push_back(order);
        }
    }
    return result;
}

// ============================================================
// 获取超时未完成订单的 orderRef 列表
// ============================================================
std::vector<int> OrderManager::getTimeoutOrders(double timeoutSec) const
{
    std::lock_guard<std::mutex> lock(mutex_);

    int64_t now = QDateTime::currentMSecsSinceEpoch();
    int64_t timeoutMs = static_cast<int64_t>(timeoutSec * 1000.0);

    std::vector<int> result;
    for (const auto& [ref, order] : orders_) {
        if (isPending(order)) {
            int64_t elapsed = now - order.insertTime;
            if (elapsed >= timeoutMs) {
                result.push_back(ref);
            }
        }
    }
    return result;
}

// ============================================================
// 清空所有订单记录
// ============================================================
void OrderManager::clear()
{
    std::lock_guard<std::mutex> lock(mutex_);
    orders_.clear();
}

// ============================================================
// 是否有未完成订单
// ============================================================
bool OrderManager::hasPendingOrders() const
{
    std::lock_guard<std::mutex> lock(mutex_);
    for (const auto& [ref, order] : orders_) {
        if (isPending(order)) {
            return true;
        }
    }
    return false;
}

// ============================================================
// 未完成订单数量
// ============================================================
int OrderManager::pendingCount() const
{
    std::lock_guard<std::mutex> lock(mutex_);
    int count = 0;
    for (const auto& [ref, order] : orders_) {
        if (isPending(order)) {
            ++count;
        }
    }
    return count;
}
