#include "CtpTdSpi.h"
#include "CtpGateway.h"

#include <QDebug>
#include <cstring>

CtpTdSpi::CtpTdSpi(CtpGateway* gateway)
    : gateway_(gateway)
{
}

// ===== 连接回调 =====

void CtpTdSpi::OnFrontConnected()
{
    qDebug() << "[TdSpi] 交易前置已连接，开始认证...";
    gateway_->onTdFrontConnected();
}

void CtpTdSpi::OnFrontDisconnected(int nReason)
{
    gateway_->tdLoggedIn_ = false;
    qDebug() << "[TdSpi] 交易前置断开, reason:" << nReason;
    emit gateway_->disconnected();
}

// ===== 认证回调 =====

void CtpTdSpi::OnRspAuthenticate(CThostFtdcRspAuthenticateField* pRspAuthenticateField,
                                  CThostFtdcRspInfoField* pRspInfo,
                                  int nRequestID, bool bIsLast)
{
    if (pRspInfo && pRspInfo->ErrorID != 0) {
        qDebug() << "[TdSpi] 认证失败, ErrorID:" << pRspInfo->ErrorID
                 << "ErrorMsg:" << QString::fromLocal8Bit(pRspInfo->ErrorMsg).toUtf8().constData();
        gateway_->failLogin(
            QString("认证失败: %1").arg(QString::fromLocal8Bit(pRspInfo->ErrorMsg).toUtf8().constData()));
        return;
    }

    qDebug() << "[TdSpi] 认证成功，开始登录...";
    gateway_->onTdAuthenticated();
}

// ===== 登录回调 =====

void CtpTdSpi::OnRspUserLogin(CThostFtdcRspUserLoginField* pRspUserLogin,
                               CThostFtdcRspInfoField* pRspInfo,
                               int nRequestID, bool bIsLast)
{
    if (pRspInfo && pRspInfo->ErrorID != 0) {
        qDebug() << "[TdSpi] 交易登录失败, ErrorID:" << pRspInfo->ErrorID
                 << "ErrorMsg:" << QString::fromLocal8Bit(pRspInfo->ErrorMsg).toUtf8().constData();
        gateway_->failLogin(
            QString("交易登录失败: %1").arg(QString::fromLocal8Bit(pRspInfo->ErrorMsg).toUtf8().constData()));
        return;
    }

    if (pRspUserLogin) {
        qDebug() << "[TdSpi] 交易登录成功, TradingDay:" << pRspUserLogin->TradingDay
                 << "FrontID:" << pRspUserLogin->FrontID
                 << "SessionID:" << pRspUserLogin->SessionID
                 << "MaxOrderRef:" << pRspUserLogin->MaxOrderRef;
        gateway_->onTdLoginSuccess(pRspUserLogin->FrontID,
                                   pRspUserLogin->SessionID,
                                   pRspUserLogin->MaxOrderRef,
                                   pRspUserLogin->TradingDay);
    }
}

// ===== 结算单确认回调 =====

void CtpTdSpi::OnRspSettlementInfoConfirm(CThostFtdcSettlementInfoConfirmField* pSettlementInfoConfirm,
                                           CThostFtdcRspInfoField* pRspInfo,
                                           int nRequestID, bool bIsLast)
{
    if (pRspInfo && pRspInfo->ErrorID != 0) {
        qDebug() << "[TdSpi] 结算单确认失败, ErrorID:" << pRspInfo->ErrorID
                 << "ErrorMsg:" << QString::fromLocal8Bit(pRspInfo->ErrorMsg).toUtf8().constData();
        gateway_->failLogin(
            QString::fromUtf8("结算单确认失败: %1").arg(
                QString::fromLocal8Bit(pRspInfo->ErrorMsg)));
        return;
    }

    qDebug() << "[TdSpi] 结算单确认成功";
    gateway_->onSettlementConfirmed();
}

// ===== 合约查询回调 =====

void CtpTdSpi::OnRspQryInstrument(CThostFtdcInstrumentField* pInstrument,
                                   CThostFtdcRspInfoField* pRspInfo,
                                   int nRequestID, bool bIsLast)
{
    if (pRspInfo && pRspInfo->ErrorID != 0) {
        qDebug() << "[TdSpi] 查询合约失败, ErrorID:" << pRspInfo->ErrorID
                 << "ErrorMsg:" << QString::fromLocal8Bit(pRspInfo->ErrorMsg).toUtf8().constData();
        if (bIsLast) {
            contractBuffer_.clear();
        }
        return;
    }

    // 累积合约信息
    if (pInstrument) {
        ContractInfo info;
        info.instrumentId  = pInstrument->InstrumentID;
        info.exchangeId    = pInstrument->ExchangeID;
        info.volumeMultiple = pInstrument->VolumeMultiple;
        info.priceTick     = pInstrument->PriceTick;
        info.minOrderVolume = std::max(1, pInstrument->MinLimitOrderVolume);
        // 涨跌停价在行情数据中获取，合约查询不提供
        info.upperLimit    = 0.0;
        info.lowerLimit    = 0.0;
        contractBuffer_.push_back(info);
    }

    // 最后一条，一次性通知
    if (bIsLast) {
        qDebug() << "[TdSpi] 合约查询完成, 共" << contractBuffer_.size() << "个合约";
        {
            std::lock_guard<std::mutex> lock(gateway_->contractsMutex_);
            gateway_->cachedContracts_ = contractBuffer_;
        }
        emit gateway_->instrumentsReady(contractBuffer_);
        contractBuffer_.clear();
    }
}

