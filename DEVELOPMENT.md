# 期货双腿套利系统 - 开发文档

## 1. 项目概述

期货双腿价差套利Windows桌面应用，基于CTP接口，C++ + Qt5开发。
支持多组套利策略同时运行，循环自动执行。
编译三个独立版本：SimNow / 融航 / 杰宜斯。

## 2. 技术栈

| 项目 | 选型 |
|------|------|
| 语言 | C++17 |
| GUI | Qt5 (QMdiArea多窗口) |
| 构建 | CMake 3.16+ |
| 编译器 | MSVC 2019/2022 (64bit) |
| 运行环境 | Windows 10/11 x64 |
| 配置格式 | JSON (Qt QJsonDocument) |
| 日志 | spdlog 或自研轻量Logger |

## 3. 目录结构

```
futures-arbitrage/
├── CMakeLists.txt                  # 主构建文件
├── DEVELOPMENT.md                  # 本文档
│
├── ctp/                            # CTP接口文件
│   ├── include/                    # CTP头文件（三版本共用）
│   │   ├── ThostFtdcMdApi.h
│   │   ├── ThostFtdcTraderApi.h
│   │   ├── ThostFtdcUserApiDataType.h
│   │   └── ThostFtdcUserApiStruct.h
│   ├── simnow/                     # SimNow dll/lib
│   │   ├── thostmduserapi_se.dll
│   │   ├── thostmduserapi_se.lib
│   │   ├── thosttraderapi_se.dll
│   │   └── thosttraderapi_se.lib
│   ├── ronghang/                   # 融航 dll/lib
│   └── jees/                       # 杰宜斯 dll/lib
│
├── src/
│   ├── main.cpp                    # 程序入口
│   │
│   ├── common/                     # 公共定义
│   │   ├── Types.h                 # 全局类型/枚举/常量
│   │   ├── Config.h                # 配置管理
│   │   └── Config.cpp
│   │
│   ├── gateway/                    # CTP网关层
│   │   ├── CtpMdSpi.h             # 行情回调
│   │   ├── CtpMdSpi.cpp
│   │   ├── CtpTdSpi.h             # 交易回调
│   │   ├── CtpTdSpi.cpp
│   │   ├── CtpGateway.h           # 网关统一封装
│   │   └── CtpGateway.cpp
│   │
│   ├── engine/                     # 套利引擎层
│   │   ├── ArbitrageEngine.h      # 套利引擎（核心）
│   │   ├── ArbitrageEngine.cpp
│   │   ├── OrderManager.h         # 订单管理
│   │   ├── OrderManager.cpp
│   │   ├── RiskManager.h          # 风控管理
│   │   └── RiskManager.cpp
│   │
│   └── ui/                         # GUI层
│       ├── MainWindow.h            # MDI主窗口
│       ├── MainWindow.cpp
│       ├── ArbitrageWidget.h       # 套利子窗口
│       ├── ArbitrageWidget.cpp
│       ├── LoginDialog.h           # 登录对话框
│       └── LoginDialog.cpp
│
└── config/
    └── default.json                # 默认配置模板
```

## 4. 模块设计

### 4.1 公共定义模块 (common/)

#### Types.h — 全局类型定义

