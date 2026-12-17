#include "CtpMdSpi.h"
#include "CtpGateway.h"

#include <QDebug>
#include <cfloat>
#include <cmath>

namespace {

bool isValidQuotePrice(double price)
{
    return std::isfinite(price) && price > 0.0 && price < DBL_MAX * 0.9;
}

double sanitizeQuotePrice(double price)
{
    return isValidQuotePrice(price) ? price : 0.0;
}

} // namespace

CtpMdSpi::CtpMdSpi(CtpGateway* gateway)
    : gateway_(gateway)
{
}

void CtpMdSpi::OnFrontConnected()
{
    qDebug() << "[MdSpi] 行情前置已连接，开始登录...";
    gateway_->onMdFrontConnected();
}

void CtpMdSpi::OnFrontDisconnected(int nReason)
{
    gateway_->mdLoggedIn_ = false;
    qDebug() << "[MdSpi] 行情前置断开, reason:" << nReason;
    emit gateway_->disconnected();
}

void CtpMdSpi::OnRspUserLogin(CThostFtdcRspUserLoginField* pRspUserLogin,
                               CThostFtdcRspInfoField* pRspInfo,
                               int nRequestID, bool bIsLast)
{
    if (pRspInfo && pRspInfo->ErrorID != 0) {
        qDebug() << "[MdSpi] 行情登录失败, ErrorID:" << pRspInfo->ErrorID
                 << "ErrorMsg:" << QString::fromLocal8Bit(pRspInfo->ErrorMsg).toUtf8().constData();
        gateway_->failLogin(
            QString("行情登录失败: %1").arg(QString::fromLocal8Bit(pRspInfo->ErrorMsg).toUtf8().constData()));
        return;
    }

    qDebug() << "[MdSpi] 行情登录成功, TradingDay:"
             << (pRspUserLogin ? pRspUserLogin->TradingDay : "N/A");
    gateway_->onMdLoginSuccess();
}

void CtpMdSpi::OnRspSubMarketData(CThostFtdcSpecificInstrumentField* pSpecificInstrument,
                                   CThostFtdcRspInfoField* pRspInfo,
                                   int nRequestID, bool bIsLast)
{
    if (pRspInfo && pRspInfo->ErrorID != 0) {
        qDebug() << "[MdSpi] 订阅行情失败, ErrorID:" << pRspInfo->ErrorID
                 << "ErrorMsg:" << QString::fromLocal8Bit(pRspInfo->ErrorMsg).toUtf8().constData();
        return;
    }

    if (pSpecificInstrument) {
        qDebug() << "[MdSpi] 订阅成功:" << pSpecificInstrument->InstrumentID;
    }
}

void CtpMdSpi::OnRtnDepthMarketData(CThostFtdcDepthMarketDataField* pData)
{
    if (!pData) {
        return;
    }

    TickData tick;
    tick.instrumentId = pData->InstrumentID;
    tick.lastPrice    = pData->LastPrice;
    tick.bidPrice1    = sanitizeQuotePrice(pData->BidPrice1);
    tick.bidVolume1   = tick.bidPrice1 > 0.0 ? pData->BidVolume1 : 0;
    tick.askPrice1    = sanitizeQuotePrice(pData->AskPrice1);
    tick.askVolume1   = tick.askPrice1 > 0.0 ? pData->AskVolume1 : 0;
    tick.updateTime   = pData->UpdateTime;
    tick.updateMillisec = pData->UpdateMillisec;

    // 涨跌停价异常处理：DBL_MAX 或 0 视为无效
    if (pData->UpperLimitPrice >= DBL_MAX * 0.9 || pData->UpperLimitPrice <= 0) {
        tick.upperLimit = 0.0;  // 标记为无效
    } else {
        tick.upperLimit = pData->UpperLimitPrice;
    }

    if (pData->LowerLimitPrice >= DBL_MAX * 0.9 || pData->LowerLimitPrice <= 0) {
        tick.lowerLimit = 0.0;  // 标记为无效
    } else {
        tick.lowerLimit = pData->LowerLimitPrice;
    }

    // 价格异常检查：仅过滤NaN/Inf/DBL_MAX，不过滤0价格
    if (std::isnan(tick.lastPrice) || std::isinf(tick.lastPrice)
        || tick.lastPrice >= DBL_MAX * 0.9) {
        return;
    }

    // 行情回调频率很高，逐 tick 写 debug.log 会明显拖慢多策略场景。
    emit gateway_->tickArrived(tick);
}
