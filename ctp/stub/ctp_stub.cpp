/**
 * CTP API Stub 实现
 * 仅用于 macOS/Linux 编译验证，不可实际运行。
 * Windows 上使用真实的 CTP dll/lib，不需要此文件。
 *
 * 所有纯虚函数签名严格与官方头文件一致：
 *   - ThostFtdcMdApi.h
 *   - ThostFtdcTraderApi.h
 */

#include "../include/ThostFtdcMdApi.h"
#include "../include/ThostFtdcTraderApi.h"

// ============================================================
// StubMdApi — 继承 CThostFtdcMdApi，实现全部纯虚函数
// ============================================================
class StubMdApi : public CThostFtdcMdApi {
public:
    void Release() override {}
    void Init() override {}
    int  Join() override { return 0; }
    const char *GetTradingDay() override { return ""; }
    void RegisterFront(char *pszFrontAddress) override {}
    void RegisterNameServer(char *pszNsAddress) override {}
    void RegisterFensUserInfo(CThostFtdcFensUserInfoField *pFensUserInfo) override {}
    void RegisterSpi(CThostFtdcMdSpi *pSpi) override {}
    int  SubscribeMarketData(char *ppInstrumentID[], int nCount) override { return 0; }
    int  UnSubscribeMarketData(char *ppInstrumentID[], int nCount) override { return 0; }
    int  SubscribeForQuoteRsp(char *ppInstrumentID[], int nCount) override { return 0; }
    int  UnSubscribeForQuoteRsp(char *ppInstrumentID[], int nCount) override { return 0; }
    int  ReqUserLogin(CThostFtdcReqUserLoginField *pReqUserLoginField, int nRequestID) override { return 0; }
    int  ReqUserLogout(CThostFtdcUserLogoutField *pUserLogout, int nRequestID) override { return 0; }
    int  ReqQryMulticastInstrument(CThostFtdcQryMulticastInstrumentField *pQryMulticastInstrument, int nRequestID) override { return 0; }
};

// --- MdApi 静态方法 ---

CThostFtdcMdApi *CThostFtdcMdApi::CreateFtdcMdApi(const char *pszFlowPath, const bool bIsUsingUdp, const bool bIsMulticast, bool bIsProductionMode)
{
    return new StubMdApi();
}

const char *CThostFtdcMdApi::GetApiVersion()
{
    return "CTP Stub (macOS/Linux build only)";
}

// ============================================================
// StubTraderApi — 继承 CThostFtdcTraderApi，实现全部纯虚函数
// ============================================================
class StubTraderApi : public CThostFtdcTraderApi {
public:
    // --- 基础生命周期 ---
    void Release() override {}
    void Init() override {}
    int  Join() override { return 0; }
    const char *GetTradingDay() override { return ""; }
    void GetFrontInfo(CThostFtdcFrontInfoField *pFrontInfo) override {}
    void RegisterFront(char *pszFrontAddress) override {}
    void RegisterNameServer(char *pszNsAddress) override {}
    void RegisterFensUserInfo(CThostFtdcFensUserInfoField *pFensUserInfo) override {}
    void RegisterSpi(CThostFtdcTraderSpi *pSpi) override {}
    void SubscribePrivateTopic(THOST_TE_RESUME_TYPE nResumeType) override {}
    void SubscribePublicTopic(THOST_TE_RESUME_TYPE nResumeType) override {}

