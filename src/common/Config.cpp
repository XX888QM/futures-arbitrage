#include "Config.h"

#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QByteArray>

#include <iomanip>
#include <sstream>

// ============================================================
// XOR 加密/解密（对称操作）
// ============================================================
std::string Config::xorEncrypt(const std::string& input, char key) {
    std::string output;
    output.reserve(input.size());
    for (char ch : input) {
        output.push_back(static_cast<char>(ch ^ key));
    }
    return output;
}

// ============================================================
// 二进制 -> 十六进制字符串
// ============================================================
std::string Config::toHex(const std::string& input) {
    std::ostringstream oss;
    for (unsigned char ch : input) {
        oss << std::hex << std::setfill('0') << std::setw(2)
            << static_cast<int>(ch);
    }
    return oss.str();
}

// ============================================================
// 十六进制字符串 -> 二进制
// ============================================================
std::string Config::fromHex(const std::string& hex) {
    std::string output;
    output.reserve(hex.size() / 2);
    for (std::size_t i = 0; i + 1 < hex.size(); i += 2) {
        unsigned int byte = 0;
        std::istringstream iss(hex.substr(i, 2));
        iss >> std::hex >> byte;
        output.push_back(static_cast<char>(byte));
    }
    return output;
}

// ============================================================
// 从JSON文件加载配置
// ============================================================
bool Config::loadFromFile(const std::string& path) {
    QFile file(QString::fromStdString(path));
    if (!file.open(QIODevice::ReadOnly | QIODevice::Text)) {
        return false;
    }

    QByteArray data = file.readAll();
    file.close();

    QJsonParseError parseError;
    QJsonDocument doc = QJsonDocument::fromJson(data, &parseError);
    if (parseError.error != QJsonParseError::NoError) {
        return false;
    }

    QJsonObject root = doc.object();

    // 登录信息
    QJsonObject login = root["login"].toObject();
    brokerId  = login["brokerId"].toString().toStdString();
    userId    = login["userId"].toString().toStdString();
    appId     = login["appId"].toString().toStdString();
    authCode  = login["authCode"].toString().toStdString();
    mdFront   = login["mdFront"].toString().toStdString();
    tdFront   = login["tdFront"].toString().toStdString();

    // 密码：XOR加密存储，读取时解密
    std::string encryptedHex = login["password"].toString().toStdString();
    if (!encryptedHex.empty()) {
        password = xorEncrypt(fromHex(encryptedHex));
    } else {
        password.clear();
    }

    // 风控配置
    QJsonObject risk = root["risk"].toObject();
    riskConfig.maxTotalLoss       = risk["maxTotalLoss"].toDouble(10000.0);
    riskConfig.maxOrdersPerSecond = risk["maxOrdersPerSecond"].toInt(5);
    riskConfig.maxCancelCount     = risk["maxCancelCount"].toInt(500);
    riskConfig.enableLimitCheck   = risk["enableLimitCheck"].toBool(true);
    riskConfig.enableTakeProfitClose =
        risk["enableTakeProfitClose"].toBool(false);
    riskConfig.takeProfitEquity =
        risk["takeProfitEquity"].toDouble(0.0);
    riskConfig.takeProfitStartMinutes =
        risk["takeProfitStartMinutes"].toInt(510);
    riskConfig.takeProfitEndMinutes =
        risk["takeProfitEndMinutes"].toInt(900);

    return true;
}

// ============================================================
// 保存配置到JSON文件
// ============================================================
bool Config::saveToFile(const std::string& path) const {
    QJsonObject login;
    login["brokerId"] = QString::fromStdString(brokerId);
    login["userId"]   = QString::fromStdString(userId);
    login["appId"]    = QString::fromStdString(appId);
    login["authCode"] = QString::fromStdString(authCode);
    login["mdFront"]  = QString::fromStdString(mdFront);
    login["tdFront"]  = QString::fromStdString(tdFront);

    // 密码：XOR加密后转十六进制存储
    login["password"] = QString::fromStdString(toHex(xorEncrypt(password)));

    QJsonObject risk;
    risk["maxTotalLoss"]       = riskConfig.maxTotalLoss;
    risk["maxOrdersPerSecond"] = riskConfig.maxOrdersPerSecond;
    risk["maxCancelCount"]     = riskConfig.maxCancelCount;
    risk["enableLimitCheck"]   = riskConfig.enableLimitCheck;
    risk["enableTakeProfitClose"] = riskConfig.enableTakeProfitClose;
    risk["takeProfitEquity"]      = riskConfig.takeProfitEquity;
    risk["takeProfitStartMinutes"] = riskConfig.takeProfitStartMinutes;
    risk["takeProfitEndMinutes"]   = riskConfig.takeProfitEndMinutes;

    QJsonObject root;
    root["login"] = login;
    root["risk"]  = risk;

    QJsonDocument doc(root);

    QFile file(QString::fromStdString(path));
    if (!file.open(QIODevice::WriteOnly | QIODevice::Text)) {
        return false;
    }

    file.write(doc.toJson(QJsonDocument::Indented));
    file.close();
    return true;
}
