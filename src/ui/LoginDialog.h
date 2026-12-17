#pragma once

#include "../common/Config.h"

#include <QDialog>
#include <QCheckBox>
#include <QLineEdit>
#include <QPushButton>

// ============================================================
// LoginDialog -- 登录对话框
// ============================================================
class LoginDialog : public QDialog {
    Q_OBJECT

public:
    explicit LoginDialog(QWidget* parent = nullptr);

    /// 从界面控件收集配置（调用方在 exec()==Accepted 后读取）
    Config getConfig() const;

    /// 用已有配置填充界面（如"记住密码"场景）
    void setConfig(const Config& cfg);

    /// 是否勾选了"记住密码"
    bool isRememberChecked() const;

private:
    void setupUi();

    QLineEdit*   editBrokerId_;
    QLineEdit*   editUserId_;
    QLineEdit*   editPassword_;
    QLineEdit*   editAppId_;
    QLineEdit*   editAuthCode_;
    QLineEdit*   editMdFront_;
    QLineEdit*   editTdFront_;

    QCheckBox*   chkRemember_;
    QPushButton* btnLogin_;
    QPushButton* btnCancel_;
};
