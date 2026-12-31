#ifndef DARKTHEME_H
#define DARKTHEME_H

#include <QString>

/* 暗黑系统一配色（各模块着色/高亮均引用此处，保证风格一致） */
namespace DarkTheme {
    static const char *BG         = "#181a20";  /* 窗口主背景 */
    static const char *PANEL      = "#22252d";  /* 分组面板 */
    static const char *SURFACE    = "#1c1f26";  /* 输入框/表格/下拉 */
    static const char *LOG_BG     = "#13151a";  /* 日志/数据显示区 */
    static const char *BORDER     = "#363b47";  /* 边框 */
    static const char *TEXT       = "#d6dae3";  /* 主文字 */
    static const char *TEXT_DIM   = "#8b91a0";  /* 次要/提示文字 */
    static const char *ACCENT     = "#3b82f6";  /* 强调蓝(选中) */
    static const char *OK         = "#4ade80";  /* 成功/已连接 */
    static const char *ERR        = "#f87171";  /* 错误/未连接 */
    static const char *WARN       = "#fbbf24";  /* 警告/命中高亮文字 */
    static const char *TX         = "#60a5fa";  /* 下发日志 */
    static const char *RSP        = "#4ade80";  /* 应答日志 */
    static const char *EV         = "#fb923c";  /* 事件帧日志 */
    static const char *HIT_BG     = "#443b1e";  /* 命中行底 */
    static const char *REGULAR_BG = "#54441c";  /* 规律连对行底 */
}