```cpp
// 合约信息
struct ContractInfo {
    std::string instrumentId;   // 合约代码 如 "fu2309"
    std::string exchangeId;     // 交易所 如 "SHFE"
    int volumeMultiple;         // 合约乘数
    double priceTick;           // 最小变动价位
    double upperLimit;          // 涨停价（每tick更新）
    double lowerLimit;          // 跌停价（每tick更新）
};

// Tick行情
struct TickData {
    std::string instrumentId;
    double lastPrice;           // 最新价
    double bidPrice1;           // 买一价
    int bidVolume1;             // 买一量
    double askPrice1;           // 卖一价
    int askVolume1;             // 卖一量
    double upperLimit;          // 涨停价
    double lowerLimit;          // 跌停价
    std::string updateTime;     // 更新时间
    int updateMillisec;         // 毫秒
};

// 报单请求
struct OrderRequest {
    std::string instrumentId;
    char direction;             // '0'=买, '1'=卖
    char offsetFlag;            // '0'=开, '1'=平, '3'=平今
    double price;
    int volume;
    int orderRef;               // 报单引用（自增）
};

// 委托状态
struct OrderInfo {
    std::string orderSysId;
    std::string instrumentId;
    char direction;
    char offsetFlag;
    double price;
    int volumeTotal;            // 总手数
    int volumeTraded;           // 已成交
    int volumeRemain;           // 剩余
    char status;                // 委托状态
    int orderRef;
    int64_t insertTime;         // 下单时间戳(ms)
};

// 持仓
struct PositionData {
    std::string instrumentId;
    int longPos;                // 多头持仓
    int shortPos;               // 空头持仓
    int longToday;              // 多头今仓
    int shortToday;             // 空头今仓
};

// 套利参数（对应一个套利窗口的全部设置）
struct ArbitrageParam {
    // 合约
    std::string legA;           // A腿合约
    std::string legB;           // B腿合约

    // 手数配比
    int totalHandsA;            // A总手
    int totalHandsB;            // B总手
    int batchA;                 // A单次手数
    int batchB;                 // B单次手数
    int ratioA;                 // 比例A
    int ratioB;                 // 比例B

    // 价差触发条件
    double sellOpenPrice;       // 卖开触发价（价差>=此值，做空价差）
    double buyClosePrice;       // 买平触发价（价差<=此值，空头平仓）
    double buyOpenPrice;        // 买开触发价（价差<=此值，做多价差）
    double sellClosePrice;      // 卖平触发价（价差>=此值，多头平仓）

    // 控制
    double cancelTimeout;       // 撤单超时（秒）
    bool isRunning;             // 是否运行中
};

// 套利运行状态
enum class ArbitrageState {
    Idle,           // 空闲，等待触发
    Opening,        // 正在开仓（等待双腿成交）
    Holding,        // 持仓中，等待平仓条件
    Closing,        // 正在平仓（等待双腿成交）
    Stopped,        // 已停止（手动或风控触发）
    Error           // 异常
};

// 风控配置
struct RiskConfig {
    double maxTotalLoss;        // 最大总亏损（元）
    int maxOrdersPerSecond;     // 每秒最大下单次数
    int maxCancelCount;         // 单合约最大撤单次数
    bool enableLimitCheck;      // 涨跌停检查开关
};
```

#### Config.h — 配置管理

```cpp
class Config {
public:
    // 登录信息
    std::string brokerId;
    std::string userId;
    std::string password;
    std::string appId;
    std::string authCode;
    std::string mdFront;        // 行情前置
    std::string tdFront;        // 交易前置

    // 风控
    RiskConfig riskConfig;

    // 持久化
    bool loadFromFile(const std::string& path);
    bool saveToFile(const std::string& path) const;
};
```

### 4.2 CTP网关模块 (gateway/)

#### 职责
封装CTP API的所有调用和回调，向上层提供简洁的信号接口。

#### CtpGateway — 统一网关

```cpp
class CtpGateway : public QObject {
    Q_OBJECT
public:
    // 连接与登录
    void connect(const Config& config);
    void disconnect();

    // 行情
    void subscribe(const std::string& instrumentId);
    void unsubscribe(const std::string& instrumentId);

    // 交易
    int sendOrder(const OrderRequest& req);  // 返回orderRef
    void cancelOrder(const std::string& exchangeId,
                     const std::string& orderSysId);

    // 查询
    void queryInstruments();
    void queryPositions();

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
                     char direction, double price, int volume);
    void orderError(int orderRef, const QString& reason);

    // 查询结果
    void instrumentsReady(const std::vector<ContractInfo>& contracts);
    void positionsReady(const std::vector<PositionData>& positions);

private:
    CThostFtdcMdApi* mdApi_;
    CThostFtdcTraderApi* tdApi_;
    CtpMdSpi* mdSpi_;
    CtpTdSpi* tdSpi_;
    std::atomic<int> orderRef_{0};  // 报单引用自增
};
```

#### CtpMdSpi — 行情回调

```cpp
class CtpMdSpi : public CThostFtdcMdSpi {
public:
    explicit CtpMdSpi(CtpGateway* gateway);

    // 必须实现的回调
    void OnFrontConnected() override;
    void OnFrontDisconnected(int nReason) override;
    void OnRspUserLogin(...) override;
    void OnRtnDepthMarketData(CThostFtdcDepthMarketDataField* pData) override;

private:
    CtpGateway* gateway_;
};
```

#### CtpTdSpi — 交易回调

