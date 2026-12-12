# Nginx Module Cookbook

[![License: MIT](https://img.shields.io/badge/License-MIT-yellow.svg)](LICENSE)
[![CI](https://github.com/eastar/nginx-module-cookbook/actions/workflows/ci.yml/badge.svg)](https://github.com/freewu/nginx-module-cookbook/actions/workflows/ci.yml)
[![Nginx](https://img.shields.io/badge/nginx-1.28-0aa344?logo=nginx&logoColor=white)](https://nginx.org/)
[![C](https://img.shields.io/badge/C-A8B9CC?logo=c&logoColor=white)](https://nginx.org/en/docs/dev/development_guide.html)
[![Build](https://img.shields.io/badge/build-configure%20%2B%20make-success)](https://nginx.org/en/docs/dev/development_guide.html)
![Platform](https://img.shields.io/badge/platform-Linux-FCC624?logo=linux&logoColor=black)

基于 Nginx 的模块开发教程。

从零开始，用 8 个循序渐进的章节，覆盖 Nginx 模块开发的核心知识点：
开发环境搭建、content handler、分级配置、阶段（phase）处理、自定义变量、
响应头过滤器、响应体过滤器、子请求（subrequest）与内部鉴权。

所有示例都以**动态模块**（`--add-dynamic-module`）方式编译，无需重新编译整个
Nginx 就能加载调试；每章都是一个独立可编译的模块，代码带**详细中文注释**。

## Plan

| 章节 | 主题 | 内容 |
| --- | --- | --- |
| [chapter1](chapter1/) | Hello World | 最小可用的 HTTP 模块：content handler 返回 `Hello, World!` |
| [chapter2](chapter2/) | 配置指令与分级配置 | `hello_text` / `hello_times`，create + merge loc conf |
| [chapter3](chapter3/) | 阶段处理器 | 注册到 `PREACCESS` 阶段，按 User-Agent 拦截请求 |
| [chapter4](chapter4/) | 自定义变量 | 注册 `$hello_text` / `$hello_uri_upper`，惰性求值 |
| [chapter5](chapter5/) | 响应头过滤器 | 给响应追加 `X-Hello` 头 |
| [chapter6](chapter6/) | 响应体过滤器 | 响应体文本替换（`hello_sub_filter`） |
| [chapter7](chapter7/) | 子请求与内部鉴权 | 类似 `auth_request`：access 阶段发起子请求鉴权 |
| [chapter8](chapter8/) | 调试与进阶 | 编译形态、日志/`ngx_log_debug`/gdb、API 速记、学习路线 |

每个章节都是一个**独立可编译的模块**，目录结构：

```
chapterN/
├── config                         # nginx 构建配置（模块名、源文件）
├── ngx_http_hello_xxx_module.c    # 模块实现（含详细中文注释）
└── README.md                      # 本章知识点讲解
```

## 环境要求

- Linux（本项目在 Ubuntu 上开发、测试）
- 编译工具链：`gcc`、`make`
- Nginx 编译依赖：PCRE2、zlib、OpenSSL 开发包
- Nginx 源码（用于编译模块，版本需与运行时一致）

Ubuntu / Debian：

```bash
sudo apt-get update
sudo apt-get install -y build-essential libpcre2-dev zlib1g-dev libssl-dev \
                        curl wget
```

下载 nginx 源码：

```bash
mkdir -p ~/nginx-src && cd ~/nginx-src
wget https://nginx.org/download/nginx-1.28.3.tar.gz
tar xzf nginx-1.28.3.tar.gz
```

验证：

```bash
gcc --version
~/nginx-src/nginx-1.28.3/configure --version
```

## 快速开始

项目内置 [`justfile`](justfile)，把「下载源码 → 编译 → 运行 → 生成文档 → 打包电子书」
全流程收敛成一组任务，不必手敲长命令。

安装 [just](https://github.com/casey/just)：

```bash
# Linux / macOS
curl --proto '=https' --tlsv1.2 -sSf https://just.systems/install.sh \
  | sudo bash -s -- --to /usr/local/bin
# Windows
winget install --id Casey.Just --exact
```

最常用的几条：

```bash
just              # 列出全部任务（按「环境 / 编译 / 运行 / 文档 / 电子书 / 校验」分组）
just deps         # 安装编译依赖（Ubuntu / Debian，需 sudo）
just fetch-nginx  # 下载并解压 nginx 源码到 ~/nginx-src/nginx-1.28.3
just doctor       # 自检工具链与源码是否就绪
just build        # 编译全部章节的动态模块 → ~/nginx-inst/modules/
just demo         # 启动 + 冒烟测试全部示例端点 + 停止
just serve        # 本地预览文档站点（http://127.0.0.1:8000/）
just epub         # 生成电子书（需要 pandoc）
just ci           # 提交前本地自检（justfile 语法 + 派生产物 + 工具链）
```

路径都可以用环境变量覆盖，例如：

```bash
NGINX_VERSION=1.28.3 PREFIX=$HOME/nginx-inst PORT=18080 just build
just config       # 打印当前生效的路径与端口
```

> 不想装 just 也可以直接用下面的 `./build.sh`，两者等价。

一键编译全部章节（默认安装到 `~/nginx-inst`）：

```bash
./build.sh
```

启动并逐个验证：

```bash
PREFIX=$HOME/nginx-inst
$PREFIX/sbin/nginx -t -p $PREFIX/          # 检查配置
$PREFIX/sbin/nginx    -p $PREFIX/          # 启动

curl http://127.0.0.1:18080/hello          # Hello, World!
curl http://127.0.0.1:18080/conf           # Hello, Nginx Module! x3
curl -A Mozilla http://127.0.0.1:18080/phase
curl http://127.0.0.1:18080/var            # 自定义变量
curl -I http://127.0.0.1:18080/hdr         # X-Hello: world
curl http://127.0.0.1:18080/sub            # hello Nginx, i love Nginx
curl 'http://127.0.0.1:18080/protected?token=secret'

$PREFIX/sbin/nginx -s stop -p $PREFIX/     # 关闭
```

清理编译产物：

```bash
./build.sh clean
```

### 只编译某一章

```bash
cd ~/nginx-src/nginx-1.28.3
./configure --prefix=$HOME/nginx-inst --with-compat \
            --add-dynamic-module=/path/to/nginx-module-cookbook/chapter1
make -j"$(nproc)" && make install
cp objs/ngx_http_hello_world_module.so $HOME/nginx-inst/modules/
```

## 运行说明

模块以 `.so` 形式安装到 `$PREFIX/modules/`，在 `nginx.conf` 顶部加载：

```nginx
load_module modules/ngx_http_hello_world_module.so;

server {
    listen 18080;
    location /hello { hello_world; }
}
```

> `load_module` 里的相对路径是相对于 nginx 的 `prefix` 的，不要写错。

## 文档与电子书

项目内置 [docsify](https://docsify.js.org/) 支持：仓库根目录的 `index.html`
就是文档入口，任意静态服务器都可以直接打开为在线手册。

```bash
# 方式一：只要 Python 就能跑（等价于 just serve）
python3 -m http.server 8000
# 打开 http://localhost:8000

# 方式二：用 docsify CLI（等价于 just serve-docsify）
npx docsify-cli serve .
```

> 装了 just 的话，`just serve` / `just serve-docsify` 就是这两条命令的缩写。

- `_sidebar.md`：侧边栏导航，由 `scripts/gen-docs.sh` 自动生成
  （按章节排序，标题取自各章 README）
- `ebook.md`：**单文件电子书**（全章节 + 目录锚点），同样由脚本生成
- `scripts/build-ebook.sh`：用 [pandoc](https://pandoc.org/) 把
  `ebook.md` 转成 `nginx-module-cookbook.epub`，可直接导入微信读书 /
  Calibre / Kindle；`pdf` 亦可（需 LaTeX）

> 重新生成导航：`bash scripts/gen-docs.sh`（新增章节后执行一次即可），
> 或直接 `just docs`；改过 `.c` 源码后跑一次 `just docs-all`（= 同步代码 + 重新生成）。

### 每章附完整代码

每个 `chapterN/README.md` 末尾都有 `<details>` 折叠块，内含该章模块的
**完整 C 源码（带中文注释）**，可直接在 GitHub / docsify / 电子书中阅读：

```bash
bash scripts/sync-code-readme.sh   # 改过 .c 后重新同步一次，幂等（或 just sync-code）
```

### 部署到 GitHub Pages

仓库已内置 Pages 发布所需的一切：

- `.nojekyll`：关闭 Jekyll，避免 `_sidebar.md` 等下划线文件被忽略
- `.github/workflows/pages.yml`：push 到 `main` 后自动把**仓库根目录**
  （即 docsify 站点）发布到 Pages，并顺带构建 `epub` 电子书制品

开启方式（二选一）：

```text
1. 自动：推送 pages.yml 到 main 后，每次 push 自动部署（推荐）
2. 手动：Settings → Pages → Source: Deploy from a branch → main / (root)
```

发布后访问：

```text
https://<username>.github.io/nginx-module-cookbook/
```

## 参考

- [Nginx 官方开发指南](https://nginx.org/en/docs/dev/development_guide.html)
- [Nginx 源码](https://github.com/nginx/nginx)
- [Nginx 官方文档](https://nginx.org/en/docs/)

## License

本项目基于 [MIT License](LICENSE) 开源。
