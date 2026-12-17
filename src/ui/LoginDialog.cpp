#include "LoginDialog.h"

#include <QFormLayout>
#include <QHBoxLayout>
#include <QVBoxLayout>
#include <QMessageBox>

// ============================================================
// 构造
// ============================================================
LoginDialog::LoginDialog(QWidget* parent)
    : QDialog(parent)
{
    setupUi();
    setWindowTitle(QStringLiteral("CTP 登录"));
    setFixedSize(420, 340);
}

// ============================================================
// 界面初始化
// ============================================================
void LoginDialog::setupUi()
{
    // 输入框
    editBrokerId_ = new QLineEdit(this);
    editUserId_   = new QLineEdit(this);
    editPassword_ = new QLineEdit(this);
    editPassword_->setEchoMode(QLineEdit::Password);

    editAppId_    = new QLineEdit(this);
    editAuthCode_ = new QLineEdit(this);

    editMdFront_  = new QLineEdit(this);
    editTdFront_  = new QLineEdit(this);

    // 记住密码
    chkRemember_ = new QCheckBox(QStringLiteral("记住密码"), this);

    // 按钮
    btnLogin_  = new QPushButton(QStringLiteral("登录"), this);
    btnCancel_ = new QPushButton(QStringLiteral("取消"), this);

    // ---- 表单布局 ----
    auto* formLayout = new QFormLayout;
    formLayout->addRow(QStringLiteral("BrokerID:"),       editBrokerId_);
    formLayout->addRow(QStringLiteral("UserID:"),         editUserId_);
    formLayout->addRow(QStringLiteral("Password:"),       editPassword_);
    formLayout->addRow(QStringLiteral("AppID:"),          editAppId_);
    formLayout->addRow(QStringLiteral("AuthCode:"),       editAuthCode_);
    formLayout->addRow(QStringLiteral("行情前置地址:"),     editMdFront_);
    formLayout->addRow(QStringLiteral("交易前置地址:"),     editTdFront_);
    formLayout->addRow(QString(), chkRemember_);

    // ---- 按钮行 ----
    auto* btnLayout = new QHBoxLayout;
    btnLayout->addStretch();
    btnLayout->addWidget(btnLogin_);
    btnLayout->addWidget(btnCancel_);

    // ---- 主布局 ----
    auto* mainLayout = new QVBoxLayout(this);
    mainLayout->addLayout(formLayout);
    mainLayout->addLayout(btnLayout);

    // ---- 信号槽 ----
    connect(btnLogin_, &QPushButton::clicked, this, [this]() {
        if (editUserId_->text().trimmed().isEmpty() ||
            editPassword_->text().isEmpty()) {
            QMessageBox::warning(this, QStringLiteral("提示"),
                                 QStringLiteral("UserID 和密码不能为空"));
            return;
        }
        if (editMdFront_->text().trimmed().isEmpty() ||
            editTdFront_->text().trimmed().isEmpty()) {
            QMessageBox::warning(this, QStringLiteral("提示"),
                                 QStringLiteral("前置地址不能为空"));
            return;
        }
        accept();
    });
    connect(btnCancel_, &QPushButton::clicked, this, &QDialog::reject);
}

// ============================================================
// 从界面收集配置
// ============================================================
Config LoginDialog::getConfig() const
{
    Config cfg;
    cfg.brokerId = editBrokerId_->text().trimmed().toStdString();
    cfg.userId   = editUserId_->text().trimmed().toStdString();
    cfg.password = editPassword_->text().toStdString();
    cfg.appId    = editAppId_->text().trimmed().toStdString();
    cfg.authCode = editAuthCode_->text().trimmed().toStdString();
    cfg.mdFront  = editMdFront_->text().trimmed().toStdString();
    cfg.tdFront  = editTdFront_->text().trimmed().toStdString();
    return cfg;
}

// ============================================================
// 用已有配置填充界面
// ============================================================
void LoginDialog::setConfig(const Config& cfg)
{
    editBrokerId_->setText(QString::fromStdString(cfg.brokerId));
    editUserId_->setText(QString::fromStdString(cfg.userId));
    editPassword_->setText(QString::fromStdString(cfg.password));
    editAppId_->setText(QString::fromStdString(cfg.appId));
    editAuthCode_->setText(QString::fromStdString(cfg.authCode));
    editMdFront_->setText(QString::fromStdString(cfg.mdFront));
    editTdFront_->setText(QString::fromStdString(cfg.tdFront));
    chkRemember_->setChecked(true);
}

bool LoginDialog::isRememberChecked() const
{
    return chkRemember_->isChecked();
}