```cpp
class CtpTdSpi : public CThostFtdcTraderSpi {
public:
    explicit CtpTdSpi(CtpGateway* gateway);

    void OnFrontConnected() override;
    void OnRspAuthenticate(...) override;
    void OnRspUserLogin(...) override;
    void OnRspSettlementInfoConfirm(...) override;
    void OnRspQryInstrument(...) override;
    void OnRspQryInvestorPosition(...) override;
    void OnRtnOrder(CThostFtdcOrderField* pOrder) override;
    void OnRtnTrade(CThostFtdcTradeField* pTrade) override;
    void OnErrRtnOrderInsert(...) override;
    void OnRspOrderAction(...) override;

private:
    CtpGateway* gateway_;
};
```

### 4.3 套利引擎模块 (engine/)

#### ArbitrageEngine — 核心套利逻辑（每个套利窗口一个实例）

```cpp
class ArbitrageEngine : public QObject {
    Q_OBJECT
public:
    ArbitrageEngine(CtpGateway* gateway,
                    RiskManager* riskMgr,
                    QObject* parent = nullptr);

    // 参数
    void setParam(const ArbitrageParam& param);
    ArbitrageParam param() const;
    ArbitrageState state() const;

    // 控制
    void start();
    void stop();
    void updateTick(const TickData& tick);
    void onOrderUpdate(const OrderInfo& order);
    void onTradeUpdate(const std::string& instrumentId,
                       char direction, double price, int volume);

signals:
    void stateChanged(ArbitrageState state);
    void spreadUpdated(double spread);
    void positionChanged(int longA, int shortA, int longB, int shortB);
    void logMessage(const QString& msg);
    void errorOccurred(const QString& error);

private:
    // 核心逻辑
    void onTickUpdate();                    // tick到达后的主逻辑
    double calcSpread() const;              // 计算价差
    double alignPrice(double price,
                      double priceTick) const; // 对齐最小变动价位
    void tryOpenSpread(bool sellSpread);    // 尝试开仓
    void tryCloseSpread(bool sellSpread);   // 尝试平仓
    void sendLegOrder(const std::string& instrument,
                      char direction, char offset,
                      double price, int volume); // 发单腿报单
    void checkPendingOrders();              // 检查挂单超时
    void handleLameleg();                   // 瘸腿处理

    // 状态
    ArbitrageState state_;
    ArbitrageParam param_;
    TickData tickA_, tickB_;                // A/B腿最新行情
    bool hasTickA_, hasTickB_;

    // 持仓跟踪
    int posLongA_, posShortA_;
    int posLongB_, posShortB_;
    int tradedRoundsOpen_;                  // 已完成开仓轮数
    int tradedRoundsClose_;                 // 已完成平仓轮数

    // 挂单跟踪
    struct PendingOrder {
        int orderRef;
        std::string instrumentId;
        char direction;
        char offset;
        int volume;
        int64_t sendTime;                   // 发送时间(ms)
        bool filled;
    };
    std::map<int, PendingOrder> pendingOrders_;

    // 依赖
    CtpGateway* gateway_;
    RiskManager* riskMgr_;
};
```

#### 核心算法 — onTickUpdate()

```
伪代码:

function onTickUpdate():
    if !hasTickA or !hasTickB: return
    if !param.isRunning: return

    spread = tickA.lastPrice - tickB.lastPrice
    emit spreadUpdated(spread)

    // 风控检查
    if riskMgr.isTotalLossExceeded(): stop(); return
    if riskMgr.isOrderFrequencyExceeded(): return

    // 检查挂单超时
    checkPendingOrders()

    // 如果有挂单未完成，不发新单
    if hasPendingOrders(): return

    switch state:
        case Idle:
            // 检查开仓条件
            if spread >= param.sellOpenPrice:
                tryOpenSpread(true)     // 做空价差: 卖A + 买B
            elif spread <= param.buyOpenPrice:
                tryOpenSpread(false)    // 做多价差: 买A + 卖B

        case Holding:
            // 检查平仓条件
            if posShortA > 0 and spread <= param.buyClosePrice:
                tryCloseSpread(false)   // 空头平仓: 买A + 卖B
            elif posLongA > 0 and spread >= param.sellClosePrice:
                tryCloseSpread(true)    // 多头平仓: 卖A + 买B
```

#### 涨跌停检查逻辑

```
function isLimitPrice(tick, direction):
    if direction == Buy:
        // 买入时检查是否涨停
        return tick.askPrice1 >= tick.upperLimit
            or tick.askPrice1 <= 0  // 无卖盘，视为涨停
    else:
        // 卖出时检查是否跌停
        return tick.bidPrice1 <= tick.lowerLimit
            or tick.bidPrice1 <= 0  // 无买盘，视为跌停
```

