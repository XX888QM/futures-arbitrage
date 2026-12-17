#include "ArbitrageWidget.h"
#include "../engine/ArbitrageEngine.h"
#include "../engine/RiskManager.h"
#include "../gateway/CtpGateway.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QFileDialog>
#include <QCloseEvent>
#include <QFile>
#include <QGridLayout>
#include <QGroupBox>
#include <QHash>
#include <QHBoxLayout>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QCompleter>
#include <QMessageBox>
#include <QDir>
#include <QPointer>
#include <QSet>
#include <QStringListModel>
#include <QUuid>
#include <QVBoxLayout>

#include <algorithm>

namespace {

QString generateStrategyKey()
{
    return QUuid::createUuid().toString(QUuid::WithoutBraces);
}

QSet<QString>& activeStrategyKeys()
{
    static QSet<QString> keys;
    return keys;
}

QString claimStrategyKey(const QString& preferredKey)
{
    auto& keys = activeStrategyKeys();
    QString key = preferredKey.trimmed();

    if (!key.isEmpty() && !keys.contains(key)) {
        keys.insert(key);
        return key;
    }

    do {
        key = generateStrategyKey();
    } while (keys.contains(key));

    keys.insert(key);
    return key;
}

void releaseStrategyKey(const QString& key)
{
    if (!key.isEmpty()) {
        activeStrategyKeys().remove(key);
    }
}

bool snapshotHasState(const StrategyPositionSnapshot& snapshot)
{
    return snapshot.longA != 0 || snapshot.shortA != 0
           || snapshot.longB != 0 || snapshot.shortB != 0
           || snapshot.todayLongA != 0 || snapshot.todayShortA != 0
           || snapshot.todayLongB != 0 || snapshot.todayShortB != 0
           || snapshot.avgLongPriceA != 0.0 || snapshot.avgShortPriceA != 0.0
           || snapshot.avgLongPriceB != 0.0 || snapshot.avgShortPriceB != 0.0
           || snapshot.realizedPnl != 0.0;
}

struct ContractCompleterState {
    QPointer<QStringListModel> model;
    QString signature;
};

QHash<const CtpGateway*, ContractCompleterState>& contractCompleterStates()
{
    static QHash<const CtpGateway*, ContractCompleterState> states;
    return states;
}

QString contractsSignature(const std::vector<ContractInfo>& contracts)
{
    if (contracts.empty()) {
        return QStringLiteral("0");
    }

    return QStringLiteral("%1:%2:%3")
        .arg(contracts.size())
        .arg(QString::fromStdString(contracts.front().instrumentId))
        .arg(QString::fromStdString(contracts.back().instrumentId));
}

QStringListModel* sharedContractModel(CtpGateway* gateway)
{
    auto& state = contractCompleterStates()[gateway];
    if (state.model.isNull()) {
        state.model = new QStringListModel(QCoreApplication::instance());
    }
    return state.model;
}

void updateSharedContractModel(CtpGateway* gateway,
                               const std::vector<ContractInfo>& contracts)
{
    if (!gateway) {
        return;
    }

    auto& state = contractCompleterStates()[gateway];
    const QString signature = contractsSignature(contracts);
    if (!state.model.isNull() && state.signature == signature) {
        return;
    }

    QStringList names;
    names.reserve(static_cast<int>(contracts.size()));
    for (const auto& c : contracts) {
        names.append(QString::fromStdString(c.instrumentId));
    }

    sharedContractModel(gateway)->setStringList(names);
    state.signature = signature;
    qDebug() << "[ArbitrageWidget] shared contract completer updated, count:"
             << names.size();
}

void attachContractCompleter(QComboBox* combo, CtpGateway* gateway)
{
    auto* completer = new QCompleter(sharedContractModel(gateway), combo);
    completer->setFilterMode(Qt::MatchContains);
    completer->setCompletionMode(QCompleter::PopupCompletion);
    completer->setCaseSensitivity(Qt::CaseInsensitive);
    combo->setCompleter(completer);
    combo->setMaxVisibleItems(20);
}

} // namespace

// ============================================================
// 辅助：创建只读 QSpinBox（用于显示持仓）
// ============================================================
static QSpinBox* createPositionSpinBox(QWidget* parent)
{
    auto* spin = new QSpinBox(parent);
    spin->setRange(0, 999999);
    spin->setFixedWidth(60);
    spin->setAlignment(Qt::AlignCenter);
    return spin;
}

// ============================================================
// 辅助：创建手数 QSpinBox
// ============================================================
static QSpinBox* createHandsSpinBox(QWidget* parent, int value = 1)
{
    auto* spin = new QSpinBox(parent);
    spin->setRange(1, 99999);
    spin->setValue(value);
    spin->setFixedWidth(60);
    return spin;
}

// ============================================================
// 辅助：创建触发条件 QDoubleSpinBox
// ============================================================
static QDoubleSpinBox* createTriggerSpinBox(QWidget* parent, double value = 0.0)
{
    auto* spin = new QDoubleSpinBox(parent);
    spin->setRange(-99999.0, 99999.0);
    spin->setDecimals(3);
    spin->setSingleStep(1.0);
    spin->setValue(value);
    spin->setFixedWidth(90);
    return spin;
}

// ============================================================
// 构造
// ============================================================
ArbitrageWidget::ArbitrageWidget(int id,
                                 CtpGateway*  gateway,
                                 RiskManager* riskMgr,
                                 QWidget*     parent)
    : QWidget(parent)
    , id_(id)
    , gateway_(gateway)
{
    engine_ = new ArbitrageEngine(gateway, riskMgr, this);
    engine_->setWindowId(id_);

    setupUi();
    connectSignals();

    // 从 gateway 缓存更新共享补全模型，避免每个策略窗口重复塞入全量合约项。
    const auto contracts = gateway_->cachedContracts();
    if (!contracts.empty()) {
        updateSharedContractModel(gateway_, contracts);
    }

    setWindowTitle(QStringLiteral("套利>>%1").arg(id_));
    setStrategyKey(QString());
}

ArbitrageWidget::~ArbitrageWidget()
{
    if (!previewLegA_.isEmpty()) {
        gateway_->unsubscribe(previewLegA_.toStdString());
    }
    if (!previewLegB_.isEmpty()) {
        gateway_->unsubscribe(previewLegB_.toStdString());
    }
    persistStrategyState();
    releaseStrategyKey(strategyKey_);
}

void ArbitrageWidget::closeEvent(QCloseEvent* event)
{
    if (engine_
        && engine_->state() != ArbitrageState::Stopped
        && engine_->state() != ArbitrageState::Idle) {
        const auto ret = QMessageBox::question(
            this, QStringLiteral("确认关闭"),
            QStringLiteral("该策略正在运行，关闭窗口将停止策略并撤单。\n确认关闭？"),
            QMessageBox::Yes | QMessageBox::No, QMessageBox::No);
        if (ret != QMessageBox::Yes) {
            event->ignore();
            return;
        }
        engine_->stop();
    }
    event->accept();
}