    // --- 认证与登录 ---
    int ReqAuthenticate(CThostFtdcReqAuthenticateField *pReqAuthenticateField, int nRequestID) override { return 0; }
    int RegisterUserSystemInfo(CThostFtdcUserSystemInfoField *pUserSystemInfo) override { return 0; }
    int SubmitUserSystemInfo(CThostFtdcUserSystemInfoField *pUserSystemInfo) override { return 0; }
    int RegisterWechatUserSystemInfo(CThostFtdcWechatUserSystemInfoField *pUserSystemInfo) override { return 0; }
    int SubmitWechatUserSystemInfo(CThostFtdcWechatUserSystemInfoField *pUserSystemInfo) override { return 0; }
    int ReqUserLogin(CThostFtdcReqUserLoginField *pReqUserLoginField, int nRequestID) override { return 0; }
    int ReqUserLogout(CThostFtdcUserLogoutField *pUserLogout, int nRequestID) override { return 0; }
    int ReqUserPasswordUpdate(CThostFtdcUserPasswordUpdateField *pUserPasswordUpdate, int nRequestID) override { return 0; }
    int ReqTradingAccountPasswordUpdate(CThostFtdcTradingAccountPasswordUpdateField *pTradingAccountPasswordUpdate, int nRequestID) override { return 0; }
    int ReqUserAuthMethod(CThostFtdcReqUserAuthMethodField *pReqUserAuthMethod, int nRequestID) override { return 0; }
    int ReqGenUserCaptcha(CThostFtdcReqGenUserCaptchaField *pReqGenUserCaptcha, int nRequestID) override { return 0; }
    int ReqGenUserText(CThostFtdcReqGenUserTextField *pReqGenUserText, int nRequestID) override { return 0; }
    int ReqUserLoginWithCaptcha(CThostFtdcReqUserLoginWithCaptchaField *pReqUserLoginWithCaptcha, int nRequestID) override { return 0; }
    int ReqUserLoginWithText(CThostFtdcReqUserLoginWithTextField *pReqUserLoginWithText, int nRequestID) override { return 0; }
    int ReqUserLoginWithOTP(CThostFtdcReqUserLoginWithOTPField *pReqUserLoginWithOTP, int nRequestID) override { return 0; }

    // --- 报单相关 ---
    int ReqOrderInsert(CThostFtdcInputOrderField *pInputOrder, int nRequestID) override { return 0; }
    int ReqParkedOrderInsert(CThostFtdcParkedOrderField *pParkedOrder, int nRequestID) override { return 0; }
    int ReqParkedOrderAction(CThostFtdcParkedOrderActionField *pParkedOrderAction, int nRequestID) override { return 0; }
    int ReqOrderAction(CThostFtdcInputOrderActionField *pInputOrderAction, int nRequestID) override { return 0; }
    int ReqQryMaxOrderVolume(CThostFtdcQryMaxOrderVolumeField *pQryMaxOrderVolume, int nRequestID) override { return 0; }
    int ReqSettlementInfoConfirm(CThostFtdcSettlementInfoConfirmField *pSettlementInfoConfirm, int nRequestID) override { return 0; }
    int ReqRemoveParkedOrder(CThostFtdcRemoveParkedOrderField *pRemoveParkedOrder, int nRequestID) override { return 0; }
    int ReqRemoveParkedOrderAction(CThostFtdcRemoveParkedOrderActionField *pRemoveParkedOrderAction, int nRequestID) override { return 0; }

    // --- 执行宣告 ---
    int ReqExecOrderInsert(CThostFtdcInputExecOrderField *pInputExecOrder, int nRequestID) override { return 0; }
    int ReqExecOrderAction(CThostFtdcInputExecOrderActionField *pInputExecOrderAction, int nRequestID) override { return 0; }

    // --- 询价与报价 ---
    int ReqForQuoteInsert(CThostFtdcInputForQuoteField *pInputForQuote, int nRequestID) override { return 0; }
    int ReqQuoteInsert(CThostFtdcInputQuoteField *pInputQuote, int nRequestID) override { return 0; }
    int ReqQuoteAction(CThostFtdcInputQuoteActionField *pInputQuoteAction, int nRequestID) override { return 0; }

    // --- 批量撤单 ---
    int ReqBatchOrderAction(CThostFtdcInputBatchOrderActionField *pInputBatchOrderAction, int nRequestID) override { return 0; }

