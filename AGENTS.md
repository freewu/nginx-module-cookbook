# AGENTS.md

本文件给在此仓库中工作的 AI 助手 / 协作者约定。

## 每次开发完成后必须提交并推送

每次任务（功能、修复、文档、重构等）完成后，**必须**完成下面两步，不要留下未提交的改动：

```bash
# 1) 提交（一个逻辑改动一个 commit，提交信息用中文 + Conventional Commits 前缀）
git add -A
git commit -m "docs: 说明本次改动"

# 2) 推送到远程（origin/main）
git push
```

约定：

- 提交前先自检：`just ci`（= `check-just` + `check-docs` + `doctor`）。`check-docs` 会重跑
  `sync-code-readme.sh` 和 `gen-docs.sh`，若 `chapter*/README.md`、`_sidebar.md`、`ebook.md`
  被改动，说明派生产物需要更新，要一起提交。
- 提交信息沿用仓库现有风格：`feat:` / `fix:` / `docs:` / `chore:` / `style:` / `test:` +
  简短中文描述，必要时加正文条目。
- 只提交本任务相关的改动，避免把无关的本地临时文件（编译产物、`*.so`、日志）带进来。
- push 到 `main` 会触发 GitHub Pages 部署与 epub 制品构建（见 `.github/workflows/`）；
  推送前确保 CI 检查通过，必要时用 `git push --dry-run` 先确认。
- 若推送被拒绝（远程有新提交），先 `git pull --rebase` 再推，不要强推 `main`。

## 常用命令

```bash
just              # 列出全部任务
just ci           # 提交前自检
just docs-all     # 同步章节代码 + 重新生成 _sidebar.md / ebook.md
just build        # 编译全部章节动态模块
just demo         # 启动 + 冒烟测试 + 停止
```