// ============================================================
// 界面构建
// ============================================================
void ArbitrageWidget::setupUi()
{
    auto* mainLayout = new QVBoxLayout(this);
    mainLayout->setContentsMargins(6, 6, 6, 6);
    mainLayout->setSpacing(4);
    mainLayout->setSizeConstraint(QLayout::SetMinimumSize);

    // ========== 1. 顶部按钮栏 ==========
    auto* topBar = new QHBoxLayout;
    btnStartStop_ = new QPushButton(QStringLiteral("开启交易"), this);
    btnStartStop_->setStyleSheet(
        QStringLiteral("background-color: #00ff00; font-weight: bold;"));
    btnStartStop_->setFixedHeight(28);

    btnRefresh_ = new QPushButton(QStringLiteral("一键更新"), this);
    btnRefresh_->setFixedHeight(28);

    btnCloseNow_ = new QPushButton(QStringLiteral("本窗清仓"), this);
    btnCloseNow_->setFixedHeight(28);
    btnCloseNow_->setStyleSheet(
        QStringLiteral("background-color: #ffb347; font-weight: bold;"));

    btnDuplicate_ = new QPushButton(QStringLiteral("复制"), this);
    btnDuplicate_->setFixedHeight(28);

    topBar->addWidget(btnStartStop_);
    topBar->addStretch();
    topBar->addWidget(btnRefresh_);
    topBar->addWidget(btnCloseNow_);
    topBar->addWidget(btnDuplicate_);
    mainLayout->addLayout(topBar);

    // ========== 2. 合约选择 + 行情 + 持仓 区域 ==========
    auto* contractGrid = new QGridLayout;
    contractGrid->setSpacing(4);

    // -- A 腿 --
    auto* lblA = new QLabel(QStringLiteral("A"), this);
    lblA->setStyleSheet(QStringLiteral("font-weight: bold; font-size: 13px;"));
    comboLegA_ = new QComboBox(this);
    comboLegA_->setEditable(true);
    comboLegA_->setInsertPolicy(QComboBox::NoInsert);
    attachContractCompleter(comboLegA_, gateway_);
    comboLegA_->setMinimumWidth(100);

    lblAskA_ = new QLabel(QStringLiteral("0.000"), this);
    lblBidA_ = new QLabel(QStringLiteral("0.000"), this);
    lblAskA_->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    lblBidA_->setAlignment(Qt::AlignRight | Qt::AlignVCenter);

    // -- B 腿 --
    auto* lblB = new QLabel(QStringLiteral("B"), this);
    lblB->setStyleSheet(QStringLiteral("font-weight: bold; font-size: 13px;"));
    comboLegB_ = new QComboBox(this);
    comboLegB_->setEditable(true);
    comboLegB_->setInsertPolicy(QComboBox::NoInsert);
    attachContractCompleter(comboLegB_, gateway_);
    comboLegB_->setMinimumWidth(100);

    lblAskB_ = new QLabel(QStringLiteral("0.000"), this);
    lblBidB_ = new QLabel(QStringLiteral("0.000"), this);
    lblAskB_->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    lblBidB_->setAlignment(Qt::AlignRight | Qt::AlignVCenter);

    // 行 0: A [combo]  askA      B [combo]  askB
    contractGrid->addWidget(lblA,        0, 0);
    contractGrid->addWidget(comboLegA_,  0, 1);
    contractGrid->addWidget(lblAskA_,    0, 2);
    contractGrid->addWidget(lblB,        0, 3);
    contractGrid->addWidget(comboLegB_,  0, 4);
    contractGrid->addWidget(lblAskB_,    0, 5);

    // 行 1:              bidA                bidB
    contractGrid->addWidget(lblBidA_,    1, 2);
    contractGrid->addWidget(lblBidB_,    1, 5);

    // 持仓（紫色字体）
    const QString kPosStyle = QStringLiteral("color: purple; font-weight: bold;");

    spinLongA_  = createPositionSpinBox(this);
    spinShortA_ = createPositionSpinBox(this);
    spinLongB_  = createPositionSpinBox(this);
    spinShortB_ = createPositionSpinBox(this);

    auto* lblLongA  = new QLabel(QStringLiteral("A多:"), this);
    auto* lblShortA = new QLabel(QStringLiteral("A空:"), this);
    auto* lblLongB  = new QLabel(QStringLiteral("B多:"), this);
    auto* lblShortB = new QLabel(QStringLiteral("B空:"), this);

    lblLongA->setStyleSheet(kPosStyle);
    lblShortA->setStyleSheet(kPosStyle);
    lblLongB->setStyleSheet(kPosStyle);
    lblShortB->setStyleSheet(kPosStyle);

    // 行 2: A多:N  A空:N        B多:N  B空:N
    auto* posRow = new QHBoxLayout;
    posRow->addWidget(lblLongA);   posRow->addWidget(spinLongA_);
    posRow->addWidget(lblShortA);  posRow->addWidget(spinShortA_);
    posRow->addStretch();
    posRow->addWidget(lblLongB);   posRow->addWidget(spinLongB_);
    posRow->addWidget(lblShortB);  posRow->addWidget(spinShortB_);

    // 手数配比
    spinTotalA_ = createHandsSpinBox(this);
    spinBatchA_ = createHandsSpinBox(this);
    spinRatioA_ = createHandsSpinBox(this);
    spinRatioB_ = createHandsSpinBox(this);
    spinTotalB_ = createHandsSpinBox(this);
    spinBatchB_ = createHandsSpinBox(this);

    // 行 3: A总手:[spin] 比例[spin]:[spin]
    auto* handsRow1 = new QHBoxLayout;
    handsRow1->addWidget(new QLabel(QStringLiteral("A总手:"), this));
    handsRow1->addWidget(spinTotalA_);
    handsRow1->addStretch();
    handsRow1->addWidget(new QLabel(QStringLiteral("比例"), this));
    handsRow1->addWidget(spinRatioA_);
    handsRow1->addWidget(new QLabel(QStringLiteral(":"), this));
    handsRow1->addWidget(spinRatioB_);

    // 行 4: A单次:[spin]      B总手:[spin] B单次:[spin]
    auto* handsRow2 = new QHBoxLayout;
    handsRow2->addWidget(new QLabel(QStringLiteral("A单次:"), this));
    handsRow2->addWidget(spinBatchA_);
    handsRow2->addStretch();
    handsRow2->addWidget(new QLabel(QStringLiteral("B总手:"), this));
    handsRow2->addWidget(spinTotalB_);
    handsRow2->addWidget(new QLabel(QStringLiteral("B单次:"), this));
    handsRow2->addWidget(spinBatchB_);

    mainLayout->addLayout(contractGrid);
    mainLayout->addLayout(posRow);
    mainLayout->addLayout(handsRow1);
    mainLayout->addLayout(handsRow2);

    // ========== 3. 价差 + 触发条件区域 ==========
    auto* spreadGroup = new QGroupBox(this);
    auto* spreadLayout = new QGridLayout(spreadGroup);
    spreadLayout->setSpacing(4);

    // 价差公式（可编辑）
    auto* lblFormula = new QLabel(QStringLiteral("价差="), this);
    lblFormula->setStyleSheet(QStringLiteral("font-weight: bold; font-size: 12px;"));
    editSpreadFormula_ = new QLineEdit(QStringLiteral("A-B"), this);
    editSpreadFormula_->setPlaceholderText(QStringLiteral("如 A-B, A-2*B, (A-B)/2"));
    editSpreadFormula_->setFixedWidth(200);
    editSpreadFormula_->setStyleSheet(QStringLiteral("font-weight: bold; font-size: 12px;"));
    spreadLayout->addWidget(lblFormula, 0, 0);
    spreadLayout->addWidget(editSpreadFormula_, 0, 1, 1, 4);

    // 价差值（蓝色字体）
    const QString kSpreadStyle =
        QStringLiteral("color: blue; font-weight: bold; font-size: 13px;");

    lblSpreadSell_ = new QLabel(QStringLiteral("0.000"), this);
    lblSpreadSell_->setStyleSheet(kSpreadStyle);
    lblSpreadSell_->setFixedWidth(70);
    lblSpreadSell_->setAlignment(Qt::AlignRight | Qt::AlignVCenter);

    lblSpreadBuy_ = new QLabel(QStringLiteral("0.000"), this);
    lblSpreadBuy_->setStyleSheet(kSpreadStyle);
    lblSpreadBuy_->setFixedWidth(70);
    lblSpreadBuy_->setAlignment(Qt::AlignRight | Qt::AlignVCenter);

    // 触发条件 SpinBox
    spinSellOpen_  = createTriggerSpinBox(this, 5000.0);
    spinBuyClose_  = createTriggerSpinBox(this, 860.0);
    spinBuyOpen_   = createTriggerSpinBox(this, 0.0);
    spinSellClose_ = createTriggerSpinBox(this, 5000.0);

    // 撤单超时
    spinCancelTimeout_ = new QDoubleSpinBox(this);
    spinCancelTimeout_->setRange(0.1, 300.0);
    spinCancelTimeout_->setDecimals(3);
    spinCancelTimeout_->setSingleStep(0.5);
    spinCancelTimeout_->setValue(1.0);
    spinCancelTimeout_->setFixedWidth(90);

    // 行 1: [spread] 卖开 [spin]  买平 [spin]
    spreadLayout->addWidget(lblSpreadSell_, 1, 0);
    spreadLayout->addWidget(new QLabel(QStringLiteral("卖开"), this), 1, 1);
    spreadLayout->addWidget(spinSellOpen_, 1, 2);
    spreadLayout->addWidget(new QLabel(QStringLiteral("买平"), this), 1, 3);
    spreadLayout->addWidget(spinBuyClose_, 1, 4);

    // 行 2: [spread] 买开 [spin]  卖平 [spin]
    spreadLayout->addWidget(lblSpreadBuy_, 2, 0);
    spreadLayout->addWidget(new QLabel(QStringLiteral("买开"), this), 2, 1);
    spreadLayout->addWidget(spinBuyOpen_, 2, 2);
    spreadLayout->addWidget(new QLabel(QStringLiteral("卖平"), this), 2, 3);
    spreadLayout->addWidget(spinSellClose_, 2, 4);

    // 行 3: 撤单 [spin]
    spreadLayout->addWidget(new QLabel(QStringLiteral("撤单"), this), 3, 1);
    spreadLayout->addWidget(spinCancelTimeout_, 3, 2);

    // B腿加价百分比
    spinLegBPremium_ = new QDoubleSpinBox(this);
    spinLegBPremium_->setRange(0.0001, 0.1);
    spinLegBPremium_->setDecimals(4);
    spinLegBPremium_->setSingleStep(0.001);
    spinLegBPremium_->setValue(0.001);
    spinLegBPremium_->setFixedWidth(90);

    spreadLayout->addWidget(new QLabel(QStringLiteral("B加价%"), this), 3, 3);
    spreadLayout->addWidget(spinLegBPremium_, 3, 4);

    // B腿重报次数
    spinLegBMaxRetry_ = new QSpinBox(this);
    spinLegBMaxRetry_->setRange(1, 100);
    spinLegBMaxRetry_->setValue(10);
    spinLegBMaxRetry_->setFixedWidth(60);

    // 行 4: 重报次数 + 保存/加载按钮
    spreadLayout->addWidget(new QLabel(QStringLiteral("重报次数"), this), 4, 1);
    spreadLayout->addWidget(spinLegBMaxRetry_, 4, 2);

    // 保存/加载按钮
    btnLoad_ = new QPushButton(QStringLiteral("加载参数"), this);
    spreadLayout->addWidget(btnLoad_, 4, 3, Qt::AlignRight);
    btnSave_ = new QPushButton(QStringLiteral("保存参数"), this);
    spreadLayout->addWidget(btnSave_, 4, 4, Qt::AlignRight);

    mainLayout->addWidget(spreadGroup);

    // ========== 紧凑 ==========
    mainLayout->addStretch();

    const QSize minSize = mainLayout->totalMinimumSize();
    setMinimumSize(minSize);
    resize(sizeHint().expandedTo(minSize));
}