    // --- 期权自对冲 ---
    int ReqOptionSelfCloseInsert(CThostFtdcInputOptionSelfCloseField *pInputOptionSelfClose, int nRequestID) override { return 0; }
    int ReqOptionSelfCloseAction(CThostFtdcInputOptionSelfCloseActionField *pInputOptionSelfCloseAction, int nRequestID) override { return 0; }

    // --- 组合操作 ---
    int ReqCombActionInsert(CThostFtdcInputCombActionField *pInputCombAction, int nRequestID) override { return 0; }

    // --- 查询类 ---
    int ReqQryOrder(CThostFtdcQryOrderField *pQryOrder, int nRequestID) override { return 0; }
    int ReqQryTrade(CThostFtdcQryTradeField *pQryTrade, int nRequestID) override { return 0; }
    int ReqQryInvestorPosition(CThostFtdcQryInvestorPositionField *pQryInvestorPosition, int nRequestID) override { return 0; }
    int ReqQryTradingAccount(CThostFtdcQryTradingAccountField *pQryTradingAccount, int nRequestID) override { return 0; }
    int ReqQryInvestor(CThostFtdcQryInvestorField *pQryInvestor, int nRequestID) override { return 0; }
    int ReqQryTradingCode(CThostFtdcQryTradingCodeField *pQryTradingCode, int nRequestID) override { return 0; }
    int ReqQryInstrumentMarginRate(CThostFtdcQryInstrumentMarginRateField *pQryInstrumentMarginRate, int nRequestID) override { return 0; }
    int ReqQryInstrumentCommissionRate(CThostFtdcQryInstrumentCommissionRateField *pQryInstrumentCommissionRate, int nRequestID) override { return 0; }
    int ReqQryUserSession(CThostFtdcQryUserSessionField *pQryUserSession, int nRequestID) override { return 0; }
    int ReqQryExchange(CThostFtdcQryExchangeField *pQryExchange, int nRequestID) override { return 0; }
    int ReqQryProduct(CThostFtdcQryProductField *pQryProduct, int nRequestID) override { return 0; }
    int ReqQryInstrument(CThostFtdcQryInstrumentField *pQryInstrument, int nRequestID) override { return 0; }
    int ReqQryDepthMarketData(CThostFtdcQryDepthMarketDataField *pQryDepthMarketData, int nRequestID) override { return 0; }
    int ReqQryTraderOffer(CThostFtdcQryTraderOfferField *pQryTraderOffer, int nRequestID) override { return 0; }
    int ReqQrySettlementInfo(CThostFtdcQrySettlementInfoField *pQrySettlementInfo, int nRequestID) override { return 0; }
    int ReqQryTransferBank(CThostFtdcQryTransferBankField *pQryTransferBank, int nRequestID) override { return 0; }
    int ReqQryInvestorPositionDetail(CThostFtdcQryInvestorPositionDetailField *pQryInvestorPositionDetail, int nRequestID) override { return 0; }
    int ReqQryNotice(CThostFtdcQryNoticeField *pQryNotice, int nRequestID) override { return 0; }
    int ReqQrySettlementInfoConfirm(CThostFtdcQrySettlementInfoConfirmField *pQrySettlementInfoConfirm, int nRequestID) override { return 0; }
    int ReqQryInvestorPositionCombineDetail(CThostFtdcQryInvestorPositionCombineDetailField *pQryInvestorPositionCombineDetail, int nRequestID) override { return 0; }
    int ReqQryCFMMCTradingAccountKey(CThostFtdcQryCFMMCTradingAccountKeyField *pQryCFMMCTradingAccountKey, int nRequestID) override { return 0; }
    int ReqQryEWarrantOffset(CThostFtdcQryEWarrantOffsetField *pQryEWarrantOffset, int nRequestID) override { return 0; }
    int ReqQryInvestorProductGroupMargin(CThostFtdcQryInvestorProductGroupMarginField *pQryInvestorProductGroupMargin, int nRequestID) override { return 0; }
    int ReqQryExchangeMarginRate(CThostFtdcQryExchangeMarginRateField *pQryExchangeMarginRate, int nRequestID) override { return 0; }
    int ReqQryExchangeMarginRateAdjust(CThostFtdcQryExchangeMarginRateAdjustField *pQryExchangeMarginRateAdjust, int nRequestID) override { return 0; }
    int ReqQryExchangeRate(CThostFtdcQryExchangeRateField *pQryExchangeRate, int nRequestID) override { return 0; }
    int ReqQrySecAgentACIDMap(CThostFtdcQrySecAgentACIDMapField *pQrySecAgentACIDMap, int nRequestID) override { return 0; }
    int ReqQryProductExchRate(CThostFtdcQryProductExchRateField *pQryProductExchRate, int nRequestID) override { return 0; }
    int ReqQryProductGroup(CThostFtdcQryProductGroupField *pQryProductGroup, int nRequestID) override { return 0; }
    int ReqQryMMInstrumentCommissionRate(CThostFtdcQryMMInstrumentCommissionRateField *pQryMMInstrumentCommissionRate, int nRequestID) override { return 0; }
    int ReqQryMMOptionInstrCommRate(CThostFtdcQryMMOptionInstrCommRateField *pQryMMOptionInstrCommRate, int nRequestID) override { return 0; }
    int ReqQryInstrumentOrderCommRate(CThostFtdcQryInstrumentOrderCommRateField *pQryInstrumentOrderCommRate, int nRequestID) override { return 0; }
    int ReqQrySecAgentTradingAccount(CThostFtdcQryTradingAccountField *pQryTradingAccount, int nRequestID) override { return 0; }
    int ReqQrySecAgentCheckMode(CThostFtdcQrySecAgentCheckModeField *pQrySecAgentCheckMode, int nRequestID) override { return 0; }
    int ReqQrySecAgentTradeInfo(CThostFtdcQrySecAgentTradeInfoField *pQrySecAgentTradeInfo, int nRequestID) override { return 0; }
    int ReqQryOptionInstrTradeCost(CThostFtdcQryOptionInstrTradeCostField *pQryOptionInstrTradeCost, int nRequestID) override { return 0; }
    int ReqQryOptionInstrCommRate(CThostFtdcQryOptionInstrCommRateField *pQryOptionInstrCommRate, int nRequestID) override { return 0; }
    int ReqQryExecOrder(CThostFtdcQryExecOrderField *pQryExecOrder, int nRequestID) override { return 0; }
    int ReqQryForQuote(CThostFtdcQryForQuoteField *pQryForQuote, int nRequestID) override { return 0; }
    int ReqQryQuote(CThostFtdcQryQuoteField *pQryQuote, int nRequestID) override { return 0; }
    int ReqQryOptionSelfClose(CThostFtdcQryOptionSelfCloseField *pQryOptionSelfClose, int nRequestID) override { return 0; }
    int ReqQryInvestUnit(CThostFtdcQryInvestUnitField *pQryInvestUnit, int nRequestID) override { return 0; }
    int ReqQryCombInstrumentGuard(CThostFtdcQryCombInstrumentGuardField *pQryCombInstrumentGuard, int nRequestID) override { return 0; }
    int ReqQryCombAction(CThostFtdcQryCombActionField *pQryCombAction, int nRequestID) override { return 0; }
    int ReqQryTransferSerial(CThostFtdcQryTransferSerialField *pQryTransferSerial, int nRequestID) override { return 0; }
    int ReqQryAccountregister(CThostFtdcQryAccountregisterField *pQryAccountregister, int nRequestID) override { return 0; }
    int ReqQryContractBank(CThostFtdcQryContractBankField *pQryContractBank, int nRequestID) override { return 0; }
    int ReqQryParkedOrder(CThostFtdcQryParkedOrderField *pQryParkedOrder, int nRequestID) override { return 0; }
    int ReqQryParkedOrderAction(CThostFtdcQryParkedOrderActionField *pQryParkedOrderAction, int nRequestID) override { return 0; }
    int ReqQryTradingNotice(CThostFtdcQryTradingNoticeField *pQryTradingNotice, int nRequestID) override { return 0; }
    int ReqQryBrokerTradingParams(CThostFtdcQryBrokerTradingParamsField *pQryBrokerTradingParams, int nRequestID) override { return 0; }
    int ReqQryBrokerTradingAlgos(CThostFtdcQryBrokerTradingAlgosField *pQryBrokerTradingAlgos, int nRequestID) override { return 0; }
    int ReqQueryCFMMCTradingAccountToken(CThostFtdcQueryCFMMCTradingAccountTokenField *pQueryCFMMCTradingAccountToken, int nRequestID) override { return 0; }

