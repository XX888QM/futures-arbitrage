#include "CtpGateway.h"
#include "CtpMdSpi.h"
#include "CtpTdSpi.h"

#include <QDebug>
#include <QDir>
#include <QMetaObject>
#include <QThread>
#include <cstring>
#include <cstdlib>

CtpGateway::CtpGateway(QObject* parent)
    : QObject(parent)
{
    loginTimeoutTimer_ = new QTimer(this);
    loginTimeoutTimer_->setSingleShot(true);
    QObject::connect(loginTimeoutTimer_, &QTimer::timeout, this, [this]() {
        if (mdLoggedIn_ && tdLoggedIn_) {
            return;
        }

        qDebug() << "[Gateway] 连接/登录超时，自动断开";
        disconnect();
        failLogin(QString::fromUtf8("连接超时，请检查前置地址、网络或交易时段"));
    });
}

CtpGateway::~CtpGateway()
{
    disconnect();
}

QString CtpGateway::currentTradingDay() const
{
    std::lock_guard<std::mutex> lock(tradingDayMutex_);
    return QString::fromStdString(currentTradingDay_);
}

// ===========================================================================
// 连接与登录
// ===========================================================================

void CtpGateway::connect(const Config& config)
{
    // 先清理旧连接，防止重连时内存泄漏
    suppressDisconnectSignal_ = true;
    disconnect();
    suppressDisconnectSignal_ = false;

    config_ = config;
    mdLoggedIn_ = false;
    tdLoggedIn_ = false;
    {
        std::lock_guard<std::mutex> lock(tradingDayMutex_);
        currentTradingDay_.clear();
    }
    loginTimeoutTimer_->start(15000);

    // 创建 flow 目录
    QDir().mkpath("md_flow");
    QDir().mkpath("td_flow");

    // ===== 创建行情 API =====
    mdApi_ = CThostFtdcMdApi::CreateFtdcMdApi("md_flow//");
    if (!mdApi_) {
        qDebug() << "[Gateway] 创建行情API失败";
        failLogin(QStringLiteral("创建行情API失败"));
        return;
    }

    mdSpi_ = new CtpMdSpi(this);
    mdApi_->RegisterSpi(mdSpi_);

    // 注册行情前置地址（需要非const char*）
    std::string mdFront = config_.mdFront;
    mdApi_->RegisterFront(const_cast<char*>(mdFront.c_str()));

    qDebug() << "[Gateway] 行情前置:" << QString::fromStdString(mdFront);
    mdApi_->Init();

    // ===== 创建交易 API =====
    tdApi_ = CThostFtdcTraderApi::CreateFtdcTraderApi("td_flow//");
    if (!tdApi_) {
        qDebug() << "[Gateway] 创建交易API失败";
        // 清理已创建的行情API，防止泄漏
        if (mdApi_) {
            mdApi_->RegisterSpi(nullptr);
            mdApi_->Release();
            mdApi_ = nullptr;
        }
        delete mdSpi_;
        mdSpi_ = nullptr;
        failLogin(QStringLiteral("创建交易API失败"));
        return;
    }

    tdSpi_ = new CtpTdSpi(this);
    tdApi_->RegisterSpi(tdSpi_);

    // 订阅私有流和公共流（从头开始接收）
    tdApi_->SubscribePrivateTopic(THOST_TERT_QUICK);
    tdApi_->SubscribePublicTopic(THOST_TERT_QUICK);

    // 注册交易前置地址
    std::string tdFront = config_.tdFront;
    tdApi_->RegisterFront(const_cast<char*>(tdFront.c_str()));

    qDebug() << "[Gateway] 交易前置:" << QString::fromStdString(tdFront);
    tdApi_->Init();
}