void ArbitrageWidget::setStrategyKey(const QString& preferredKey)
{
    QString normalized = preferredKey.trimmed();
    if (!strategyKey_.isEmpty() && strategyKey_ == normalized) {
        return;
    }

    releaseStrategyKey(strategyKey_);
    strategyKey_ = claimStrategyKey(normalized);
}

QString ArbitrageWidget::strategyStatePath() const
{
    if (strategyKey_.isEmpty()) {
        return QString();
    }

    return QCoreApplication::applicationDirPath()
           + QStringLiteral("/strategy_state/%1.json").arg(strategyKey_);
}

StrategyPositionSnapshot ArbitrageWidget::snapshotFromUi() const
{
    StrategyPositionSnapshot snapshot = localSnapshot_;
    snapshot.longA = spinLongA_->value();
    snapshot.shortA = spinShortA_->value();
    snapshot.longB = spinLongB_->value();
    snapshot.shortB = spinShortB_->value();

    snapshot.todayLongA = std::max(0, std::min(snapshot.todayLongA, snapshot.longA));
    snapshot.todayShortA = std::max(0, std::min(snapshot.todayShortA, snapshot.shortA));
    snapshot.todayLongB = std::max(0, std::min(snapshot.todayLongB, snapshot.longB));
    snapshot.todayShortB = std::max(0, std::min(snapshot.todayShortB, snapshot.shortB));
    return snapshot;
}

void ArbitrageWidget::normalizeSnapshotForTradingDay(
    StrategyPositionSnapshot& snapshot)
{
    const QString currentTradingDay = gateway_->currentTradingDay().trimmed();
    if (currentTradingDay.isEmpty()) {
        return;
    }

    const QString snapshotTradingDay =
        QString::fromStdString(snapshot.tradingDay).trimmed();
    if (snapshotTradingDay.isEmpty() || snapshotTradingDay != currentTradingDay) {
        snapshot.todayLongA = 0;
        snapshot.todayShortA = 0;
        snapshot.todayLongB = 0;
        snapshot.todayShortB = 0;
    }

    snapshot.tradingDay = currentTradingDay.toStdString();
}

void ArbitrageWidget::applySnapshotToUi(
    const StrategyPositionSnapshot& snapshot)
{
    spinLongA_->setValue(snapshot.longA);
    spinShortA_->setValue(snapshot.shortA);
    spinLongB_->setValue(snapshot.longB);
    spinShortB_->setValue(snapshot.shortB);
}

void ArbitrageWidget::persistStrategyState() const
{
    QString path = strategyStatePath();
    if (path.isEmpty()) {
        return;
    }

    if (!hasLocalStrategyState_) {
        QFile::remove(path);
        return;
    }

    QDir dir(QCoreApplication::applicationDirPath());
    if (!dir.mkpath(QStringLiteral("strategy_state"))) {
        return;
    }

    StrategyPositionSnapshot snapshot = snapshotFromUi();

    QJsonObject pos;
    pos[QStringLiteral("longA")] = snapshot.longA;
    pos[QStringLiteral("shortA")] = snapshot.shortA;
    pos[QStringLiteral("longB")] = snapshot.longB;
    pos[QStringLiteral("shortB")] = snapshot.shortB;
    pos[QStringLiteral("todayLongA")] = snapshot.todayLongA;
    pos[QStringLiteral("todayShortA")] = snapshot.todayShortA;
    pos[QStringLiteral("todayLongB")] = snapshot.todayLongB;
    pos[QStringLiteral("todayShortB")] = snapshot.todayShortB;
    pos[QStringLiteral("avgLongPriceA")] = snapshot.avgLongPriceA;
    pos[QStringLiteral("avgShortPriceA")] = snapshot.avgShortPriceA;
    pos[QStringLiteral("avgLongPriceB")] = snapshot.avgLongPriceB;
    pos[QStringLiteral("avgShortPriceB")] = snapshot.avgShortPriceB;
    pos[QStringLiteral("realizedPnl")] = snapshot.realizedPnl;
    pos[QStringLiteral("tradingDay")] =
        QString::fromStdString(snapshot.tradingDay);

    QJsonObject root;
    root[QStringLiteral("strategyKey")] = strategyKey_;
    root[QStringLiteral("hasLocalStrategyState")] = true;
    root[QStringLiteral("legA")] = comboLegA_->currentText().trimmed();
    root[QStringLiteral("legB")] = comboLegB_->currentText().trimmed();
    root[QStringLiteral("updatedAt")] =
        QDateTime::currentDateTime().toString(Qt::ISODate);
    root[QStringLiteral("positionSnapshot")] = pos;

    QFile file(path);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Text)) {
        return;
    }

    file.write(QJsonDocument(root).toJson(QJsonDocument::Indented));
    file.close();
}

