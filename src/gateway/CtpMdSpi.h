#ifndef CTP_MD_SPI_H
#define CTP_MD_SPI_H

#include "ThostFtdcMdApi.h"

class CtpGateway;

class CtpMdSpi : public CThostFtdcMdSpi {
public:
    explicit CtpMdSpi(CtpGateway* gateway);

    void OnFrontConnected() override;
    void OnFrontDisconnected(int nReason) override;
    void OnRspUserLogin(CThostFtdcRspUserLoginField* pRspUserLogin,
                        CThostFtdcRspInfoField* pRspInfo,
                        int nRequestID, bool bIsLast) override;
    void OnRspSubMarketData(CThostFtdcSpecificInstrumentField* pSpecificInstrument,
                            CThostFtdcRspInfoField* pRspInfo,
                            int nRequestID, bool bIsLast) override;
    void OnRtnDepthMarketData(CThostFtdcDepthMarketDataField* pDepthMarketData) override;

private:
    CtpGateway* gateway_;
};

#endif // CTP_MD_SPI_H