void CtpGateway::disconnect()
{
    const bool hadLoggedIn = mdLoggedIn_ || tdLoggedIn_;
    stopLoginTimeout();

    if (mdApi_) {
        mdApi_->RegisterSpi(nullptr);
        mdApi_->Release();
        mdApi_ = nullptr;
    }
    if (tdApi_) {
        tdApi_->RegisterSpi(nullptr);
        tdApi_->Release();
        tdApi_ = nullptr;
    }

    delete mdSpi_;
    mdSpi_ = nullptr;
    delete tdSpi_;
    tdSpi_ = nullptr;

    mdLoggedIn_ = false;
    tdLoggedIn_ = false;
    {
        std::lock_guard<std::mutex> lock(tradingDayMutex_);
        currentTradingDay_.clear();
    }

    qDebug() << "[Gateway] 已断开连接";
    if (hadLoggedIn && !suppressDisconnectSignal_) {
        emit disconnected();
    }
}

// ===========================================================================
// 行情接口
// ===========================================================================

void CtpGateway::subscribe(const std::string& instrumentId)
{
    if (instrumentId.empty()) {
        return;
    }

    bool shouldSend = false;
    {
        std::lock_guard<std::mutex> lock(marketDataMutex_);
        int& refCount = marketDataRefCounts_[instrumentId];
        ++refCount;
        shouldSend = (refCount == 1);
    }

    if (shouldSend) {
        sendSubscribeRequest(instrumentId);
    }
}

void CtpGateway::unsubscribe(const std::string& instrumentId)
{
    if (instrumentId.empty()) {
        return;
    }

    bool shouldSend = false;
    {
        std::lock_guard<std::mutex> lock(marketDataMutex_);
        auto it = marketDataRefCounts_.find(instrumentId);
        if (it == marketDataRefCounts_.end()) {
            return;
        }

        --it->second;
        if (it->second <= 0) {
            marketDataRefCounts_.erase(it);
            shouldSend = true;
        }
    }

    if (shouldSend) {
        sendUnsubscribeRequest(instrumentId);
    }
}

void CtpGateway::sendSubscribeRequest(const std::string& instrumentId)
{
    if (!mdApi_ || !mdLoggedIn_) {
        return;
    }

    char* instruments[1];
    std::string id = instrumentId;
    instruments[0] = const_cast<char*>(id.c_str());

    int ret = mdApi_->SubscribeMarketData(instruments, 1);
    if (ret != 0) {
        qDebug() << "[Gateway] 订阅行情失败, ret:" << ret
                 << "合约:" << QString::fromStdString(instrumentId);
    }
}

void CtpGateway::sendUnsubscribeRequest(const std::string& instrumentId)
{
    if (!mdApi_ || !mdLoggedIn_) {
        return;
    }

    char* instruments[1];
    std::string id = instrumentId;
    instruments[0] = const_cast<char*>(id.c_str());

    int ret = mdApi_->UnSubscribeMarketData(instruments, 1);
    if (ret != 0) {
        qDebug() << "[Gateway] 退订行情失败, ret:" << ret
                 << "合约:" << QString::fromStdString(instrumentId);
    }
}

std::vector<std::string> CtpGateway::currentSubscriptionIds() const
{
    std::lock_guard<std::mutex> lock(marketDataMutex_);
    std::vector<std::string> ids;
    ids.reserve(marketDataRefCounts_.size());
    for (const auto& [instrumentId, refCount] : marketDataRefCounts_) {
        if (refCount > 0) {
            ids.push_back(instrumentId);
        }
    }
    return ids;
}

// ===========================================================================
// 交易接口
// ===========================================================================