bool ArbitrageWidget::restoreStrategyState()
{
    QString path = strategyStatePath();
    if (path.isEmpty()) {
        return false;
    }

    QFile file(path);
    if (!file.exists()) {
        return false;
    }
    if (!file.open(QIODevice::ReadOnly | QIODevice::Text)) {
        return false;
    }

    QJsonParseError parseErr;
    QJsonDocument doc = QJsonDocument::fromJson(file.readAll(), &parseErr);
    file.close();

    if (parseErr.error != QJsonParseError::NoError || !doc.isObject()) {
        return false;
    }

    QJsonObject pos = doc.object()[QStringLiteral("positionSnapshot")].toObject();
    if (pos.isEmpty()
        || !doc.object()[QStringLiteral("hasLocalStrategyState")].toBool(true)) {
        return false;
    }

    localSnapshot_.longA = pos[QStringLiteral("longA")].toInt();
    localSnapshot_.shortA = pos[QStringLiteral("shortA")].toInt();
    localSnapshot_.longB = pos[QStringLiteral("longB")].toInt();
    localSnapshot_.shortB = pos[QStringLiteral("shortB")].toInt();
    localSnapshot_.todayLongA = pos[QStringLiteral("todayLongA")].toInt();
    localSnapshot_.todayShortA = pos[QStringLiteral("todayShortA")].toInt();
    localSnapshot_.todayLongB = pos[QStringLiteral("todayLongB")].toInt();
    localSnapshot_.todayShortB = pos[QStringLiteral("todayShortB")].toInt();
    localSnapshot_.avgLongPriceA = pos[QStringLiteral("avgLongPriceA")].toDouble();
    localSnapshot_.avgShortPriceA = pos[QStringLiteral("avgShortPriceA")].toDouble();
    localSnapshot_.avgLongPriceB = pos[QStringLiteral("avgLongPriceB")].toDouble();
    localSnapshot_.avgShortPriceB = pos[QStringLiteral("avgShortPriceB")].toDouble();
    localSnapshot_.realizedPnl = pos[QStringLiteral("realizedPnl")].toDouble();
    localSnapshot_.tradingDay =
        pos[QStringLiteral("tradingDay")].toString().toStdString();

    hasLocalStrategyState_ = true;
    allowAccountPositionSync_ = false;
    normalizeSnapshotForTradingDay(localSnapshot_);
    applySnapshotToUi(localSnapshot_);
    return true;
}