/* 全局暗黑 QSS：覆盖所有控件，界面结构与交互保持不变 */
static const char *DARK_QSS = R"QSS(
QWidget {
    background-color: #181a20;
    color: #d6dae3;
    outline: 0;
}
QMainWindow, QDialog { background-color: #181a20; }

/* 界面控件统一字体（不含 QTextEdit / QPlainTextEdit，保留代码里的 Consolas 等宽字体） */
QGroupBox, QLabel, QPushButton, QComboBox, QSpinBox, QDoubleSpinBox,
QCheckBox, QListWidget, QTableWidget, QTableView, QHeaderView, QMenu {
    font-family: "Microsoft YaHei UI", "Segoe UI", sans-serif;
    font-size: 12px;
}

/* 分组框 */
QGroupBox {
    background-color: #22252d;
    border: 1px solid #363b47;
    border-radius: 6px;
    margin-top: 12px;
    padding: 14px 10px 10px 10px;
    font-weight: bold;
}
QGroupBox::title {
    subcontrol-origin: margin;
    subcontrol-position: top left;
    left: 12px;
    padding: 0 6px;
    color: #93c5fd;
    font-weight: bold;
}

/* 标签 */
QLabel { background: transparent; color: #d6dae3; }

/* 按钮 */
QPushButton {
    background-color: #2e3340;
    color: #e2e6ef;
    border: 1px solid #434a5a;
    border-radius: 4px;
    padding: 5px 12px;
    min-height: 20px;
}
QPushButton:hover   { background-color: #3a4050; border-color: #5b6478; }
QPushButton:pressed { background-color: #272c38; }
QPushButton:disabled { background-color: #242730; color: #6b7280; border-color: #333844; }
QPushButton:default { border-color: #3b82f6; }
QPushButton:focus   { border-color: #3b82f6; }

/* 下拉框 */
QComboBox {
    background-color: #1c1f26;
    color: #d6dae3;
    border: 1px solid #3a4050;
    border-radius: 4px;
    padding: 4px 8px;
    min-height: 20px;
}
QComboBox:hover { border-color: #5b6478; }
QComboBox:focus { border-color: #3b82f6; }
QComboBox::drop-down {
    border: 0; width: 22px;
    subcontrol-origin: padding; subcontrol-position: top right;
}
QComboBox::down-arrow {
    image: none;
    border-left: 5px solid transparent;
    border-right: 5px solid transparent;
    border-top: 6px solid #9aa2b2;
    width: 0; height: 0;
    margin-right: 6px;
}
QComboBox QAbstractItemView {
    background-color: #22252d;
    color: #d6dae3;
    border: 1px solid #3a4050;
    selection-background-color: #3b82f6;
    selection-color: #ffffff;
    outline: 0;
}

/* 输入框 / 数字框 */
QLineEdit, QSpinBox, QDoubleSpinBox {
    background-color: #1c1f26;
    color: #e2e6ef;
    border: 1px solid #3a4050;
    border-radius: 4px;
    padding: 4px 8px;
    min-height: 20px;
    selection-background-color: #3b82f6;
    selection-color: #ffffff;
}
QLineEdit:focus, QSpinBox:focus, QDoubleSpinBox:focus { border-color: #3b82f6; }
QSpinBox::up-button, QDoubleSpinBox::up-button,
QSpinBox::down-button, QDoubleSpinBox::down-button {
    background-color: #2e3340;
    border: 0; width: 16px;
    subcontrol-origin: border;
}
QSpinBox::up-button, QDoubleSpinBox::up-button {
    subcontrol-position: top right; border-top-right-radius: 3px;
}
QSpinBox::down-button, QDoubleSpinBox::down-button {
    subcontrol-position: bottom right; border-bottom-right-radius: 3px;
}
QSpinBox::up-arrow, QDoubleSpinBox::up-arrow {
    image: none;
    border-left: 4px solid transparent; border-right: 4px solid transparent;
    border-bottom: 5px solid #9aa2b2; width: 0; height: 0;
}
QSpinBox::down-arrow, QDoubleSpinBox::down-arrow {
    image: none;
    border-left: 4px solid transparent; border-right: 4px solid transparent;
    border-top: 5px solid #9aa2b2; width: 0; height: 0;
}

/* 复选框：勾选态用蓝色底 + 白色对勾，未勾选深色底，状态一眼可辨 */
QCheckBox { color: #d6dae3; spacing: 6px; }
QCheckBox::indicator {
    width: 16px; height: 16px;
    border: 1px solid #5a6478;
    border-radius: 3px;
    background: #1c1f26;
}
QCheckBox::indicator:hover { border-color: #7d89a0; }
QCheckBox::indicator:checked {
    background: #3b82f6;
    border: 1px solid #3b82f6;
    image: url(:/check.png);
}
QCheckBox::indicator:checked:hover { background: #4b8df8; border-color: #4b8df8; }
QCheckBox::indicator:pressed { background: #2563eb; }
QCheckBox::indicator:disabled { background: #242730; border-color: #333844; }

/* 日志 / 只读文本区 */
QTextEdit, QPlainTextEdit {
    background-color: #13151a;
    color: #d6dae3;
    border: 1px solid #363b47;
    border-radius: 4px;
    padding: 6px;
    selection-background-color: #3b82f6;
    selection-color: #ffffff;
}

/* 表格 */
QTableWidget, QTableView {
    background-color: #1c1f26;
    alternate-background-color: #20232b;
    color: #d6dae3;
    border: 1px solid #363b47;
    border-radius: 4px;
    gridline-color: #2e3340;
    selection-background-color: #2d4a7c;
    selection-color: #ffffff;
    outline: 0;
}
QTableWidget::item, QTableView::item { padding: 3px 5px; }
QHeaderView::section {
    background-color: #2b2f3a;
    color: #b8c0d0;
    border: 0;
    border-right: 1px solid #3a4050;
    border-bottom: 1px solid #3a4050;
    padding: 5px 6px;
    font-weight: bold;
}
QHeaderView::section:hover { background-color: #363c4a; }
QTableCornerButton::section { background-color: #2b2f3a; border: 0; }

/* 页签（QTabWidget / QTabBar）：暗色，选中态强调蓝下划线 */
QTabWidget::pane {
    background-color: #1c1f26;
    border: 1px solid #363b47;
    border-radius: 4px;
    top: -1px;
}
QTabBar {
    background-color: #181a20;
    border-bottom: 1px solid #363b47;
}
QTabBar::tab {
    background-color: #22252d;
    color: #8b91a0;
    border: 1px solid #363b47;
    border-bottom: 0;
    border-top-left-radius: 4px;
    border-top-right-radius: 4px;
    padding: 6px 16px;
    margin-right: 2px;
    font-family: "Microsoft YaHei UI", "Segoe UI", sans-serif;
    font-size: 12px;
    min-width: 84px;
}
QTabBar::tab:hover { background-color: #2e3340; color: #d6dae3; }
QTabBar::tab:selected {
    background-color: #1c1f26;
    color: #e2e6ef;
    border-color: #3b82f6;
    border-bottom: 2px solid #3b82f6;
    font-weight: bold;
}
QTabBar::tab:!selected { margin-top: 2px; }

/* 导航列表（主导航与模块内子导航统一） */
QListWidget {
    background-color: #1e2129;
    color: #d6dae3;
    border: 1px solid #363b47;
    border-radius: 6px;
    padding: 4px;
    outline: 0;
    font-size: 13px;
}
QListWidget::item {
    padding: 9px 10px;
    border-radius: 4px;
    border-left: 3px solid transparent;
    color: #c7ccd8;
}
QListWidget::item:hover:!selected { background-color: #2b303c; color: #ffffff; }
QListWidget::item:selected {
    background-color: #253b5e;
    border-left: 3px solid #3b82f6;
    color: #ffffff;
    font-weight: bold;
}

/* 滚动条 */
QScrollBar:vertical {
    background: #1c1f26; width: 10px; margin: 0; border: 0;
}
QScrollBar::handle:vertical {
    background: #3a4050; border-radius: 5px; min-height: 24px; margin: 2px;
}
QScrollBar::handle:vertical:hover { background: #50586b; }
QScrollBar::add-line:vertical, QScrollBar::sub-line:vertical { height: 0; }
QScrollBar::add-page:vertical, QScrollBar::sub-page:vertical { background: transparent; }
QScrollBar:horizontal {
    background: #1c1f26; height: 10px; margin: 0; border: 0;
}
QScrollBar::handle:horizontal {
    background: #3a4050; border-radius: 5px; min-width: 24px; margin: 2px;
}
QScrollBar::handle:horizontal:hover { background: #50586b; }
QScrollBar::add-line:horizontal, QScrollBar::sub-line:horizontal { width: 0; }
QScrollBar::add-page:horizontal, QScrollBar::sub-page:horizontal { background: transparent; }

/* 右键菜单 */
QMenu {
    background-color: #252933;
    color: #d6dae3;
    border: 1px solid #434a5a;
    border-radius: 4px;
    padding: 4px;
}
QMenu::item { padding: 6px 24px; border-radius: 3px; }
QMenu::item:selected { background-color: #3b82f6; color: #ffffff; }
QMenu::separator { height: 1px; background: #3a4050; margin: 4px 2px; }

/* 提示气泡 / 消息框 */
QToolTip {
    background-color: #252933;
    color: #e2e6ef;
    border: 1px solid #4a5263;
    padding: 4px 6px;
}
QMessageBox { background-color: #22252d; }
QMessageBox QLabel { color: #d6dae3; }
)QSS";

#endif // DARKTHEME_H