    // --- 银期转账 ---
    int ReqFromBankToFutureByFuture(CThostFtdcReqTransferField *pReqTransfer, int nRequestID) override { return 0; }
    int ReqFromFutureToBankByFuture(CThostFtdcReqTransferField *pReqTransfer, int nRequestID) override { return 0; }
    int ReqQueryBankAccountMoneyByFuture(CThostFtdcReqQueryAccountField *pReqQueryAccount, int nRequestID) override { return 0; }

    // --- 新版查询 ---
    int ReqQryClassifiedInstrument(CThostFtdcQryClassifiedInstrumentField *pQryClassifiedInstrument, int nRequestID) override { return 0; }
    int ReqQryCombPromotionParam(CThostFtdcQryCombPromotionParamField *pQryCombPromotionParam, int nRequestID) override { return 0; }
    int ReqQryRiskSettleInvstPosition(CThostFtdcQryRiskSettleInvstPositionField *pQryRiskSettleInvstPosition, int nRequestID) override { return 0; }
    int ReqQryRiskSettleProductStatus(CThostFtdcQryRiskSettleProductStatusField *pQryRiskSettleProductStatus, int nRequestID) override { return 0; }

    // --- SPBM ---
    int ReqQrySPBMFutureParameter(CThostFtdcQrySPBMFutureParameterField *pQrySPBMFutureParameter, int nRequestID) override { return 0; }
    int ReqQrySPBMOptionParameter(CThostFtdcQrySPBMOptionParameterField *pQrySPBMOptionParameter, int nRequestID) override { return 0; }
    int ReqQrySPBMIntraParameter(CThostFtdcQrySPBMIntraParameterField *pQrySPBMIntraParameter, int nRequestID) override { return 0; }
    int ReqQrySPBMInterParameter(CThostFtdcQrySPBMInterParameterField *pQrySPBMInterParameter, int nRequestID) override { return 0; }
    int ReqQrySPBMPortfDefinition(CThostFtdcQrySPBMPortfDefinitionField *pQrySPBMPortfDefinition, int nRequestID) override { return 0; }
    int ReqQrySPBMInvestorPortfDef(CThostFtdcQrySPBMInvestorPortfDefField *pQrySPBMInvestorPortfDef, int nRequestID) override { return 0; }
    int ReqQryInvestorPortfMarginRatio(CThostFtdcQryInvestorPortfMarginRatioField *pQryInvestorPortfMarginRatio, int nRequestID) override { return 0; }
    int ReqQryInvestorProdSPBMDetail(CThostFtdcQryInvestorProdSPBMDetailField *pQryInvestorProdSPBMDetail, int nRequestID) override { return 0; }