// ============================================================
// 信号槽连接
// ============================================================
void ArbitrageWidget::connectSignals()
{
    // 按钮
    QObject::connect(btnStartStop_, &QPushButton::clicked,
                     this, &ArbitrageWidget::onStartStop);
    QObject::connect(btnRefresh_, &QPushButton::clicked,
                     this, &ArbitrageWidget::onRefresh);
    QObject::connect(btnCloseNow_, &QPushButton::clicked,
                     this, &ArbitrageWidget::onCloseNow);
    QObject::connect(btnDuplicate_, &QPushButton::clicked,
                     this, &ArbitrageWidget::onDuplicate);
    QObject::connect(btnSave_, &QPushButton::clicked,
                     this, &ArbitrageWidget::onSaveParam);
    QObject::connect(btnLoad_, &QPushButton::clicked,
                     this, &ArbitrageWidget::onLoadParam);

    // 比例/A总手/A单次变化时自动计算B总手/B单次
    auto updateBFromRatio = [this]() {
        int ratioA = spinRatioA_->value();
        int ratioB = spinRatioB_->value();
        if (ratioA <= 0) ratioA = 1;
        int totalA = spinTotalA_->value();
        int batchA = spinBatchA_->value();
        spinTotalB_->setValue(totalA * ratioB / ratioA);
        spinBatchB_->setValue(batchA * ratioB / ratioA);
    };
    QObject::connect(spinRatioA_, QOverload<int>::of(&QSpinBox::valueChanged), this, updateBFromRatio);
    QObject::connect(spinRatioB_, QOverload<int>::of(&QSpinBox::valueChanged), this, updateBFromRatio);
    QObject::connect(spinTotalA_, QOverload<int>::of(&QSpinBox::valueChanged), this, updateBFromRatio);
    QObject::connect(spinBatchA_, QOverload<int>::of(&QSpinBox::valueChanged), this, updateBFromRatio);

    // 选择合约时自动订阅行情
    auto subscribeCommitted = [this](QComboBox* combo, QString& previewLeg) {
        QString leg = combo->currentText().trimmed();
        if (previewLeg == leg) {
            return;
        }
        if (!previewLeg.isEmpty()) {
            gateway_->unsubscribe(previewLeg.toStdString());
        }
        previewLeg = leg;
        if (!previewLeg.isEmpty()) {
            gateway_->subscribe(leg.toStdString());
        }
    };
    QObject::connect(comboLegA_, &QComboBox::textActivated, this,
                     [subscribeCommitted, this](const QString&) {
        subscribeCommitted(comboLegA_, previewLegA_);
    });
    QObject::connect(comboLegB_, &QComboBox::textActivated, this,
                     [subscribeCommitted, this](const QString&) {
        subscribeCommitted(comboLegB_, previewLegB_);
    });
    QObject::connect(comboLegA_->lineEdit(), &QLineEdit::editingFinished, this,
                     [subscribeCommitted, this]() {
        subscribeCommitted(comboLegA_, previewLegA_);
    });
    QObject::connect(comboLegB_->lineEdit(), &QLineEdit::editingFinished, this,
                     [subscribeCommitted, this]() {
        subscribeCommitted(comboLegB_, previewLegB_);
    });
    // completer 弹窗选中时 combo 自身列表为空，textActivated 不会触发；
    // 用 completer::activated 排队触发订阅（排队保证 lineEdit 文本已写入）
    if (auto* completerA = comboLegA_->completer()) {
        QObject::connect(completerA,
                         QOverload<const QString&>::of(&QCompleter::activated),
                         this, [subscribeCommitted, this](const QString&) {
            subscribeCommitted(comboLegA_, previewLegA_);
        }, Qt::QueuedConnection);
    }
    if (auto* completerB = comboLegB_->completer()) {
        QObject::connect(completerB,
                         QOverload<const QString&>::of(&QCompleter::activated),
                         this, [subscribeCommitted, this](const QString&) {
            subscribeCommitted(comboLegB_, previewLegB_);
        }, Qt::QueuedConnection);
    }

    // 引擎信号 → UI 更新（跨线程安全）
    QObject::connect(engine_, &ArbitrageEngine::spreadUpdated,
                     this, &ArbitrageWidget::onSpreadUpdate,
                     Qt::QueuedConnection);
    QObject::connect(engine_, &ArbitrageEngine::stateChanged,
                     this, &ArbitrageWidget::onStateChanged,
                     Qt::QueuedConnection);
    QObject::connect(engine_, &ArbitrageEngine::positionChanged,
                     this, &ArbitrageWidget::onPositionChanged,
                     Qt::QueuedConnection);
    QObject::connect(engine_, &ArbitrageEngine::positionSnapshotChanged,
                     this, [this](const StrategyPositionSnapshot& snapshot) {
        localSnapshot_ = snapshot;
        normalizeSnapshotForTradingDay(localSnapshot_);
        hasLocalStrategyState_ = true;
        allowAccountPositionSync_ = false;
        persistStrategyState();
    }, Qt::QueuedConnection);

    // gateway 行情 → engine
    QObject::connect(gateway_, &CtpGateway::tickArrived,
                     engine_, &ArbitrageEngine::updateTick,
                     Qt::QueuedConnection);

    // gateway 行情 → UI 价格显示 + 实时价差计算
    QObject::connect(gateway_, &CtpGateway::tickArrived, this,
                     [this](const TickData& tick) {
        QString legA = comboLegA_->currentText().trimmed();
        QString legB = comboLegB_->currentText().trimmed();
        if (tick.instrumentId == legA.toStdString()) {
            lblAskA_->setText(QString::number(tick.askPrice1, 'f', 3));
            lblBidA_->setText(QString::number(tick.bidPrice1, 'f', 3));
            askPriceA_ = tick.askPrice1;
            bidPriceA_ = tick.bidPrice1;
            lastPriceA_ = tick.lastPrice;
        } else if (tick.instrumentId == legB.toStdString()) {
            lblAskB_->setText(QString::number(tick.askPrice1, 'f', 3));
            lblBidB_->setText(QString::number(tick.bidPrice1, 'f', 3));
            askPriceB_ = tick.askPrice1;
            bidPriceB_ = tick.bidPrice1;
            lastPriceB_ = tick.lastPrice;
        }
        // 实时计算价差（不用开启交易也能看到）
        double visibleA = askPriceA_ > 0.0 ? askPriceA_ : lastPriceA_;
        double visibleB = askPriceB_ > 0.0 ? askPriceB_ : lastPriceB_;
        if (visibleA > 0 && visibleB > 0) {
            std::string formula = editSpreadFormula_->text().trimmed().toStdString();
            if (formula.empty()) formula = "A-B";
            const QString txt = QString::number(
                engine_->evalFormula(formula, visibleA, visibleB), 'f', 3);
            lblSpreadSell_->setText(txt);
            lblSpreadBuy_->setText(txt);
        }
    }, Qt::QueuedConnection);

    // gateway 委托/成交 → engine
    QObject::connect(gateway_, &CtpGateway::orderUpdate,
                     engine_, &ArbitrageEngine::onOrderUpdate,
                     Qt::QueuedConnection);

    // gateway 成交回报 → engine
    QObject::connect(gateway_, &CtpGateway::tradeUpdate,
                     engine_, &ArbitrageEngine::onTradeUpdate,
                     Qt::QueuedConnection);
    QObject::connect(gateway_, &CtpGateway::orderError,
                     engine_, &ArbitrageEngine::onOrderError,
                     Qt::QueuedConnection);

    // gateway 合约列表 → 更新共享补全模型（保留已选合约，避免每个窗口重复加载 3 万合约项）
    QObject::connect(gateway_, &CtpGateway::instrumentsReady, this,
                     [this](const std::vector<ContractInfo>& contracts) {
        // 保存当前选择
        QString savedA = comboLegA_->currentText().trimmed();
        QString savedB = comboLegB_->currentText().trimmed();

        updateSharedContractModel(gateway_, contracts);

        comboLegA_->blockSignals(true);
        comboLegB_->blockSignals(true);
        // 恢复之前的选择
        if (!savedA.isEmpty()) comboLegA_->setCurrentText(savedA);
        if (!savedB.isEmpty()) comboLegB_->setCurrentText(savedB);
        comboLegA_->blockSignals(false);
        comboLegB_->blockSignals(false);
    }, Qt::QueuedConnection);

    // gateway 持仓查询结果 → 更新持仓显示
    QObject::connect(gateway_, &CtpGateway::positionsReady, this,
                     [this](const std::vector<PositionData>& positions) {
        // 一旦窗口进入策略运行/归因模式，不再用账户汇总持仓覆盖本窗口仓位。
        if (!allowAccountPositionSync_) {
            return;
        }

        for (const auto& pos : positions) {
            if (pos.instrumentId == comboLegA_->currentText().toStdString()) {
                spinLongA_->setValue(pos.longPos);
                spinShortA_->setValue(pos.shortPos);
            } else if (pos.instrumentId == comboLegB_->currentText().toStdString()) {
                spinLongB_->setValue(pos.longPos);
                spinShortB_->setValue(pos.shortPos);
            }
        }
    }, Qt::QueuedConnection);

    // 引擎日志 → 状态栏
    QObject::connect(engine_, &ArbitrageEngine::logMessage, this,
                     [this](const QString& msg) {
        // 输出到窗口标题或状态提示
        setWindowTitle(QStringLiteral("套利>>%1 | %2").arg(id_).arg(msg));
    }, Qt::QueuedConnection);

    // 引擎错误 → 弹窗
    QObject::connect(engine_, &ArbitrageEngine::errorOccurred, this,
                     [this](const QString& error) {
        if (errorDialogActive_) {
            qWarning() << "[ArbitrageWidget] duplicate error dialog suppressed:" << error;
            return;
        }
        errorDialogActive_ = true;
        QMessageBox::warning(this, QStringLiteral("套利引擎错误"), error);
        errorDialogActive_ = false;
    }, Qt::QueuedConnection);
}

void ArbitrageWidget::prepareEngineFromUi()
{
    ArbitrageParam param = collectParam();
    engine_->setParam(param);
    allowAccountPositionSync_ = false;

    const auto contracts = gateway_->cachedContracts();
    for (const auto& c : contracts) {
        if (c.instrumentId == param.legA) {
            engine_->setContractA(c);
        } else if (c.instrumentId == param.legB) {
            engine_->setContractB(c);
        }
    }

    // 始终从界面 spinbox 读取仓位（修复：新窗口手动填仓位后点开启被清零的 bug）
    // snapshotFromUi() 以 localSnapshot_ 为基础覆盖 longA/shortA/longB/shortB，
    // 保留 todayLong/todayShort/avgPrice（如有）；新窗口这些字段默认 0 即可。
    localSnapshot_ = snapshotFromUi();
    normalizeSnapshotForTradingDay(localSnapshot_);
    hasLocalStrategyState_ = true;
    persistStrategyState();
    engine_->setPositionSnapshot(localSnapshot_);
}

void ArbitrageWidget::startTrading()
{
    prepareEngineFromUi();
    if (!engine_->start()) {
        return;
    }
    running_ = true;
    updateStartStopButton(true);
}

void ArbitrageWidget::stopTrading(bool clearAutoResume)
{
    if (clearAutoResume) {
        pendingAutoResume_ = false;
    }
    engine_->stop();
    running_ = false;
    updateStartStopButton(false);
}

bool ArbitrageWidget::canStartTrading() const
{
    return !comboLegA_->currentText().trimmed().isEmpty()
           && !comboLegB_->currentText().trimmed().isEmpty();
}

void ArbitrageWidget::captureAutoResumeState()
{
    pendingAutoResume_ = pendingAutoResume_ || running_;
}

void ArbitrageWidget::startTradingNow()
{
    if (running_ || !canStartTrading()) {
        return;
    }

    startTrading();
    if (running_) {
        pendingAutoResume_ = false;
    }
}

void ArbitrageWidget::stopTradingNow(bool preserveAutoResume)
{
    if (preserveAutoResume) {
        captureAutoResumeState();
    }
    stopTrading(!preserveAutoResume);
}