#### 瘸腿处理逻辑

```
function handleLameleg():
    // 一腿成交，另一腿超时未成交
    filledLeg = 已成交的腿
    unfilledLeg = 未成交的腿

    // 第一步：撤掉未成交腿
    cancelOrder(unfilledLeg.orderSysId)

    // 第二步：以对手价追单
    if unfilledLeg是A腿:
        追单价格 = 买入用askPrice1, 卖出用bidPrice1
    追单(unfilledLeg, 对手价)

    // 第三步：追单如果也失败（再次超时）
    state = Stopped
    emit errorOccurred("瘸腿追单失败，策略已暂停")
```

#### OrderManager — 订单管理

```cpp
class OrderManager : public QObject {
    Q_OBJECT
public:
    // 记录报单
    void addOrder(int orderRef, const OrderRequest& req);

    // 更新状态
    void updateOrder(const OrderInfo& info);
    void updateTrade(int orderRef, int filledVolume);

    // 查询
    OrderInfo getOrder(int orderRef) const;
    std::vector<OrderInfo> getPendingOrders() const;
    std::vector<OrderInfo> getOrdersByInstrument(const std::string& id) const;

    // 超时检查
    std::vector<int> getTimeoutOrders(double timeoutSec) const;

signals:
    void orderFilled(int orderRef);
    void orderCancelled(int orderRef);
    void orderTimeout(int orderRef);

private:
    std::map<int, OrderInfo> orders_;
    mutable std::mutex mutex_;
};
```

#### RiskManager — 风控管理

```cpp
class RiskManager : public QObject {
    Q_OBJECT
public:
    explicit RiskManager(const RiskConfig& config);

    // === 涨跌停检查 ===
    bool isAtLimitPrice(const TickData& tick, char direction) const;

    // === 总亏损检查 ===
    void addPnl(double pnl);           // 记录盈亏
    double totalPnl() const;
    bool isTotalLossExceeded() const;   // 是否超过亏损上限

    // === 下单频率限制 ===
    void recordOrderSent();
    bool isOrderFrequencyExceeded() const;

    // === 撤单次数限制 ===
    void recordCancel(const std::string& instrumentId);
    bool isCancelExceeded(const std::string& instrumentId) const;

    // 重置（每日）
    void resetDaily();

signals:
    void riskAlert(const QString& message);
    void forceStop(const QString& reason);  // 强制停止所有策略

private:
    RiskConfig config_;
    double totalPnl_;
    std::deque<int64_t> recentOrderTimes_;  // 滑动窗口统计
    std::map<std::string, int> cancelCounts_;
    mutable std::mutex mutex_;
};
```

### 4.4 GUI模块 (ui/)

#### MainWindow — MDI主窗口

```cpp
class MainWindow : public QMainWindow {
    Q_OBJECT
public:
    explicit MainWindow(QWidget* parent = nullptr);

private slots:
    void onNewArbitrage();          // 新建套利窗口
    void onLogin();                 // 登录
    void onTileWindows();           // 平铺窗口
    void onCascadeWindows();        // 层叠窗口

private:
    void createMenus();
    void createStatusBar();

    QMdiArea* mdiArea_;             // MDI容器
    CtpGateway* gateway_;           // CTP网关（全局唯一）
    RiskManager* riskMgr_;          // 风控（全局唯一）
    std::vector<ArbitrageWidget*> arbWidgets_;
    int arbCounter_;                // 套利窗口编号计数
};
```

菜单结构：
```
系统 — 登录 | 退出
策略列表 — 显示所有套利窗口
新建 — 新建套利窗口
帐户 — 查看持仓 | 资金
排列 — 平铺 | 层叠
帮助 — 关于
```

#### ArbitrageWidget — 套利子窗口

对应截图中每一个"套利>>N"窗口。

