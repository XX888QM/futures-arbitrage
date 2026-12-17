#!/usr/bin/env python3
from pathlib import Path


ROOT = Path(__file__).resolve().parents[1]


def read(path: str) -> str:
    return (ROOT / path).read_text(encoding="utf-8")


def test_contracts_are_not_loaded_as_combo_items_per_strategy_window():
    src = read("src/ui/ArbitrageWidget.cpp")
    forbidden = [
        "comboLegA_->addItem(name);",
        "comboLegB_->addItem(name);",
    ]
    for needle in forbidden:
        assert needle not in src, f"per-window full contract combo item load remains: {needle}"


def test_market_ticks_are_not_logged_per_tick():
    src = read("src/gateway/CtpMdSpi.cpp")
    assert '[MdSpi] 行情:' not in src, "per-tick market data qDebug logging remains"


def test_login_timeout_stop_never_blocks_ctp_callback_thread():
    src = read("src/gateway/CtpGateway.cpp")
    assert "Qt::BlockingQueuedConnection" not in src, (
        "BlockingQueuedConnection in gateway can deadlock against "
        "Release() joining CTP callback threads"
    )


def test_strategy_subwindows_are_destroyed_on_close():
    src = read("src/ui/MainWindow.cpp")
    assert "WA_DeleteOnClose" in src, (
        "MDI subwindows must be destroyed on close, otherwise hidden "
        "zombie widgets/engines keep processing ticks"
    )


def test_gateway_disconnects_inside_close_event():
    src = read("src/ui/MainWindow.cpp")
    close_event = src.split("MainWindow::closeEvent")[1].split("\n}\n")[0]
    assert "gateway_->disconnect();" in close_event, (
        "CTP must be disconnected before the event loop exits so callback "
        "threads die before Qt object destruction"
    )


def test_close_event_always_saves_workspace_after_login():
    src = read("src/ui/MainWindow.cpp")
    assert "QFile::remove(workspacePath())" not in src, (
        "closing the app must never delete workspace.json"
    )
    close_event = src.split("MainWindow::closeEvent")[1].split("\n}\n")[0]
    assert "saveWorkspace();" in close_event, (
        "closeEvent must auto-save the workspace for logged-in sessions"
    )


def test_completer_selection_triggers_subscription():
    src = read("src/ui/ArbitrageWidget.cpp")
    assert "QCompleter::activated" in src, (
        "completer popup selection must trigger preview subscription; "
        "textActivated does not fire when combo item list is empty"
    )


if __name__ == "__main__":
    test_contracts_are_not_loaded_as_combo_items_per_strategy_window()
    test_market_ticks_are_not_logged_per_tick()
    test_login_timeout_stop_never_blocks_ctp_callback_thread()
    test_strategy_subwindows_are_destroyed_on_close()
    test_gateway_disconnects_inside_close_event()
    test_close_event_always_saves_workspace_after_login()
    test_completer_selection_triggers_subscription()
