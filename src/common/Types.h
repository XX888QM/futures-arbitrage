#pragma once

#include <string>
#include <vector>
#include <map>
#include <cstdint>
#include <QMetaType>

// ============================================================
// 合约信息
// ============================================================
struct ContractInfo {
    std::string instrumentId;       // 合约代码 如 "fu2309"
    std::string exchangeId;         // 交易所 如 "SHFE"
    int    volumeMultiple  = 0;     // 合约乘数
    double priceTick       = 0.0;   // 最小变动价位
    int    minOrderVolume  = 1;     // 单笔最小报单量（CTP MinOrderVolume）
    double upperLimit      = 0.0;   // 涨停价（每tick更新）
    double lowerLimit      = 0.0;   // 跌停价（每tick更新）
};

// ============================================================
// Tick行情
// ============================================================
struct TickData {
    std::string instrumentId;
    double lastPrice      = 0.0;    // 最新价
    double bidPrice1      = 0.0;    // 买一价
    int    bidVolume1     = 0;      // 买一量
    double askPrice1      = 0.0;    // 卖一价
    int    askVolume1     = 0;      // 卖一量
    double upperLimit     = 0.0;    // 涨停价
    double lowerLimit     = 0.0;    // 跌停价
    std::string updateTime;         // 更新时间
    int    updateMillisec = 0;      // 毫秒
};

Q_DECLARE_METATYPE(TickData)

// ============================================================
// 报单请求
// ============================================================
struct OrderRequest {
    std::string instrumentId;
    char   direction  = '0';        // '0'=买, '1'=卖
    char   offsetFlag = '0';        // '0'=开, '1'=平, '3'=平今
    double price      = 0.0;
    int    volume     = 0;
    int    orderRef   = 0;          // 报单引用（自增）
};

// ============================================================
// 委托状态
// ============================================================
struct OrderInfo {
    std::string orderSysId;
    std::string instrumentId;
    char    direction   = '0';
    char    offsetFlag  = '0';
    double  price       = 0.0;
    int     volumeTotal  = 0;       // 总手数
    int     volumeTraded = 0;       // 已成交
    int     volumeRemain = 0;       // 剩余
    char    status       = '\0';    // 委托状态
    int     orderRef     = 0;
    int64_t insertTime   = 0;       // 下单时间戳(ms)
};

Q_DECLARE_METATYPE(OrderInfo)

// ============================================================
// 持仓
// ============================================================
struct PositionData {
    std::string instrumentId;
    int longPos    = 0;             // 多头持仓
    int shortPos   = 0;             // 空头持仓
    int longToday  = 0;             // 多头今仓
    int shortToday = 0;             // 空头今仓
};

// ============================================================
// 资金
// ============================================================
struct TradingAccountData {
    double equity         = 0.0;    // 动态权益
    double available      = 0.0;    // 可用资金
    double currMargin     = 0.0;    // 当前保证金
    double closeProfit    = 0.0;    // 平仓盈亏
    double positionProfit = 0.0;    // 持仓盈亏
};

Q_DECLARE_METATYPE(TradingAccountData)

// ============================================================
// 策略级持仓快照（用于同合约多窗口隔离和重启恢复）
// ============================================================
struct StrategyPositionSnapshot {
    int longA       = 0;
    int shortA      = 0;
    int longB       = 0;
    int shortB      = 0;
    int todayLongA  = 0;
    int todayShortA = 0;
    int todayLongB  = 0;
    int todayShortB = 0;
    double avgLongPriceA  = 0.0;
    double avgShortPriceA = 0.0;
    double avgLongPriceB  = 0.0;
    double avgShortPriceB = 0.0;
    double realizedPnl    = 0.0;
    std::string tradingDay;
};

Q_DECLARE_METATYPE(StrategyPositionSnapshot)

// ============================================================
// 套利参数（对应一个套利窗口的全部设置）
// ============================================================
struct ArbitrageParam {
    // 合约
    std::string legA;               // A腿合约
    std::string legB;               // B腿合约

    // 手数配比
    int totalHandsA = 0;            // A总手
    int totalHandsB = 0;            // B总手
    int batchA      = 1;            // A单次手数
    int batchB      = 1;            // B单次手数
    int ratioA      = 1;            // 比例A
    int ratioB      = 1;            // 比例B

    // 价差公式（支持A、B变量和四则运算，如 "A-2*B"、"A*3-B"）
    std::string spreadFormula = "A-B";

    // 价差触发条件
    double sellOpenPrice  = 0.0;    // 卖开触发价（价差>=此值，做空价差）
    double buyClosePrice  = 0.0;    // 买平触发价（价差<=此值，空头平仓）
    double buyOpenPrice   = 0.0;    // 买开触发价（价差<=此值，做多价差）
    double sellClosePrice = 0.0;    // 卖平触发价（价差>=此值，多头平仓）

    // 控制
    double cancelTimeout = 1.0;     // 撤单超时（秒）
    bool   isRunning     = false;   // 是否运行中

    // B腿加价参数
    double legBPremiumPct = 0.001;  // B腿加价百分比基数（千分之一）
    int    legBMaxRetry   = 10;     // B腿最大重报次数
};

// ============================================================
// 套利运行状态
// ============================================================
enum class ArbitrageState {
    Idle,         // 空闲，等待触发
    Opening,      // 正在开仓（旧状态保留兼容）
    Holding,      // 持仓中，等待平仓条件
    Closing,      // 正在平仓（旧状态保留兼容）
    WaitingLegA,  // 等待A腿成交
    WaitingLegB,  // 等待B腿成交（含重报）
    Stopping,     // 正在停止，等待撤单/回报收尾
    Stopped,      // 已停止（手动或风控触发）
    Error         // 异常
};

// ============================================================
// 风控配置
// ============================================================
struct RiskConfig {
    double maxTotalLoss      = 10000.0;  // 最大总亏损（元）
    int    maxOrdersPerSecond = 5;       // 每秒最大下单次数
    int    maxCancelCount     = 500;     // 单合约最大撤单次数
    bool   enableLimitCheck   = true;    // 涨跌停检查开关
    bool   enableTakeProfitClose = false; // 动态权益止盈清仓
    double takeProfitEquity      = 0.0;   // 动态权益止盈阈值
    int    takeProfitStartMinutes = 510;  // 止盈触发开始时间，默认08:30
    int    takeProfitEndMinutes   = 900;  // 止盈触发结束时间，默认15:00
};