```cpp
class ArbitrageWidget : public QWidget {
    Q_OBJECT
public:
    ArbitrageWidget(int id, CtpGateway* gateway,
                    RiskManager* riskMgr, QWidget* parent = nullptr);

private slots:
    void onStartStop();            // 开启/暂停交易
    void onRefresh();              // 一键更新
    void onSaveParam();            // 保存参数
    void onLoadParam();            // 加载参数
    void onSpreadUpdate(double spread);
    void onStateChanged(ArbitrageState state);
    void onPositionChanged(int lA, int sA, int lB, int sB);

private:
    void setupUi();
    void collectParam();           // 从界面收集参数到ArbitrageParam
    void applyParam();             // 从ArbitrageParam更新界面

    int id_;                       // 窗口编号
    ArbitrageEngine* engine_;      // 套利引擎实例

    // === UI控件 ===
    // A腿
    QComboBox* comboLegA_;         // A合约选择
    QLabel* lblAskA_;              // A卖一价
    QLabel* lblBidA_;              // A买一价
    QSpinBox* spinLongA_;          // A多仓
    QSpinBox* spinShortA_;         // A空仓

    // B腿
    QComboBox* comboLegB_;
    QLabel* lblAskB_;
    QLabel* lblBidB_;
    QSpinBox* spinLongB_;
    QSpinBox* spinShortB_;

    // 手数配比
    QSpinBox* spinTotalA_;         // A总手
    QSpinBox* spinBatchA_;         // A单次
    QSpinBox* spinRatioA_;         // 比例A
    QSpinBox* spinRatioB_;         // 比例B
    QSpinBox* spinTotalB_;         // B总手
    QSpinBox* spinBatchB_;         // B单次

    // 价差
    QLabel* lblSpreadFormula_;     // "价差= A-B"
    QLabel* lblCurrentSpread_;     // 当前价差值

    // 触发条件
    QDoubleSpinBox* spinSellOpen_;     // 卖开触发价
    QDoubleSpinBox* spinBuyClose_;     // 买平触发价
    QDoubleSpinBox* spinBuyOpen_;      // 买开触发价
    QDoubleSpinBox* spinSellClose_;    // 卖平触发价

    // 控制
    QDoubleSpinBox* spinCancelTimeout_; // 撤单超时
    QPushButton* btnStartStop_;         // 开启/暂停
    QPushButton* btnRefresh_;           // 一键更新
    QPushButton* btnSave_;              // 保存参数
};
```

UI布局参考截图：
```
┌─────────────────────────────────────┐
│  [暂停交易/开启交易]     [一键更新]    │
├─────────────────────────────────────┤
│ A [fu2309 ▼]  3176.000  B [MA309▼] │
│                3175.000    2172.000 │
│                            2173.000 │
│ A多:0  A空:3    B多:3  B空:0        │
│ A总手:1  比例 1:1  B总手:1 B单次:1  │
│ A单次:1                             │
├─────────────────────────────────────┤
│ 价差= A-B                           │
│ 1003.00 卖开 5000.0  买平 860.0     │
│ 1003.00 买开 0.0     卖平 5000.0    │
│         撤单 1.000                   │
│                         [保存参数]   │
└─────────────────────────────────────┘
```

#### LoginDialog — 登录对话框

```cpp
class LoginDialog : public QDialog {
    Q_OBJECT
public:
    explicit LoginDialog(QWidget* parent = nullptr);

    Config getConfig() const;

private:
    QLineEdit* editBrokerId_;
    QLineEdit* editUserId_;
    QLineEdit* editPassword_;
    QLineEdit* editAppId_;
    QLineEdit* editAuthCode_;
    QLineEdit* editMdFront_;
    QLineEdit* editTdFront_;

    QCheckBox* chkRemember_;       // 记住密码
    QPushButton* btnLogin_;
    QPushButton* btnCancel_;
};
```

## 5. 信号流转图

```
                   CTP服务器
                      │
           ┌──────────┼──────────┐
           ▼                     ▼
      CtpMdSpi              CtpTdSpi
      (行情回调)            (交易回调)
           │                     │
           └──────┬──────────────┘
                  ▼
             CtpGateway
          (Qt信号分发中心)
           │    │    │
     ┌─────┘    │    └──────┐
     ▼          ▼           ▼
  Engine1   Engine2     Engine3    （多个套利引擎实例）
     │          │           │
     ▼          ▼           ▼
  Widget1   Widget2     Widget3    （多个套利窗口）

     ▲          ▲           ▲
     └──────────┼───────────┘
                ▼
           RiskManager             （全局风控，共享）
```

## 6. 关键算法细节

### 6.1 价差计算

```cpp
double ArbitrageEngine::calcSpread() const {
    // 简单价差 = A最新价 - B最新价
    return tickA_.lastPrice - tickB_.lastPrice;
}
```

注意：使用lastPrice而非bid/ask计算价差做判断，实际下单时用bid/ask取价。

### 6.2 下单取价

