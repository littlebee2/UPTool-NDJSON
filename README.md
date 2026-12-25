# UPTool-NDJSON

Qt JSON 串口上位机（CMake + Qt 5.14.2 + Ninja）。

左侧 QListWidget 导航 + 右侧 QStackedWidget 多模块架构：
- SerialModule：串口配置 / 数据收发 / 命令测试
- Si3933Module：SI3933 profile 与解码阈值配置
- Cmt2300Module：CMT2300 配置（空占位）

共享通信核心 SerialLink 负责 NDJSON 切帧、应答配对、拔插检测与关闭态定时刷新。
源码从本地 E-SafeNet 加密工作区明文导出，双击 build.bat 一键重建。