    // --- SPMM ---
    int ReqQryInvestorCommoditySPMMMargin(CThostFtdcQryInvestorCommoditySPMMMarginField *pQryInvestorCommoditySPMMMargin, int nRequestID) override { return 0; }
    int ReqQryInvestorCommodityGroupSPMMMargin(CThostFtdcQryInvestorCommodityGroupSPMMMarginField *pQryInvestorCommodityGroupSPMMMargin, int nRequestID) override { return 0; }
    int ReqQrySPMMInstParam(CThostFtdcQrySPMMInstParamField *pQrySPMMInstParam, int nRequestID) override { return 0; }
    int ReqQrySPMMProductParam(CThostFtdcQrySPMMProductParamField *pQrySPMMProductParam, int nRequestID) override { return 0; }
    int ReqQrySPBMAddOnInterParameter(CThostFtdcQrySPBMAddOnInterParameterField *pQrySPBMAddOnInterParameter, int nRequestID) override { return 0; }

    // --- RCAMS ---
    int ReqQryRCAMSCombProductInfo(CThostFtdcQryRCAMSCombProductInfoField *pQryRCAMSCombProductInfo, int nRequestID) override { return 0; }
    int ReqQryRCAMSInstrParameter(CThostFtdcQryRCAMSInstrParameterField *pQryRCAMSInstrParameter, int nRequestID) override { return 0; }
    int ReqQryRCAMSIntraParameter(CThostFtdcQryRCAMSIntraParameterField *pQryRCAMSIntraParameter, int nRequestID) override { return 0; }
    int ReqQryRCAMSInterParameter(CThostFtdcQryRCAMSInterParameterField *pQryRCAMSInterParameter, int nRequestID) override { return 0; }
    int ReqQryRCAMSShortOptAdjustParam(CThostFtdcQryRCAMSShortOptAdjustParamField *pQryRCAMSShortOptAdjustParam, int nRequestID) override { return 0; }
    int ReqQryRCAMSInvestorCombPosition(CThostFtdcQryRCAMSInvestorCombPositionField *pQryRCAMSInvestorCombPosition, int nRequestID) override { return 0; }
    int ReqQryInvestorProdRCAMSMargin(CThostFtdcQryInvestorProdRCAMSMarginField *pQryInvestorProdRCAMSMargin, int nRequestID) override { return 0; }

