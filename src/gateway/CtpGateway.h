#ifndef CTP_GATEWAY_H
#define CTP_GATEWAY_H

#include <QObject>
#include <QString>
#include <QTimer>
#include <atomic>
#include <map>
#include <mutex>
#include <string>
#include <vector>

#include "../common/Types.h"
#include "../common/Config.h"
#include "ThostFtdcMdApi.h"
#include "ThostFtdcTraderApi.h"

class CtpMdSpi;
class CtpTdSpi;

class CtpGateway : public QObject {
    Q_OBJECT

    // MdSpi 和 TdSpi 作为友元类，可直接 emit gateway 的信号
    friend class CtpMdSpi;
    friend class CtpTdSpi;

public:
    explicit CtpGateway(QObject* parent = nullptr);
    ~CtpGateway() override;

    // ===== 连接与登录 =====
    void connect(const Config& config);
    void disconnect();

    // ===== 行情 =====
    void subscribe(const std::string& instrumentId);
    void unsubscribe(const std::string& instrumentId);

    // ===== 交易 =====
    int sendOrder(const OrderRequest& req);   // 返回 orderRef
    void cancelOrder(const std::string& exchangeId,
                     const std::string& orderSysId);

    // ===== 查询 =====
    void queryInstruments();
    void queryPositions();
    void queryAccount();
    QString currentTradingDay() const;

signals:
    // 状态
    void connected();
    void disconnected();
    void loginSuccess();
    void loginFailed(const QString& reason);

    // 行情
    void tickArrived(const TickData& tick);

    // 交易
    void orderUpdate(const OrderInfo& order);
    void tradeUpdate(const std::string& instrumentId,
                     char direction, char offsetFlag, double price, int volume,
                     int orderRef);
    void orderError(int orderRef, const QString& reason);

    // 查询结果
    void instrumentsReady(const std::vector<ContractInfo>& contracts);
    void positionsReady(const std::vector<PositionData>& positions);
    void accountReady(const TradingAccountData& account);

private:
    void sendSubscribeRequest(const std::string& instrumentId);
    void sendUnsubscribeRequest(const std::string& instrumentId);
    std::vector<std::string> currentSubscriptionIds() const;

    // ===== CTP 登录流程回调（由 Spi 友元调用） =====
    void onMdFrontConnected();
    void onMdLoginSuccess();
    void onTdFrontConnected();
    void onTdAuthenticated();
    void onTdLoginSuccess(int frontId, int sessionId,
                          const char* maxOrderRef,
                          const char* tradingDay);
    void onSettlementConfirmed();
    void failLogin(const QString& reason);
    void stopLoginTimeout();

    // ===== 生成自增请求ID =====
    int nextRequestId();

    // ===== 成员变量 =====
    CThostFtdcMdApi*     mdApi_     = nullptr;
    CThostFtdcTraderApi* tdApi_     = nullptr;
    CtpMdSpi*            mdSpi_     = nullptr;
    CtpTdSpi*            tdSpi_     = nullptr;

    std::atomic<int> orderRef_{0};     // 报单引用自增
    std::atomic<int> requestId_{0};    // 请求ID自增

    // 登录凭证（connect时保存，后续流程使用）
    Config config_;
    std::atomic<int> frontId_{0};
    std::atomic<int> sessionId_{0};

    // 登录状态跟踪
    std::atomic<bool> mdLoggedIn_{false};
    std::atomic<bool> tdLoggedIn_{false};
    QTimer* loginTimeoutTimer_ = nullptr;
    bool suppressDisconnectSignal_ = false;

    // 合约缓存（登录后查询一次，后续直接取）
    std::vector<ContractInfo> cachedContracts_;
    mutable std::mutex contractsMutex_;
    std::map<std::string, int> marketDataRefCounts_;
    mutable std::mutex marketDataMutex_;
    std::string currentTradingDay_;
    mutable std::mutex tradingDayMutex_;

public:
    std::vector<ContractInfo> cachedContracts() const {
        std::lock_guard<std::mutex> lock(contractsMutex_);
        return cachedContracts_;  // 返回副本，线程安全
    }
};

#endif // CTP_GATEWAY_H
