cmake_minimum_required(VERSION 3.16)
project(FuturesArbitrage VERSION 1.0.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)

# MSVC UTF-8 支持（解决中文乱码）
if(MSVC)
    add_compile_options(/utf-8)
endif()

# Qt5
find_package(Qt5 REQUIRED COMPONENTS Core Widgets)

# ============================================================
# 源文件
# ============================================================
set(COMMON_SOURCES
    src/common/Config.cpp
)

set(GATEWAY_SOURCES
    src/gateway/CtpGateway.cpp
    src/gateway/CtpMdSpi.cpp
    src/gateway/CtpTdSpi.cpp
)

set(ENGINE_SOURCES
    src/engine/ArbitrageEngine.cpp
    src/engine/OrderManager.cpp
    src/engine/RiskManager.cpp
)

set(UI_SOURCES
    src/ui/MainWindow.cpp
    src/ui/ArbitrageWidget.cpp
    src/ui/LoginDialog.cpp
)

set(ALL_SOURCES
    src/main.cpp
    ${COMMON_SOURCES}
    ${GATEWAY_SOURCES}
    ${ENGINE_SOURCES}
    ${UI_SOURCES}
)

# MOC 需要的头文件
set(MOC_HEADERS
    src/gateway/CtpGateway.h
    src/engine/ArbitrageEngine.h
    src/engine/OrderManager.h
    src/engine/RiskManager.h
    src/ui/MainWindow.h
    src/ui/ArbitrageWidget.h
    src/ui/LoginDialog.h
)

# ============================================================
# 公共 include 路径
# ============================================================
set(COMMON_INCLUDES
    ${CMAKE_SOURCE_DIR}/ctp/include
    ${CMAKE_SOURCE_DIR}/src
)

# ============================================================
# 平台判断
# ============================================================
if(WIN32)
    # ========================================================
    # Windows: 三个独立版本，链接真实CTP dll/lib
    # ========================================================
    macro(add_arbitrage_target TARGET_NAME CTP_DIR CTP_INCLUDE_DIR)
        add_executable(${TARGET_NAME} WIN32 ${ALL_SOURCES} ${MOC_HEADERS})

        target_include_directories(${TARGET_NAME} PRIVATE
            ${CMAKE_SOURCE_DIR}/${CTP_INCLUDE_DIR}
            ${CMAKE_SOURCE_DIR}/src
        )

        target_link_libraries(${TARGET_NAME} PRIVATE
            Qt5::Core
            Qt5::Widgets
            dbghelp
            ${CMAKE_SOURCE_DIR}/ctp/${CTP_DIR}/thostmduserapi_se.lib
            ${CMAKE_SOURCE_DIR}/ctp/${CTP_DIR}/thosttraderapi_se.lib
        )

        set_target_properties(${TARGET_NAME} PROPERTIES
            RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/bin/${CTP_DIR}
        )

        # 编译后复制dll到exe同目录
        add_custom_command(TARGET ${TARGET_NAME} POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E copy_if_different
                ${CMAKE_SOURCE_DIR}/ctp/${CTP_DIR}/thostmduserapi_se.dll
                $<TARGET_FILE_DIR:${TARGET_NAME}>
            COMMAND ${CMAKE_COMMAND} -E copy_if_different
                ${CMAKE_SOURCE_DIR}/ctp/${CTP_DIR}/thosttraderapi_se.dll
                $<TARGET_FILE_DIR:${TARGET_NAME}>
            COMMAND ${CMAKE_COMMAND} -E copy_if_different
                ${CMAKE_SOURCE_DIR}/config/default.json
                $<TARGET_FILE_DIR:${TARGET_NAME}>/config.json
            COMMENT "复制 ${CTP_DIR} dll 和配置文件到输出目录"
        )
    endmacro()

    # SimNow 标准CTP版（CTP 6.7.11）
    add_arbitrage_target(Arbitrage_SimNow simnow ctp/include)

    # 融航仿CTP版（CTP 6.7.2）
    add_arbitrage_target(Arbitrage_RongHang ronghang ctp/include_672)

    # 融航版额外依赖DLL
    file(GLOB RONGHANG_EXTRA_DLLS ${CMAKE_SOURCE_DIR}/ctp/ronghang/*.dll)
    add_custom_command(TARGET Arbitrage_RongHang POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            ${RONGHANG_EXTRA_DLLS}
            $<TARGET_FILE_DIR:Arbitrage_RongHang>
        COMMENT "复制融航额外依赖DLL到输出目录"
    )

    # 杰宜斯仿CTP版（CTP 6.7.11）
    add_arbitrage_target(Arbitrage_Jees jees ctp/include)

else()
    # ========================================================
    # macOS / Linux: 使用CTP Stub编译验证（不可实际交易）
    # ========================================================
    message(STATUS "非Windows平台: 使用CTP Stub编译，仅用于代码验证")

    set(STUB_SOURCES ctp/stub/ctp_stub.cpp)

    add_executable(Arbitrage_Dev ${ALL_SOURCES} ${MOC_HEADERS} ${STUB_SOURCES})

    target_include_directories(Arbitrage_Dev PRIVATE ${COMMON_INCLUDES})

    target_link_libraries(Arbitrage_Dev PRIVATE
        Qt5::Core
        Qt5::Widgets
    )

    set_target_properties(Arbitrage_Dev PROPERTIES
        RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/bin
    )
endif()