    // --- RULE ---
    int ReqQryRULEInstrParameter(CThostFtdcQryRULEInstrParameterField *pQryRULEInstrParameter, int nRequestID) override { return 0; }
    int ReqQryRULEIntraParameter(CThostFtdcQryRULEIntraParameterField *pQryRULEIntraParameter, int nRequestID) override { return 0; }
    int ReqQryRULEInterParameter(CThostFtdcQryRULEInterParameterField *pQryRULEInterParameter, int nRequestID) override { return 0; }
    int ReqQryInvestorProdRULEMargin(CThostFtdcQryInvestorProdRULEMarginField *pQryInvestorProdRULEMargin, int nRequestID) override { return 0; }

    // --- 组合保证金/对冲设置/信息查询 ---
    int ReqQryInvestorPortfSetting(CThostFtdcQryInvestorPortfSettingField *pQryInvestorPortfSetting, int nRequestID) override { return 0; }
    int ReqQryInvestorInfoCommRec(CThostFtdcQryInvestorInfoCommRecField *pQryInvestorInfoCommRec, int nRequestID) override { return 0; }
    int ReqQryCombLeg(CThostFtdcQryCombLegField *pQryCombLeg, int nRequestID) override { return 0; }
    int ReqOffsetSetting(CThostFtdcInputOffsetSettingField *pInputOffsetSetting, int nRequestID) override { return 0; }
    int ReqCancelOffsetSetting(CThostFtdcInputOffsetSettingField *pInputOffsetSetting, int nRequestID) override { return 0; }
    int ReqQryOffsetSetting(CThostFtdcQryOffsetSettingField *pQryOffsetSetting, int nRequestID) override { return 0; }
};

// --- TraderApi 静态方法 ---

CThostFtdcTraderApi *CThostFtdcTraderApi::CreateFtdcTraderApi(const char *pszFlowPath, bool bIsProductionMode)
{
    return new StubTraderApi();
}

const char *CThostFtdcTraderApi::GetApiVersion()
{
    return "CTP Stub (macOS/Linux build only)";
}
