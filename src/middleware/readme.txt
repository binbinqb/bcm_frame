本目录现在只剩 shell —— 它是**唯一进构建**的中间件（CONFIG_SHELL，3 907 行）。

原同目录的 dbc / isotp / nvm / uds 已于 2026-10-27 迁到 ref/middleware_cva/：
它们是 CVA 例程/参考件，零调用、未绑 HAL、不能直接编译，留在 src/ 里会污染搜索结果，
也会让人误以为"中间层已经有代码"。取料与对拍说明见 ref/README.md。

shell 的目标位置是 src/util/shell（源码组织文档 §6 批 1）；迁移前先改 halmodel 的
SHELL_SOURCES / SHELL_INCLUDES 与 Kconfig，不要只搬目录。