void ArbitrageWidget::forceResetAfterDisconnect()
{
    captureAutoResumeState();
    engine_->forceResetAfterDisconnect();
    restartPending_ = false;
    running_ = false;
    updateStartStopButton(false);
}

void ArbitrageWidget::updateStartStopButton(bool running)
{
    if (running) {
        btnStartStop_->setText(QStringLiteral("暂停交易"));
        btnStartStop_->setStyleSheet(
            QStringLiteral("background-color: #ff0000; color: white; "
                           "font-weight: bold;"));
    } else {
        btnStartStop_->setText(QStringLiteral("开启交易"));
        btnStartStop_->setStyleSheet(
            QStringLiteral("background-color: #00ff00; font-weight: bold;"));
    }
}

// ============================================================
// 开启 / 暂停交易
// ============================================================
void ArbitrageWidget::onStartStop()
{
    if (!running_) {
        startTrading();
    } else {
        restartPending_ = false;
        stopTrading(true);
    }
}

// ============================================================
// 一键更新
// ============================================================
void ArbitrageWidget::onRefresh()
{
    if (running_) {
        restartPending_ = true;
        stopTrading(true);
        return;
    }
    startTrading();
}

void ArbitrageWidget::onCloseNow()
{
    const auto snapshot =
        hasLocalStrategyState_ ? snapshotFromUi() : StrategyPositionSnapshot{};
    const bool hasPosition =
        snapshot.longA > 0 || snapshot.shortA > 0 ||
        snapshot.longB > 0 || snapshot.shortB > 0;

    QString prompt = hasPosition
        ? QStringLiteral("将暂停当前子窗口策略，并只清理本窗口自己归属的仓位。\n确认继续？")
        : QStringLiteral("当前窗口看起来没有持仓，但仍会暂停本窗口策略并尝试撤挂单/清仓。\n确认继续？");

    auto ret = QMessageBox::question(
        this,
        QStringLiteral("本窗一键清仓"),
        prompt,
        QMessageBox::Yes | QMessageBox::No,
        QMessageBox::No);
    if (ret != QMessageBox::Yes) {
        return;
    }

    closePositionsNow();
}

void ArbitrageWidget::onDuplicate()
{
    emit duplicateRequested();
}

// ============================================================
// 保存参数到 JSON 文件
// ============================================================
void ArbitrageWidget::onSaveParam()
{
    QString path = QFileDialog::getSaveFileName(
        this,
        QStringLiteral("保存套利参数"),
        QStringLiteral("arbitrage_%1.json").arg(id_),
        QStringLiteral("JSON 文件 (*.json)"));
    if (path.isEmpty()) {
        return;
    }

    ArbitrageParam p = collectParam();
    StrategyPositionSnapshot snapshot = snapshotFromUi();

    QJsonObject obj;
    obj[QStringLiteral("strategyKey")]    = strategyKey_;
    obj[QStringLiteral("hasLocalStrategyState")] = hasLocalStrategyState_;
    obj[QStringLiteral("autoResume")]     = pendingAutoResume_ || running_;
    obj[QStringLiteral("legA")]           = QString::fromStdString(p.legA);
    obj[QStringLiteral("legB")]           = QString::fromStdString(p.legB);
    obj[QStringLiteral("spreadFormula")]  = QString::fromStdString(p.spreadFormula);
    obj[QStringLiteral("totalHandsA")]    = p.totalHandsA;
    obj[QStringLiteral("totalHandsB")]    = p.totalHandsB;
    obj[QStringLiteral("batchA")]         = p.batchA;
    obj[QStringLiteral("batchB")]         = p.batchB;
    obj[QStringLiteral("ratioA")]         = p.ratioA;
    obj[QStringLiteral("ratioB")]         = p.ratioB;
    obj[QStringLiteral("sellOpenPrice")]  = p.sellOpenPrice;
    obj[QStringLiteral("buyClosePrice")]  = p.buyClosePrice;
    obj[QStringLiteral("buyOpenPrice")]   = p.buyOpenPrice;
    obj[QStringLiteral("sellClosePrice")] = p.sellClosePrice;
    obj[QStringLiteral("cancelTimeout")]  = p.cancelTimeout;
    obj[QStringLiteral("legBPremiumPct")] = p.legBPremiumPct;
    obj[QStringLiteral("legBMaxRetry")]   = p.legBMaxRetry;

    if (hasLocalStrategyState_) {
        QJsonObject pos;
        pos[QStringLiteral("longA")] = snapshot.longA;
        pos[QStringLiteral("shortA")] = snapshot.shortA;
        pos[QStringLiteral("longB")] = snapshot.longB;
        pos[QStringLiteral("shortB")] = snapshot.shortB;
        pos[QStringLiteral("todayLongA")] = snapshot.todayLongA;
        pos[QStringLiteral("todayShortA")] = snapshot.todayShortA;
        pos[QStringLiteral("todayLongB")] = snapshot.todayLongB;
        pos[QStringLiteral("todayShortB")] = snapshot.todayShortB;
        pos[QStringLiteral("avgLongPriceA")] = snapshot.avgLongPriceA;
        pos[QStringLiteral("avgShortPriceA")] = snapshot.avgShortPriceA;
        pos[QStringLiteral("avgLongPriceB")] = snapshot.avgLongPriceB;
        pos[QStringLiteral("avgShortPriceB")] = snapshot.avgShortPriceB;
        pos[QStringLiteral("realizedPnl")] = snapshot.realizedPnl;
        obj[QStringLiteral("positionSnapshot")] = pos;
    }

    QJsonDocument doc(obj);
    QFile file(path);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Text)) {
        QMessageBox::warning(this, QStringLiteral("错误"),
                             QStringLiteral("无法写入文件: %1").arg(path));
        return;
    }
    file.write(doc.toJson(QJsonDocument::Indented));
    file.close();
    persistStrategyState();
}