int CtpGateway::sendOrder(const OrderRequest& req)
{
    if (!tdApi_) {
        qDebug() << "[Gateway] 交易API未初始化，无法报单";
        return -1;
    }

    // 自增报单引用
    int ref = orderRef_.fetch_add(1) + 1;

    CThostFtdcInputOrderField order;
    std::memset(&order, 0, sizeof(order));

    // 基本字段
    std::strncpy(order.BrokerID, config_.brokerId.c_str(), sizeof(order.BrokerID) - 1);
    std::strncpy(order.InvestorID, config_.userId.c_str(), sizeof(order.InvestorID) - 1);
    std::strncpy(order.InstrumentID, req.instrumentId.c_str(), sizeof(order.InstrumentID) - 1);
    std::strncpy(order.UserID, config_.userId.c_str(), sizeof(order.UserID) - 1);

    // 报单引用（转字符串）
    std::snprintf(order.OrderRef, sizeof(order.OrderRef), "%d", ref);

    // 价格类型：限价
    order.OrderPriceType = THOST_FTDC_OPT_LimitPrice;

    // 方向
    order.Direction = req.direction;

    // 开平标志
    order.CombOffsetFlag[0] = req.offsetFlag;

    // 投机套保标志：投机
    order.CombHedgeFlag[0] = THOST_FTDC_HF_Speculation;

    // 价格和数量
    order.LimitPrice = req.price;
    order.VolumeTotalOriginal = req.volume;

    // 有效期类型：当日有效
    order.TimeCondition = THOST_FTDC_TC_GFD;

    // 成交量类型：任意数量
    order.VolumeCondition = THOST_FTDC_VC_AV;

    // 最小成交量
    order.MinVolume = 1;

    // 触发条件：立即
    order.ContingentCondition = THOST_FTDC_CC_Immediately;

    // 止损价
    order.StopPrice = 0;

    // 强平原因：非强平
    order.ForceCloseReason = THOST_FTDC_FCC_NotForceClose;

    // 自动挂起
    order.IsAutoSuspend = 0;

    int requestId = nextRequestId();
    order.RequestID = requestId;

    int ret = tdApi_->ReqOrderInsert(&order, requestId);
    if (ret != 0) {
        qDebug() << "[Gateway] 报单请求发送失败, ret:" << ret
                 << "合约:" << QString::fromStdString(req.instrumentId)
                 << "OrderRef:" << ref;
        emit orderError(ref, QString("报单请求发送失败, ret=%1").arg(ret));
        return -1;
    }

    qDebug() << "[Gateway] 报单已发送, 合约:" << QString::fromStdString(req.instrumentId)
             << "方向:" << req.direction
             << "开平:" << req.offsetFlag
             << "价格:" << req.price
             << "数量:" << req.volume
             << "OrderRef:" << ref;

    return ref;
}

void CtpGateway::cancelOrder(const std::string& exchangeId,
                              const std::string& orderSysId)
{
    if (!tdApi_) {
        qDebug() << "[Gateway] 交易API未初始化，无法撤单";
        return;
    }

    CThostFtdcInputOrderActionField action;
    std::memset(&action, 0, sizeof(action));

    std::strncpy(action.BrokerID, config_.brokerId.c_str(), sizeof(action.BrokerID) - 1);
    std::strncpy(action.InvestorID, config_.userId.c_str(), sizeof(action.InvestorID) - 1);
    std::strncpy(action.ExchangeID, exchangeId.c_str(), sizeof(action.ExchangeID) - 1);
    std::strncpy(action.OrderSysID, orderSysId.c_str(), sizeof(action.OrderSysID) - 1);

    action.ActionFlag = THOST_FTDC_AF_Delete;

    action.FrontID   = frontId_;
    action.SessionID = sessionId_;

    int requestId = nextRequestId();
    action.RequestID = requestId;

    int ret = tdApi_->ReqOrderAction(&action, requestId);
    if (ret != 0) {
        qDebug() << "[Gateway] 撤单请求发送失败, ret:" << ret
                 << "ExchangeID:" << QString::fromStdString(exchangeId)
                 << "OrderSysID:" << QString::fromStdString(orderSysId);
    } else {
        qDebug() << "[Gateway] 撤单已发送, ExchangeID:" << QString::fromStdString(exchangeId)
                 << "OrderSysID:" << QString::fromStdString(orderSysId);
    }
}

// ===========================================================================
// 查询接口
// ===========================================================================

void CtpGateway::queryInstruments()
{
    if (!tdApi_) {
        qDebug() << "[Gateway] 交易API未初始化，无法查询合约";
        return;
    }

    CThostFtdcQryInstrumentField qry;
    std::memset(&qry, 0, sizeof(qry));

    int requestId = nextRequestId();
    int ret = tdApi_->ReqQryInstrument(&qry, requestId);
    if (ret != 0) {
        qDebug() << "[Gateway] 查询合约请求发送失败, ret:" << ret;
    } else {
        qDebug() << "[Gateway] 查询合约请求已发送";
    }
}