```
做空价差（卖A + 买B）:
    A腿卖出 → 取 tickA.bidPrice1（卖到买一价）
    B腿买入 → 取 tickB.askPrice1（买到卖一价）

做多价差（买A + 卖B）:
    A腿买入 → 取 tickA.askPrice1
    B腿卖出 → 取 tickB.bidPrice1

所有价格经过 alignPrice() 对齐到 PriceTick 整数倍
```

### 6.3 价格对齐

```cpp
double ArbitrageEngine::alignPrice(double price, double priceTick) const {
    return std::round(price / priceTick) * priceTick;
}
```

### 6.4 配比下单手数

```
实际A手数 = min(param.batchA, 剩余目标手数A)
实际B手数 = min(param.batchB, 剩余目标手数B)

剩余目标手数A = param.totalHandsA - 已开仓手数A
剩余目标手数B = param.totalHandsB - 已开仓手数B
```

### 6.5 上期所平今/平昨

```
上期所(SHFE)和能源中心(INE)区分平今/平昨:
    if exchangeId in ["SHFE", "INE"]:
        if 有昨仓: offsetFlag = '1' (平仓=平昨)
        elif 有今仓: offsetFlag = '3' (平今)
    else:
        offsetFlag = '1' (平仓，交易所自动处理)
```

### 6.6 总亏损计算

```
每次成交回报时:
    if 是平仓成交:
        pnl = (平仓价 - 开仓价) * 手数 * 合约乘数 * 方向系数
        riskMgr.addPnl(pnl)

    if riskMgr.totalPnl() < -config.maxTotalLoss:
        强制停止所有策略
        弹窗提醒
```

## 7. 编译配置 (CMake)

### 三版本编译目标

```cmake
# SimNow版
add_executable(Arbitrage_SimNow ${ALL_SOURCES})
target_link_libraries(Arbitrage_SimNow
    Qt5::Widgets
    ${CMAKE_SOURCE_DIR}/ctp/simnow/thostmduserapi_se.lib
    ${CMAKE_SOURCE_DIR}/ctp/simnow/thosttraderapi_se.lib
)

# 融航版
add_executable(Arbitrage_RongHang ${ALL_SOURCES})
target_link_libraries(Arbitrage_RongHang
    Qt5::Widgets
    ${CMAKE_SOURCE_DIR}/ctp/ronghang/thostmduserapi_se.lib
    ${CMAKE_SOURCE_DIR}/ctp/ronghang/thosttraderapi_se.lib
)

# 杰宜斯版
add_executable(Arbitrage_Jees ${ALL_SOURCES})
target_link_libraries(Arbitrage_Jees
    Qt5::Widgets
    ${CMAKE_SOURCE_DIR}/ctp/jees/thostmduserapi_se.lib
    ${CMAKE_SOURCE_DIR}/ctp/jees/thosttraderapi_se.lib
)
```

运行时需将对应dll放到exe同目录。

## 8. 开发分工

### Team A — CTP网关层
- 文件：gateway/ 全部
- 输入：CTP头文件、Types.h
- 输出：CtpGateway 类（发射Qt信号）
- 要点：线程安全（CTP回调在工作线程，信号需跨线程）

### Team B — 套利引擎层
- 文件：engine/ 全部 + common/Types.h
- 输入：Types.h中的数据结构
- 输出：ArbitrageEngine, OrderManager, RiskManager
- 要点：价差计算精度、涨跌停检查、瘸腿处理、总亏损限制

### Team C — GUI层
- 文件：ui/ 全部
- 输入：Types.h, ArbitrageEngine接口
- 输出：MainWindow, ArbitrageWidget, LoginDialog
- 要点：MDI多窗口、布局还原截图样式、参数保存加载

### Team D — 构建与集成
- 文件：CMakeLists.txt, main.cpp, config/
- 输入：所有模块
- 输出：三个可编译的exe目标
- 要点：CTP头文件放置、三版本lib链接、Qt MOC处理

## 9. 测试计划

### 阶段一：SimNow联调
1. 登录SimNow 7×24环境
2. 订阅行情，验证tick接收
3. 手动下单/撤单，验证交易流程
4. 单窗口套利测试

### 阶段二：功能测试
1. 多窗口同时运行
2. 涨跌停模拟测试
3. 瘸腿场景测试（一腿成交一腿不成交）
4. 总亏损限制触发测试
5. 参数保存/加载

### 阶段三：替换dll测试
1. 替换融航dll编译测试
2. 替换杰宜斯dll编译测试