// ============================================================
// 从 JSON 文件加载参数
// ============================================================
void ArbitrageWidget::onLoadParam()
{
    QString path = QFileDialog::getOpenFileName(
        this,
        QStringLiteral("加载套利参数"),
        QString(),
        QStringLiteral("JSON 文件 (*.json)"));
    if (path.isEmpty()) {
        return;
    }

    QFile file(path);
    if (!file.open(QIODevice::ReadOnly | QIODevice::Text)) {
        QMessageBox::warning(this, QStringLiteral("错误"),
                             QStringLiteral("无法读取文件: %1").arg(path));
        return;
    }

    QJsonParseError parseErr;
    QJsonDocument doc = QJsonDocument::fromJson(file.readAll(), &parseErr);
    file.close();

    if (parseErr.error != QJsonParseError::NoError) {
        QMessageBox::warning(this, QStringLiteral("错误"),
                             QStringLiteral("JSON 解析失败: %1")
                                 .arg(parseErr.errorString()));
        return;
    }

    QJsonObject obj = doc.object();
    setStrategyKey(obj[QStringLiteral("strategyKey")].toString());
    pendingAutoResume_ = obj[QStringLiteral("autoResume")].toBool(false);

    ArbitrageParam p{};
    p.legA           = obj[QStringLiteral("legA")].toString().toStdString();
    p.legB           = obj[QStringLiteral("legB")].toString().toStdString();
    p.spreadFormula  = obj[QStringLiteral("spreadFormula")].toString("A-B").toStdString();
    p.totalHandsA    = obj[QStringLiteral("totalHandsA")].toInt(1);
    p.totalHandsB    = obj[QStringLiteral("totalHandsB")].toInt(1);
    p.batchA         = obj[QStringLiteral("batchA")].toInt(1);
    p.batchB         = obj[QStringLiteral("batchB")].toInt(1);
    p.ratioA         = obj[QStringLiteral("ratioA")].toInt(1);
    p.ratioB         = obj[QStringLiteral("ratioB")].toInt(1);
    p.sellOpenPrice  = obj[QStringLiteral("sellOpenPrice")].toDouble();
    p.buyClosePrice  = obj[QStringLiteral("buyClosePrice")].toDouble();
    p.buyOpenPrice   = obj[QStringLiteral("buyOpenPrice")].toDouble();
    p.sellClosePrice = obj[QStringLiteral("sellClosePrice")].toDouble();
    p.cancelTimeout  = obj[QStringLiteral("cancelTimeout")].toDouble(1.0);
    p.legBPremiumPct = obj[QStringLiteral("legBPremiumPct")].toDouble(0.001);
    p.legBMaxRetry   = obj[QStringLiteral("legBMaxRetry")].toInt(10);

    applyParam(p);

    const bool shouldUseLocalState = obj[QStringLiteral("hasLocalStrategyState")].toBool(false);
    if (!restoreStrategyState()) {
        QJsonObject pos = obj[QStringLiteral("positionSnapshot")].toObject();
        localSnapshot_ = StrategyPositionSnapshot{};
        if ((shouldUseLocalState || (!obj.contains(QStringLiteral("hasLocalStrategyState"))
                                     && !pos.isEmpty()))
            && !pos.isEmpty()) {
            localSnapshot_.longA = pos[QStringLiteral("longA")].toInt();
            localSnapshot_.shortA = pos[QStringLiteral("shortA")].toInt();
            localSnapshot_.longB = pos[QStringLiteral("longB")].toInt();
            localSnapshot_.shortB = pos[QStringLiteral("shortB")].toInt();
            localSnapshot_.todayLongA = pos[QStringLiteral("todayLongA")].toInt();
            localSnapshot_.todayShortA = pos[QStringLiteral("todayShortA")].toInt();
            localSnapshot_.todayLongB = pos[QStringLiteral("todayLongB")].toInt();
            localSnapshot_.todayShortB = pos[QStringLiteral("todayShortB")].toInt();
            localSnapshot_.avgLongPriceA = pos[QStringLiteral("avgLongPriceA")].toDouble();
            localSnapshot_.avgShortPriceA = pos[QStringLiteral("avgShortPriceA")].toDouble();
            localSnapshot_.avgLongPriceB = pos[QStringLiteral("avgLongPriceB")].toDouble();
            localSnapshot_.avgShortPriceB = pos[QStringLiteral("avgShortPriceB")].toDouble();
            localSnapshot_.realizedPnl = pos[QStringLiteral("realizedPnl")].toDouble();
            localSnapshot_.tradingDay =
                pos[QStringLiteral("tradingDay")].toString().toStdString();

            if (shouldUseLocalState || snapshotHasState(localSnapshot_)) {
                normalizeSnapshotForTradingDay(localSnapshot_);
                hasLocalStrategyState_ = true;
                allowAccountPositionSync_ = false;
                applySnapshotToUi(localSnapshot_);
                persistStrategyState();
            } else {
                localSnapshot_ = StrategyPositionSnapshot{};
                hasLocalStrategyState_ = false;
                allowAccountPositionSync_ = true;
                applySnapshotToUi(localSnapshot_);
            }
        } else {
            localSnapshot_ = StrategyPositionSnapshot{};
            hasLocalStrategyState_ = false;
            allowAccountPositionSync_ = true;
            applySnapshotToUi(localSnapshot_);
        }
    }
}

// ============================================================
// 价差更新
// ============================================================
void ArbitrageWidget::onSpreadUpdate(double spread)
{
    QString txt = QString::number(spread, 'f', 3);
    lblSpreadSell_->setText(txt);
    lblSpreadBuy_->setText(txt);
}

// ============================================================
// 状态变化
// ============================================================
void ArbitrageWidget::onStateChanged(ArbitrageState state)
{
    // 如果引擎自行停止（风控等），同步按钮状态
    if (state == ArbitrageState::Stopped ||
        state == ArbitrageState::Error) {
        running_ = false;
        updateStartStopButton(false);

        if (restartPending_ && state == ArbitrageState::Stopped) {
            restartPending_ = false;
            startTrading();
        }
    }
}

// ============================================================
// 持仓变化
// ============================================================
void ArbitrageWidget::onPositionChanged(int longA, int shortA,
                                        int longB, int shortB)
{
    spinLongA_->setValue(longA);
    spinShortA_->setValue(shortA);
    spinLongB_->setValue(longB);
    spinShortB_->setValue(shortB);
}

// ============================================================
// 收集参数
// ============================================================
ArbitrageParam ArbitrageWidget::collectParam() const
{
    ArbitrageParam p{};
    p.legA           = comboLegA_->currentText().trimmed().toStdString();
    p.legB           = comboLegB_->currentText().trimmed().toStdString();
    p.spreadFormula  = editSpreadFormula_->text().trimmed().toStdString();
    if (p.spreadFormula.empty()) p.spreadFormula = "A-B";
    p.totalHandsA    = spinTotalA_->value();
    p.totalHandsB    = spinTotalB_->value();
    p.batchA         = spinBatchA_->value();
    p.batchB         = spinBatchB_->value();
    p.ratioA         = spinRatioA_->value();
    p.ratioB         = spinRatioB_->value();
    p.sellOpenPrice  = spinSellOpen_->value();
    p.buyClosePrice  = spinBuyClose_->value();
    p.buyOpenPrice   = spinBuyOpen_->value();
    p.sellClosePrice = spinSellClose_->value();
    p.cancelTimeout  = spinCancelTimeout_->value();
    p.legBPremiumPct = spinLegBPremium_->value();
    p.legBMaxRetry   = spinLegBMaxRetry_->value();
    p.isRunning      = running_;
    return p;
}

// ============================================================
// 应用参数到界面
// ============================================================
void ArbitrageWidget::applyParam(const ArbitrageParam& param)
{
    comboLegA_->setCurrentText(QString::fromStdString(param.legA));
    comboLegB_->setCurrentText(QString::fromStdString(param.legB));
    editSpreadFormula_->setText(QString::fromStdString(param.spreadFormula));
    spinTotalA_->setValue(param.totalHandsA);
    spinTotalB_->setValue(param.totalHandsB);
    spinBatchA_->setValue(param.batchA);
    spinBatchB_->setValue(param.batchB);
    spinRatioA_->setValue(param.ratioA);
    spinRatioB_->setValue(param.ratioB);
    spinSellOpen_->setValue(param.sellOpenPrice);
    spinBuyClose_->setValue(param.buyClosePrice);
    spinBuyOpen_->setValue(param.buyOpenPrice);
    spinSellClose_->setValue(param.sellClosePrice);
    spinCancelTimeout_->setValue(param.cancelTimeout);
    spinLegBPremium_->setValue(param.legBPremiumPct);
    spinLegBMaxRetry_->setValue(param.legBMaxRetry);

    auto syncPreviewSubscription = [this](const QString& leg, QString& previewLeg) {
        const QString trimmed = leg.trimmed();
        if (previewLeg == trimmed) {
            return;
        }
        if (!previewLeg.isEmpty()) {
            gateway_->unsubscribe(previewLeg.toStdString());
        }
        previewLeg = trimmed;
        if (!previewLeg.isEmpty()) {
            gateway_->subscribe(previewLeg.toStdString());
        }
    };
    syncPreviewSubscription(comboLegA_->currentText(), previewLegA_);
    syncPreviewSubscription(comboLegB_->currentText(), previewLegB_);
}

