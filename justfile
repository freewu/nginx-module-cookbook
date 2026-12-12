#!/usr/bin/env just --justfile
# =============================================================================
#  Nginx Module Cookbook —— 任务入口（用 just 统一管理本项目）
# -----------------------------------------------------------------------------
#  安装 just：
#    Linux/macOS : curl --proto '=https' --tlsv1.2 -sSf https://just.systems/install.sh | sudo bash -s -- --to /usr/local/bin
#    Windows     : winget install --id Casey.Just --exact
#    更多        : https://github.com/casey/just#installation
#
#  用法：
#    just                 # 列出全部任务（同 just --list）
#    just build           # 编译全部章节的动态模块
#    just help build      # 查看某个任务的说明与参数
#
#  可用环境变量覆盖默认值（也可以在命令行用 just 的变量覆盖，见各任务）：
#    NGINX_VERSION=1.28.3 NGINX_SRC=~/nginx-src/nginx-1.28.3 PREFIX=~/nginx-inst just build
# =============================================================================

set shell := ["bash", "-euo", "pipefail", "-c"]
set positional-arguments

# ---- 可覆盖变量（环境变量优先）---------------------------------------------
home := replace(home_directory(), "\\", "/")

nginx_version := env_var_or_default("NGINX_VERSION", "1.28.3")
nginx_src := env_var_or_default("NGINX_SRC", home / "nginx-src" / ("nginx-" + nginx_version))
prefix := env_var_or_default("PREFIX", home / "nginx-inst")
port := env_var_or_default("PORT", "18080")

# 站点静态服务端口（just serve）
docs_port := "8000"
# 站点默认首页/健康检查路径
echo_prefix := "==> "

# =============================================================================
# 默认任务
# =============================================================================

# 列出全部任务
default:
    @just --list --list-heading $'{{ echo_prefix }}可用任务（just <任务名> 执行）：\n'

# 显示帮助（同 default）
help:
    @just --list --list-heading $'{{ echo_prefix }}可用任务（just <任务名> 执行）：\n'

# 打印当前生效的路径配置
[group('配置')]
config:
    @echo "nginx 版本 : {{ nginx_version }}"
    @echo "nginx 源码 : {{ nginx_src }}"
    @echo "安装前缀   : {{ prefix }}"
    @echo "演示端口   : {{ port }}"

# =============================================================================
# 环境准备
# =============================================================================

# 安装编译依赖（Ubuntu / Debian，需要 sudo）
[group('环境')]
deps:
    sudo apt-get update
    sudo apt-get install -y build-essential libpcre2-dev zlib1g-dev libssl-dev curl wget
    @echo "{{ echo_prefix }}编译依赖已就绪"

# 下载并解压 nginx 源码到 NGINX_SRC（已存在则跳过）
[group('环境')]
fetch-nginx:
    @mkdir -p "{{ parent_directory(nginx_src) }}"
    @if [ -x "{{ nginx_src }}/configure" ]; then \
        echo "{{ echo_prefix }}已存在 {{ nginx_src }}，跳过下载"; \
    else \
        cd "{{ parent_directory(nginx_src) }}" && \
        curl -fLO "https://nginx.org/download/nginx-{{ nginx_version }}.tar.gz" && \
        tar xzf "nginx-{{ nginx_version }}.tar.gz" && \
        echo "{{ echo_prefix }}已解压到 {{ nginx_src }}"; \
    fi
    @rm -f "{{ parent_directory(nginx_src) }}/nginx-{{ nginx_version }}.tar.gz"

# 检查工具链与 nginx 源码是否就绪
[group('环境')]
doctor:
    @fail=0; \
    for c in gcc make; do \
        if command -v "$c" >/dev/null 2>&1; then echo "  ok   $c ($($c --version | head -1))"; \
        else echo "  MISS $c   → 运行 just deps"; fail=1; fi; \
    done; \
    if [ -x "{{ nginx_src }}/configure" ]; then echo "  ok   nginx 源码 {{ nginx_src }}"; \
    else echo "  MISS nginx 源码 {{ nginx_src }}   → 运行 just fetch-nginx"; fail=1; fi; \
    for c in pandoc python3; do \
        if command -v "$c" >/dev/null 2>&1; then echo "  ok   $c"; \
        else echo "  --   可选 $c（电子书 / 本地站点需要）"; fi; \
    done; \
    exit $fail