// ===== 持仓查询回调 =====

void CtpTdSpi::OnRspQryInvestorPosition(CThostFtdcInvestorPositionField* pInvestorPosition,
                                         CThostFtdcRspInfoField* pRspInfo,
                                         int nRequestID, bool bIsLast)
{
    if (pRspInfo && pRspInfo->ErrorID != 0) {
        qDebug() << "[TdSpi] 查询持仓失败, ErrorID:" << pRspInfo->ErrorID
                 << "ErrorMsg:" << QString::fromLocal8Bit(pRspInfo->ErrorMsg).toUtf8().constData();
        if (bIsLast) {
            positionBuffer_.clear();
        }
        return;
    }

    if (pInvestorPosition && pInvestorPosition->InstrumentID[0] != '\0') {
        // 查找是否已有该合约的持仓记录
        PositionData* existing = nullptr;
        for (auto& pos : positionBuffer_) {
            if (pos.instrumentId == pInvestorPosition->InstrumentID) {
                existing = &pos;
                break;
            }
        }

        if (!existing) {
            PositionData pos;
            pos.instrumentId = pInvestorPosition->InstrumentID;
            pos.longPos    = 0;
            pos.shortPos   = 0;
            pos.longToday  = 0;
            pos.shortToday = 0;
            positionBuffer_.push_back(pos);
            existing = &positionBuffer_.back();
        }

        // 按多空方向累积
        if (pInvestorPosition->PosiDirection == THOST_FTDC_PD_Long) {
            existing->longPos   += pInvestorPosition->Position;
            existing->longToday += pInvestorPosition->TodayPosition;
        } else if (pInvestorPosition->PosiDirection == THOST_FTDC_PD_Short) {
            existing->shortPos   += pInvestorPosition->Position;
            existing->shortToday += pInvestorPosition->TodayPosition;
        }
    }

    if (bIsLast) {
        qDebug() << "[TdSpi] 持仓查询完成, 共" << positionBuffer_.size() << "个合约有持仓";
        emit gateway_->positionsReady(positionBuffer_);
        positionBuffer_.clear();
    }
}

void CtpTdSpi::OnRspQryTradingAccount(CThostFtdcTradingAccountField* pTradingAccount,
                                      CThostFtdcRspInfoField* pRspInfo,
                                      int nRequestID, bool bIsLast)
{
    if (pRspInfo && pRspInfo->ErrorID != 0) {
        qDebug() << "[TdSpi] 查询资金失败, ErrorID:" << pRspInfo->ErrorID
                 << "ErrorMsg:" << QString::fromLocal8Bit(pRspInfo->ErrorMsg).toUtf8().constData();
        return;
    }

    if (!pTradingAccount || !bIsLast) {
        return;
    }

    TradingAccountData account;
    account.equity = pTradingAccount->Balance;
    account.available = pTradingAccount->Available;
    account.currMargin = pTradingAccount->CurrMargin;
    account.closeProfit = pTradingAccount->CloseProfit;
    account.positionProfit = pTradingAccount->PositionProfit;

    qDebug() << "[TdSpi] 资金查询完成, 权益:" << account.equity
             << "可用:" << account.available
             << "保证金:" << account.currMargin;

    emit gateway_->accountReady(account);
}

// ===== 报单回报 =====

void CtpTdSpi::OnRtnOrder(CThostFtdcOrderField* pOrder)
{
    if (!pOrder) {
        return;
    }

    OrderInfo info;
    info.orderSysId   = pOrder->OrderSysID;
    info.instrumentId = pOrder->InstrumentID;
    info.direction    = pOrder->Direction;
    info.offsetFlag   = pOrder->CombOffsetFlag[0];
    info.price        = pOrder->LimitPrice;
    info.volumeTotal  = pOrder->VolumeTotalOriginal;
    info.volumeTraded = pOrder->VolumeTraded;
    info.volumeRemain = pOrder->VolumeTotal;  // CTP中VolumeTotal是剩余量
    info.status       = pOrder->OrderStatus;
    info.orderRef     = std::atoi(pOrder->OrderRef);
    info.insertTime   = 0;  // 由上层根据需要补充

    qDebug() << "[TdSpi] 报单回报:" << pOrder->InstrumentID
             << "方向:" << pOrder->Direction
             << "状态:" << pOrder->OrderStatus
             << "已成:" << pOrder->VolumeTraded
             << "剩余:" << pOrder->VolumeTotal
             << "OrderRef:" << pOrder->OrderRef
             << "OrderSysID:" << pOrder->OrderSysID
             << "StatusMsg:" << QString::fromLocal8Bit(pOrder->StatusMsg);

    emit gateway_->orderUpdate(info);
}