void CtpGateway::queryPositions()
{
    if (!tdApi_) {
        qDebug() << "[Gateway] 交易API未初始化，无法查询持仓";
        return;
    }

    CThostFtdcQryInvestorPositionField qry;
    std::memset(&qry, 0, sizeof(qry));

    std::strncpy(qry.BrokerID, config_.brokerId.c_str(), sizeof(qry.BrokerID) - 1);
    std::strncpy(qry.InvestorID, config_.userId.c_str(), sizeof(qry.InvestorID) - 1);

    int requestId = nextRequestId();
    int ret = tdApi_->ReqQryInvestorPosition(&qry, requestId);
    if (ret != 0) {
        qDebug() << "[Gateway] 查询持仓请求发送失败, ret:" << ret;
    } else {
        qDebug() << "[Gateway] 查询持仓请求已发送";
    }
}

void CtpGateway::queryAccount()
{
    if (!tdApi_ || !tdLoggedIn_) {
        qDebug() << "[Gateway] 交易API未初始化，无法查询资金";
        return;
    }

    CThostFtdcQryTradingAccountField qry;
    std::memset(&qry, 0, sizeof(qry));

    std::strncpy(qry.BrokerID, config_.brokerId.c_str(), sizeof(qry.BrokerID) - 1);
    std::strncpy(qry.InvestorID, config_.userId.c_str(), sizeof(qry.InvestorID) - 1);

    int requestId = nextRequestId();
    int ret = tdApi_->ReqQryTradingAccount(&qry, requestId);
    if (ret != 0) {
        qDebug() << "[Gateway] 查询资金请求发送失败, ret:" << ret;
    } else {
        qDebug() << "[Gateway] 查询资金请求已发送";
    }
}

// ===========================================================================
// 内部登录流程回调
// ===========================================================================

void CtpGateway::onMdFrontConnected()
{
    // 行情登录不需要认证，直接 ReqUserLogin
    CThostFtdcReqUserLoginField loginField;
    std::memset(&loginField, 0, sizeof(loginField));

    std::strncpy(loginField.BrokerID, config_.brokerId.c_str(), sizeof(loginField.BrokerID) - 1);
    std::strncpy(loginField.UserID, config_.userId.c_str(), sizeof(loginField.UserID) - 1);
    std::strncpy(loginField.Password, config_.password.c_str(), sizeof(loginField.Password) - 1);

    int ret = mdApi_->ReqUserLogin(&loginField, nextRequestId());
    if (ret != 0) {
        qDebug() << "[Gateway] 行情登录请求发送失败, ret:" << ret;
        failLogin(QString("行情登录请求发送失败, ret=%1").arg(ret));
    }
}

void CtpGateway::onMdLoginSuccess()
{
    mdLoggedIn_ = true;
    qDebug() << "[Gateway] 行情登录完成";

    for (const auto& instrumentId : currentSubscriptionIds()) {
        sendSubscribeRequest(instrumentId);
    }

    // 行情和交易都登录成功后通知上层
    if (mdLoggedIn_ && tdLoggedIn_) {
        stopLoginTimeout();
        emit loginSuccess();
    }
}

void CtpGateway::onTdFrontConnected()
{
    // 交易前置连接成功 → 发送认证请求
    CThostFtdcReqAuthenticateField authField;
    std::memset(&authField, 0, sizeof(authField));

    std::strncpy(authField.BrokerID, config_.brokerId.c_str(), sizeof(authField.BrokerID) - 1);
    std::strncpy(authField.UserID, config_.userId.c_str(), sizeof(authField.UserID) - 1);
    std::strncpy(authField.AppID, config_.appId.c_str(), sizeof(authField.AppID) - 1);
    std::strncpy(authField.AuthCode, config_.authCode.c_str(), sizeof(authField.AuthCode) - 1);

    int ret = tdApi_->ReqAuthenticate(&authField, nextRequestId());
    if (ret != 0) {
        qDebug() << "[Gateway] 认证请求发送失败, ret:" << ret;
        failLogin(QString("认证请求发送失败, ret=%1").arg(ret));
    }
}

