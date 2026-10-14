#!/usr/bin/env bash
# ============================================================================
#  build.sh —— 在 Ubuntu 上把书中所有章节的示例模块编译成动态模块
# ----------------------------------------------------------------------------
#  前置条件：
#    1. 已安装编译工具与依赖：
#         sudo apt-get install -y build-essential libpcre2-dev zlib1g-dev libssl-dev
#    2. 已下载并解压 nginx 源码：
#         mkdir -p ~/nginx-src && cd ~/nginx-src
#         curl -O https://nginx.org/download/nginx-1.28.3.tar.gz
#         tar xzf nginx-1.28.3.tar.gz
#
#  用法：
#         ./build.sh              # 编译全部章节
#         ./build.sh clean        # 清理编译产物
#
#  可用环境变量覆盖默认值：
#         NGINX_VERSION=1.28.3 NGINX_SRC=~/nginx-src/nginx-1.28.3 PREFIX=~/nginx-inst ./build.sh
# ============================================================================

set -e

# ---- 可配置项 --------------------------------------------------------------
NGINX_VERSION="${NGINX_VERSION:-1.28.3}"
NGINX_SRC="${NGINX_SRC:-$HOME/nginx-src/nginx-$NGINX_VERSION}"
PREFIX="${PREFIX:-$HOME/nginx-inst}"

# 本脚本所在目录（仓库根目录）
ROOT="$(cd "$(dirname "$0")" && pwd)"

# ---- clean 子命令 ----------------------------------------------------------
if [ "${1:-}" = "clean" ]; then
    echo "==> 清理 $NGINX_SRC 的编译产物"
    [ -d "$NGINX_SRC" ] && (cd "$NGINX_SRC" && make clean >/dev/null 2>&1 || true)
    rm -rf "$PREFIX/modules"/*.so
    echo "完成。"
    exit 0
fi

echo "==> nginx 源码: $NGINX_SRC"
echo "==> 安装路径 : $PREFIX"
echo "==> 仓库根目录: $ROOT"

if [ ! -x "$NGINX_SRC/configure" ]; then
    echo "错误: 找不到 $NGINX_SRC/configure"
    echo "请先下载并解压对应版本的 nginx 源码，或设置 NGINX_SRC 环境变量。"
    exit 1
fi

# ---- 组装 configure 参数 ---------------------------------------------------
# --with-compat 让动态模块与二进制保持 ABI 兼容，第三方动态模块必须加。
ARGS=(--prefix="$PREFIX" --with-compat)

for d in "$ROOT"/chapter*/; do
    d="${d%/}"
    [ -f "$d/config" ] || continue
    echo "==> 添加模块: $(basename "$d")"
    ARGS+=(--add-dynamic-module="$d")
done

# ---- 编译 ------------------------------------------------------------------
cd "$NGINX_SRC"

echo "==> 运行 ./configure"
./configure "${ARGS[@]}"

echo "==> 编译 (make)"
make -j"$(nproc)"

echo "==> 安装 (make install)"
make install

# ---- 收集动态模块 ----------------------------------------------------------
mkdir -p "$PREFIX/modules"
cp -f objs/*.so "$PREFIX/modules/" 2>/dev/null || true

echo
echo "==> 已生成的动态模块："
ls -1 "$PREFIX/modules/"*.so 2>/dev/null || echo "   (没有找到 .so，请检查上面的编译输出)"

# ---- 安装测试用 nginx.conf -------------------------------------------------
if [ -f "$ROOT/nginx.conf" ]; then
    cp -f "$ROOT/nginx.conf" "$PREFIX/conf/nginx.conf"
    echo "==> 已安装测试配置: $PREFIX/conf/nginx.conf"
fi

echo
echo "完成。下一步："
echo "  $PREFIX/sbin/nginx -t -p $PREFIX/     # 检查配置"
echo "  $PREFIX/sbin/nginx -p $PREFIX/        # 启动"
echo "  curl http://127.0.0.1:18080/hello"
