#pragma once

#include "Types.h"
#include <string>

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

private:
    // 简单XOR加密/解密密码
    static std::string xorEncrypt(const std::string& input, char key = 0x7B);
    static std::string toHex(const std::string& input);
    static std::string fromHex(const std::string& hex);
};