void CtpGateway::onTdAuthenticated()
{
    // 认证成功 → 发送登录请求
    CThostFtdcReqUserLoginField loginField;
    std::memset(&loginField, 0, sizeof(loginField));

    std::strncpy(loginField.BrokerID, config_.brokerId.c_str(), sizeof(loginField.BrokerID) - 1);
    std::strncpy(loginField.UserID, config_.userId.c_str(), sizeof(loginField.UserID) - 1);
    std::strncpy(loginField.Password, config_.password.c_str(), sizeof(loginField.Password) - 1);

    int ret = tdApi_->ReqUserLogin(&loginField, nextRequestId());
    if (ret != 0) {
        qDebug() << "[Gateway] 交易登录请求发送失败, ret:" << ret;
        failLogin(QString("交易登录请求发送失败, ret=%1").arg(ret));
    }
}

void CtpGateway::onTdLoginSuccess(int frontId, int sessionId,
                                  const char* maxOrderRef,
                                  const char* tradingDay)
{
    frontId_   = frontId;
    sessionId_ = sessionId;
    {
        std::lock_guard<std::mutex> lock(tradingDayMutex_);
        currentTradingDay_ = tradingDay ? tradingDay : "";
    }

    // 初始化 orderRef 为服务器返回的最大值
    if (maxOrderRef && maxOrderRef[0] != '\0') {
        int serverMaxRef = std::atoi(maxOrderRef);
        // 使用 CAS 确保只增不减
        int current = orderRef_.load();
        while (current < serverMaxRef) {
            if (orderRef_.compare_exchange_weak(current, serverMaxRef)) {
                break;
            }
        }
    }

    qDebug() << "[Gateway] 交易登录完成, FrontID:" << frontId_
             << "SessionID:" << sessionId_
             << "TradingDay:" << currentTradingDay()
             << "OrderRef起始:" << orderRef_.load();

    // 登录成功 → 确认结算单
    CThostFtdcSettlementInfoConfirmField confirmField;
    std::memset(&confirmField, 0, sizeof(confirmField));

    std::strncpy(confirmField.BrokerID, config_.brokerId.c_str(), sizeof(confirmField.BrokerID) - 1);
    std::strncpy(confirmField.InvestorID, config_.userId.c_str(), sizeof(confirmField.InvestorID) - 1);

    int ret = tdApi_->ReqSettlementInfoConfirm(&confirmField, nextRequestId());
    if (ret != 0) {
        qDebug() << "[Gateway] 结算单确认请求发送失败, ret:" << ret;
    }
}

void CtpGateway::onSettlementConfirmed()
{
    tdLoggedIn_ = true;
    qDebug() << "[Gateway] 交易流程完成（认证→登录→结算确认）";

    // 自动查询合约和持仓
    queryInstruments();
    queryAccount();

    // 行情和交易都登录成功后通知上层
    if (mdLoggedIn_ && tdLoggedIn_) {
        stopLoginTimeout();
        emit loginSuccess();
    }
}

void CtpGateway::failLogin(const QString& reason)
{
    stopLoginTimeout();
    emit loginFailed(reason);
}

void CtpGateway::stopLoginTimeout()
{
    if (loginTimeoutTimer_) {
        if (loginTimeoutTimer_->thread() == QThread::currentThread()) {
            loginTimeoutTimer_->stop();
        } else {
            // 禁止 BlockingQueuedConnection：GUI 线程在 disconnect() 中等待
            // CTP 回调线程结束时，回调线程若再阻塞等 GUI 执行 stop 即互等死锁。
            // timeout 槽自带"已登录则忽略"判断，stop 排队晚到无副作用。
            QMetaObject::invokeMethod(loginTimeoutTimer_, "stop",
                                      Qt::QueuedConnection);
        }
    }
}

// ===========================================================================
// 工具方法
// ===========================================================================

int CtpGateway::nextRequestId()
{
    return requestId_.fetch_add(1) + 1;
}