void ArbitrageWidget::closePositionsNow()
{
    restartPending_ = false;
    pendingAutoResume_ = false;
    prepareEngineFromUi();
    engine_->closePositionsNow();
    running_ = false;
    updateStartStopButton(false);
}

QJsonObject ArbitrageWidget::exportWorkspaceState() const
{
    ArbitrageParam p = collectParam();
    StrategyPositionSnapshot snapshot = snapshotFromUi();

    QJsonObject obj;
    obj[QStringLiteral("strategyKey")] = strategyKey_;
    obj[QStringLiteral("hasLocalStrategyState")] = hasLocalStrategyState_;
    obj[QStringLiteral("autoResume")] = pendingAutoResume_ || running_;
    obj[QStringLiteral("legA")] = QString::fromStdString(p.legA);
    obj[QStringLiteral("legB")] = QString::fromStdString(p.legB);
    obj[QStringLiteral("spreadFormula")] = QString::fromStdString(p.spreadFormula);
    obj[QStringLiteral("totalHandsA")] = p.totalHandsA;
    obj[QStringLiteral("totalHandsB")] = p.totalHandsB;
    obj[QStringLiteral("batchA")] = p.batchA;
    obj[QStringLiteral("batchB")] = p.batchB;
    obj[QStringLiteral("ratioA")] = p.ratioA;
    obj[QStringLiteral("ratioB")] = p.ratioB;
    obj[QStringLiteral("sellOpenPrice")] = p.sellOpenPrice;
    obj[QStringLiteral("buyClosePrice")] = p.buyClosePrice;
    obj[QStringLiteral("buyOpenPrice")] = p.buyOpenPrice;
    obj[QStringLiteral("sellClosePrice")] = p.sellClosePrice;
    obj[QStringLiteral("cancelTimeout")] = p.cancelTimeout;
    obj[QStringLiteral("legBPremiumPct")] = p.legBPremiumPct;
    obj[QStringLiteral("legBMaxRetry")] = p.legBMaxRetry;

    if (hasLocalStrategyState_) {
        QJsonObject pos;
        pos[QStringLiteral("longA")] = snapshot.longA;
        pos[QStringLiteral("shortA")] = snapshot.shortA;
        pos[QStringLiteral("longB")] = snapshot.longB;
        pos[QStringLiteral("shortB")] = snapshot.shortB;
        pos[QStringLiteral("todayLongA")] = snapshot.todayLongA;
        pos[QStringLiteral("todayShortA")] = snapshot.todayShortA;
        pos[QStringLiteral("todayLongB")] = snapshot.todayLongB;
        pos[QStringLiteral("todayShortB")] = snapshot.todayShortB;
        pos[QStringLiteral("avgLongPriceA")] = snapshot.avgLongPriceA;
        pos[QStringLiteral("avgShortPriceA")] = snapshot.avgShortPriceA;
        pos[QStringLiteral("avgLongPriceB")] = snapshot.avgLongPriceB;
        pos[QStringLiteral("avgShortPriceB")] = snapshot.avgShortPriceB;
        pos[QStringLiteral("realizedPnl")] = snapshot.realizedPnl;
        pos[QStringLiteral("tradingDay")] =
            QString::fromStdString(snapshot.tradingDay);
        obj[QStringLiteral("positionSnapshot")] = pos;
    }
    return obj;
}

void ArbitrageWidget::importWorkspaceState(const QJsonObject& obj)
{
    setStrategyKey(obj[QStringLiteral("strategyKey")].toString());
    pendingAutoResume_ = obj[QStringLiteral("autoResume")].toBool(false);

    ArbitrageParam p{};
    p.legA = obj[QStringLiteral("legA")].toString().toStdString();
    p.legB = obj[QStringLiteral("legB")].toString().toStdString();
    p.spreadFormula = obj[QStringLiteral("spreadFormula")].toString("A-B").toStdString();
    p.totalHandsA = obj[QStringLiteral("totalHandsA")].toInt(1);
    p.totalHandsB = obj[QStringLiteral("totalHandsB")].toInt(1);
    p.batchA = obj[QStringLiteral("batchA")].toInt(1);
    p.batchB = obj[QStringLiteral("batchB")].toInt(1);
    p.ratioA = obj[QStringLiteral("ratioA")].toInt(1);
    p.ratioB = obj[QStringLiteral("ratioB")].toInt(1);
    p.sellOpenPrice = obj[QStringLiteral("sellOpenPrice")].toDouble();
    p.buyClosePrice = obj[QStringLiteral("buyClosePrice")].toDouble();
    p.buyOpenPrice = obj[QStringLiteral("buyOpenPrice")].toDouble();
    p.sellClosePrice = obj[QStringLiteral("sellClosePrice")].toDouble();
    p.cancelTimeout = obj[QStringLiteral("cancelTimeout")].toDouble(1.0);
    p.legBPremiumPct = obj[QStringLiteral("legBPremiumPct")].toDouble(0.001);
    p.legBMaxRetry = obj[QStringLiteral("legBMaxRetry")].toInt(10);
    p.isRunning = false;

    applyParam(p);

    // 优先从 strategy_state 文件恢复仓位（崩溃场景下比 workspace.json 更新）
    if (!restoreStrategyState()) {
        const bool shouldUseLocalState = obj[QStringLiteral("hasLocalStrategyState")].toBool(false);
        QJsonObject pos = obj[QStringLiteral("positionSnapshot")].toObject();
        localSnapshot_ = StrategyPositionSnapshot{};
        if ((shouldUseLocalState || (!obj.contains(QStringLiteral("hasLocalStrategyState"))
                                     && !pos.isEmpty()))
            && !pos.isEmpty()) {
            localSnapshot_.longA = pos[QStringLiteral("longA")].toInt();
            localSnapshot_.shortA = pos[QStringLiteral("shortA")].toInt();
            localSnapshot_.longB = pos[QStringLiteral("longB")].toInt();
            localSnapshot_.shortB = pos[QStringLiteral("shortB")].toInt();
            localSnapshot_.todayLongA = pos[QStringLiteral("todayLongA")].toInt();
            localSnapshot_.todayShortA = pos[QStringLiteral("todayShortA")].toInt();
            localSnapshot_.todayLongB = pos[QStringLiteral("todayLongB")].toInt();
            localSnapshot_.todayShortB = pos[QStringLiteral("todayShortB")].toInt();
            localSnapshot_.avgLongPriceA = pos[QStringLiteral("avgLongPriceA")].toDouble();
            localSnapshot_.avgShortPriceA = pos[QStringLiteral("avgShortPriceA")].toDouble();
            localSnapshot_.avgLongPriceB = pos[QStringLiteral("avgLongPriceB")].toDouble();
            localSnapshot_.avgShortPriceB = pos[QStringLiteral("avgShortPriceB")].toDouble();
            localSnapshot_.realizedPnl = pos[QStringLiteral("realizedPnl")].toDouble();
            localSnapshot_.tradingDay =
                pos[QStringLiteral("tradingDay")].toString().toStdString();
            if (shouldUseLocalState || snapshotHasState(localSnapshot_)) {
                normalizeSnapshotForTradingDay(localSnapshot_);
                hasLocalStrategyState_ = true;
                allowAccountPositionSync_ = false;
                applySnapshotToUi(localSnapshot_);
                persistStrategyState();
            } else {
                localSnapshot_ = StrategyPositionSnapshot{};
                hasLocalStrategyState_ = false;
                allowAccountPositionSync_ = true;
                applySnapshotToUi(localSnapshot_);
            }
        } else {
            localSnapshot_ = StrategyPositionSnapshot{};
            hasLocalStrategyState_ = false;
            allowAccountPositionSync_ = true;
            applySnapshotToUi(localSnapshot_);
        }
    }

    running_ = false;
    updateStartStopButton(false);
}