# =============================================================================
# 编译
# =============================================================================

# 编译全部章节的动态模块（等价于 ./build.sh）
[group('编译')]
build:
    NGINX_VERSION="{{ nginx_version }}" NGINX_SRC="{{ nginx_src }}" PREFIX="{{ prefix }}" ./build.sh
    @echo "{{ echo_prefix }}动态模块位于 {{ prefix }}/modules/"

# 只编译某一章：just build-chapter 3
[group('编译')]
build-chapter n:
    #!/usr/bin/env bash
    set -euo pipefail
    src="{{ nginx_src }}"
    dir="$PWD/chapter{{ n }}"
    [ -d "$dir" ] || { echo "找不到 $dir" >&2; exit 1; }
    [ -x "$src/configure" ] || { echo "找不到 $src/configure，先运行 just fetch-nginx" >&2; exit 1; }
    cd "$src"
    ./configure --prefix="{{ prefix }}" --with-compat --add-dynamic-module="$dir"
    make -j"$(nproc)"
    make install
    mkdir -p "{{ prefix }}/modules"
    cp -f objs/*.so "{{ prefix }}/modules/"
    ls -1 "{{ prefix }}/modules/"*.so

# 清理编译产物（需确认）
[confirm]
[group('编译')]
clean:
    NGINX_VERSION="{{ nginx_version }}" NGINX_SRC="{{ nginx_src }}" PREFIX="{{ prefix }}" ./build.sh clean

# =============================================================================
# 运行 / 验证
# =============================================================================

# 检查 nginx.conf 语法
[group('运行')]
conf:
    "{{ prefix }}/sbin/nginx" -t -p "{{ prefix }}/"

# 启动 nginx
[group('运行')]
start:
    @mkdir -p "{{ prefix }}/logs"
    "{{ prefix }}/sbin/nginx" -p "{{ prefix }}/"
    @echo "{{ echo_prefix }}已启动：http://127.0.0.1:{{ port }}/hello"

# 平滑重载配置（不会重新 dlopen 已加载的 .so，换了模块请用 just restart）
[group('运行')]
reload:
    "{{ prefix }}/sbin/nginx" -s reload -p "{{ prefix }}/"

# 停止 nginx（需确认）
[confirm]
[group('运行')]
stop:
    -"{{ prefix }}/sbin/nginx" -s quit -p "{{ prefix }}/"

# 重启 nginx
[group('运行')]
restart: stop start

# 查看 nginx 是否在运行
[group('运行')]
status:
    @if [ -f "{{ prefix }}/logs/nginx.pid" ] && kill -0 "$(cat "{{ prefix }}/logs/nginx.pid")" 2>/dev/null; then \
        echo "running (pid $(cat "{{ prefix }}/logs/nginx.pid"))"; \
    else \
        echo "not running"; \
    fi

# 跟踪 error.log
[group('运行')]
log:
    tail -f "{{ prefix }}/logs/error.log"

# 冒烟测试：逐个 curl 所有章节的示例端点
[group('运行')]
smoke:
    #!/usr/bin/env bash
    set -uo pipefail
    base="http://127.0.0.1:{{ port }}"
    fail=0
    # 校验响应体包含指定子串：$1=描述 $2=期望子串 $3...=curl 参数
    check() {
        local desc="$1" expect="$2"; shift 2
        local out
        out="$(curl -sS --max-time 5 "$@" 2>&1)" || true
        if [[ "$out" == *"$expect"* ]]; then
            printf '  ok   %-26s %s\n' "$desc" "${out%%$'\n'*}"
        else
            printf '  FAIL %-26s 期望包含「%s」，实际：%s\n' "$desc" "$expect" "${out%%$'\n'*}" >&2
            fail=1
        fi
    }
    # 校验 HTTP 状态码：$1=描述 $2=期望状态码 $3...=curl 参数
    check_code() {
        local desc="$1" want="$2"; shift 2
        local code
        code="$(curl -sS --max-time 5 -o /dev/null -w '%{http_code}' "$@" 2>/dev/null)" || true
        if [[ "$code" == "$want" ]]; then
            printf '  ok   %-26s %s\n' "$desc" "$code"
        else
            printf '  FAIL %-26s 期望状态码 %s，实际 %s\n' "$desc" "$want" "$code" >&2
            fail=1
        fi
    }
    echo "==> 冒烟测试 $base"
    check      "ch1 /hello"           "Hello, World!"                        "$base/hello"
    check      "ch2 /conf"            "Hello, Nginx Module! Hello, Nginx Module!" "$base/conf"
    check      "ch3 /phase 非 curl"    "Hello, World!"                        -A Mozilla "$base/phase"
    check_code "ch3 /phase curl"       403                                  "$base/phase"
    check      "ch4 /var"             "hello_uri_upper=/VAR"                 "$base/var"
    check      "ch5 /hdr"             "X-Hello: world"                       -I "$base/hdr"
    check      "ch6 /sub"             "hello Nginx, i love Nginx"            "$base/sub"
    check      "ch7 /protected 带 token" "Hello, World!"                      "$base/protected?token=secret"
    check_code "ch7 /protected 无 token" 403                                 "$base/protected"
    exit $fail

# 一键：启动 + 冒烟测试 + 停止
[group('运行')]
demo: start
    #!/usr/bin/env bash
    set -uo pipefail
    trap '{{ prefix }}/sbin/nginx -s quit -p "{{ prefix }}/" >/dev/null 2>&1 || true' EXIT
    sleep 0.3
    just smoke

# =============================================================================
# 文档（docsify 站点 + 每章代码同步）
# =============================================================================

# 重新生成 _sidebar.md 与 ebook.md
[group('文档')]
docs:
    bash scripts/gen-docs.sh

# 把各章 .c 源码同步进 chapterN/README.md（幂等）
[group('文档')]
sync-code:
    bash scripts/sync-code-readme.sh

# 同步代码 + 重新生成导航/电子书
[group('文档')]
docs-all: sync-code docs

# 本地起静态站点预览（默认 8000 端口）
[group('文档')]
serve p=docs_port:
    @echo "{{ echo_prefix }}http://127.0.0.1:{{ p }}/"
    python3 -m http.server "{{ p }}"

# 用 docsify-cli 预览（需要 node/npx）
[group('文档')]
serve-docsify p="3000":
    @echo "{{ echo_prefix }}http://127.0.0.1:{{ p }}/"
    npx --yes docsify-cli serve . -p "{{ p }}"

# =============================================================================
# 电子书
# =============================================================================

# 生成电子书：just ebook（默认 epub，可选 pdf）
[group('电子书')]
ebook fmt="epub":
    bash scripts/build-ebook.sh "{{ fmt }}"

# 生成 epub（带封面）
[group('电子书')]
epub: (ebook "epub")

# 生成 pdf（需要 xelatex）
[group('电子书')]
pdf: (ebook "pdf")

# =============================================================================
# 质量校验 / CI
# =============================================================================

# 校验派生产物（README 代码块 / _sidebar.md / ebook.md）与源码是否一致
[group('校验')]
check-docs: docs-all
    @if ! git diff --quiet -- chapter*/README.md _sidebar.md ebook.md; then \
        echo "派生产物已过期，请提交以下改动：" >&2; \
        git diff --stat -- chapter*/README.md _sidebar.md ebook.md >&2; \
        exit 1; \
    fi
    @echo "{{ echo_prefix }}文档与源码一致"

# 校验 justfile 语法与格式
[group('校验')]
check-just:
    @just --fmt --check --unstable

# 格式化成 canonical 风格
[group('校验')]
fmt:
    @just --fmt --unstable

# 一口气跑完本地可做的检查（不编译、不依赖 nginx）
[group('校验')]
ci: check-just check-docs doctor
    @echo "{{ echo_prefix }}CI 检查通过"
