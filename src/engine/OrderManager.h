#pragma once

#include "../common/Types.h"

#include <QObject>
#include <QDateTime>

#include <map>
#include <mutex>
#include <string>
#include <vector>

// ============================================================
// OrderManager -- 订单管理器（每个套利引擎一个实例）
// ============================================================
class OrderManager : public QObject {
    Q_OBJECT

public:
    explicit OrderManager(QObject* parent = nullptr);

    // ---- 记录报单 ----
    void addOrder(int orderRef, const OrderRequest& req);

    // ---- 更新状态 ----
    void updateOrder(const OrderInfo& info);

    // ---- 查询 ----
    OrderInfo              getOrder(int orderRef) const;
    std::vector<OrderInfo> getPendingOrders() const;
    std::vector<OrderInfo> getOrdersByInstrument(const std::string& instrumentId) const;

    // ---- 超时检查 ----
    // 返回超时订单的 orderRef 列表
    std::vector<int> getTimeoutOrders(double timeoutSec) const;

    // ---- 清空 ----
    void clear();

    // ---- 状态 ----
    bool hasPendingOrders() const;
    int  pendingCount() const;

signals:
    void orderFilled(int orderRef);
    void orderCancelled(int orderRef);

private:
    // 判断订单是否处于"未完成"状态
    static bool isPending(const OrderInfo& order);

    std::map<int, OrderInfo> orders_;
    mutable std::mutex       mutex_;
};