// ===== 成交回报 =====

void CtpTdSpi::OnRtnTrade(CThostFtdcTradeField* pTrade)
{
    if (!pTrade) {
        return;
    }

    qDebug() << "[TdSpi] 成交回报:" << pTrade->InstrumentID
             << "方向:" << pTrade->Direction
             << "价格:" << pTrade->Price
             << "数量:" << pTrade->Volume
             << "TradeID:" << pTrade->TradeID;

    std::string instrumentId = pTrade->InstrumentID;
    char direction = pTrade->Direction;
    char offsetFlag = pTrade->OffsetFlag;
    double price = pTrade->Price;
    int volume = pTrade->Volume;
    int orderRef = std::atoi(pTrade->OrderRef);

    emit gateway_->tradeUpdate(instrumentId, direction, offsetFlag, price, volume, orderRef);
}

// ===== 报单被柜台拒绝（CTP前置返回） =====

void CtpTdSpi::OnRspOrderInsert(CThostFtdcInputOrderField* pInputOrder,
                                 CThostFtdcRspInfoField* pRspInfo,
                                 int nRequestID, bool bIsLast)
{
    if (!pInputOrder) {
        return;
    }

    int orderRef = std::atoi(pInputOrder->OrderRef);
    QString reason;
    if (pRspInfo) {
        reason = QString::fromUtf8("柜台拒绝报单[%1]: %2")
                     .arg(pRspInfo->ErrorID)
                     .arg(QString::fromLocal8Bit(pRspInfo->ErrorMsg));
    } else {
        reason = QString::fromUtf8("柜台拒绝报单: 未知原因");
    }

    qDebug() << "[TdSpi]" << reason << "OrderRef:" << pInputOrder->OrderRef
             << "合约:" << pInputOrder->InstrumentID;

    emit gateway_->orderError(orderRef, reason);
}

// ===== 报单被交易所拒绝 =====

void CtpTdSpi::OnErrRtnOrderInsert(CThostFtdcInputOrderField* pInputOrder,
                                    CThostFtdcRspInfoField* pRspInfo)
{
    if (!pInputOrder) {
        return;
    }

    int orderRef = std::atoi(pInputOrder->OrderRef);
    QString reason;
    if (pRspInfo) {
        reason = QString::fromUtf8("交易所拒绝报单[%1]: %2")
                     .arg(pRspInfo->ErrorID)
                     .arg(QString::fromLocal8Bit(pRspInfo->ErrorMsg));
    } else {
        reason = QString::fromUtf8("交易所拒绝报单: 未知原因");
    }

    qDebug() << "[TdSpi]" << reason << "OrderRef:" << pInputOrder->OrderRef
             << "合约:" << pInputOrder->InstrumentID;

    emit gateway_->orderError(orderRef, reason);
}

// ===== 撤单回调 =====

void CtpTdSpi::OnRspOrderAction(CThostFtdcInputOrderActionField* pInputOrderAction,
                                 CThostFtdcRspInfoField* pRspInfo,
                                 int nRequestID, bool bIsLast)
{
    if (pRspInfo && pRspInfo->ErrorID != 0) {
        qDebug() << "[TdSpi] 柜台拒绝撤单, ErrorID:" << pRspInfo->ErrorID
                 << "ErrorMsg:" << QString::fromLocal8Bit(pRspInfo->ErrorMsg);
        if (pInputOrderAction) {
            int orderRef = std::atoi(pInputOrderAction->OrderRef);
            emit gateway_->orderError(orderRef,
                QString::fromUtf8("柜台拒绝撤单: %1").arg(
                    QString::fromLocal8Bit(pRspInfo->ErrorMsg)));
        }
    }
}

// ===== 交易所拒绝撤单 =====

void CtpTdSpi::OnErrRtnOrderAction(CThostFtdcOrderActionField* pOrderAction,
                                    CThostFtdcRspInfoField* pRspInfo)
{
    QString reason;
    if (pRspInfo) {
        reason = QString::fromUtf8("交易所拒绝撤单[%1]: %2")
                     .arg(pRspInfo->ErrorID)
                     .arg(QString::fromLocal8Bit(pRspInfo->ErrorMsg));
    } else {
        reason = QString::fromUtf8("交易所拒绝撤单: 未知原因");
    }

    qDebug() << "[TdSpi]" << reason;

    if (pOrderAction) {
        int orderRef = std::atoi(pOrderAction->OrderRef);
        emit gateway_->orderError(orderRef, reason);
    }
}
