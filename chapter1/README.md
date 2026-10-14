# Chapter 1 - Hello World

## 目标

搭建 Nginx 模块开发环境，写出**第一个可以编译、可以运行的 HTTP 模块**：
在 `nginx.conf` 里写一条 `hello_world;` 指令，访问对应的 location 时返回
`Hello, World!`。

这一章会走通一个 Nginx 模块的完整骨架：`ngx_command_t` → `ngx_http_module_t`
→ `ngx_module_t` → content handler。

## 前置知识

- 会写基本的 C 语言；
- 对 HTTP 有基本概念（请求方法、状态码、响应头/响应体）；
- 一台 Ubuntu / Debian 机器（本项目在 Ubuntu 上验证）。

## 环境准备（Ubuntu / Debian）

```bash
# 编译工具链 + nginx 编译所需的三个库
sudo apt-get update
sudo apt-get install -y build-essential libpcre2-dev zlib1g-dev libssl-dev \
                        curl wget
```

下载 nginx 源码（模块必须用**与运行版本相同**的源码来编译，见文末“常见坑”）：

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

## 目录结构

```
chapter1/
├── config                            # 模块构建配置，被 nginx 的 ./configure 读取
├── ngx_http_hello_world_module.c     # 模块实现（含详细中文注释）
└── README.md
```

`config` 文件告诉 nginx 的构建系统：这个模块叫什么、源码是哪些文件、属于哪种类型。

```nginx
ngx_module_type=HTTP
ngx_module_name=ngx_http_hello_world_module
ngx_module_srcs="$ngx_addon_dir/ngx_http_hello_world_module.c"

. auto/module
```

> `$ngx_addon_dir` 是 nginx 构建系统注入的变量，表示“当前模块目录”。
> `config` 文件本质是一段被 `./configure` source 的 shell 脚本，
> 最后必须 `. auto/module` 把模块登记进去。

## 关键知识点

| 概念 | 说明 |
| --- | --- |
| `#include <ngx_config.h>` | configure 生成的编译期配置（宏、类型宽度） |
| `#include <ngx_core.h>` | nginx 核心类型与函数（`ngx_str_t`、内存池、日志） |
| `#include <ngx_http.h>` | HTTP 模块相关头文件 |
| `ngx_command_t` | 描述一条配置指令：名字、出现位置、参数个数、处理函数 |
| `ngx_http_module_t` | HTTP 模块的钩子集合（配置创建/合并、pre/post configuration） |
| `ngx_module_t` | 模块本体，全局唯一变量，名字必须与 `ngx_module_name` 一致 |
| `NGX_HTTP_LOC_CONF` | 指令只允许出现在 location / if / limit_except 中 |
| `NGX_CONF_NOARGS` | 指令不接受参数 |
| content handler | 真正生成 HTTP 响应的处理函数 |

## 代码讲解

### 1. 指令表 `ngx_command_t`

```c
static ngx_command_t ngx_http_hello_world_commands[] = {

    { ngx_string("hello_world"),
      NGX_HTTP_LOC_CONF | NGX_CONF_NOARGS,
      ngx_http_hello_world,          /* 处理函数 */
      NGX_HTTP_LOC_CONF_OFFSET,
      0,
      NULL },

      ngx_null_command               /* 数组必须以它结尾 */
};
```

六个字段依次是：**指令名、类型标记、处理函数、配置层级、字段偏移、后置数据**。
`ngx_string("hello_world")` 会在编译期算出长度，等价于 `{ 10, "hello_world" }`。

### 2. 模块上下文 `ngx_http_module_t`

```c
static ngx_http_module_t ngx_http_hello_world_module_ctx = {
    NULL,   /* preconfiguration  */
    NULL,   /* postconfiguration */
    NULL, NULL,   /* main conf   create / init  */
    NULL, NULL,   /* server conf create / merge */
    NULL, NULL    /* location conf create / merge */
};
```

本章所有钩子都为空——因为我们在“解析配置指令”时就顺手替换了 handler，
不需要额外的初始化。

### 3. 模块本体 `ngx_module_t`

```c
ngx_module_t ngx_http_hello_world_module = {
    NGX_MODULE_V1,
    &ngx_http_hello_world_module_ctx,
    ngx_http_hello_world_commands,
    NGX_HTTP_MODULE,
    NULL, NULL, NULL, NULL, NULL, NULL, NULL,
    NGX_MODULE_V1_PADDING
};
```

变量名 `ngx_http_hello_world_module` 必须与 `config` 里的 `ngx_module_name`
**逐字符相同**，否则 nginx 加载动态模块时会报“module is not binary compatible”
或找不到符号。

### 4. 把 location 的 handler 换掉

```c
static char *
ngx_http_hello_world(ngx_conf_t *cf, ngx_command_t *cmd, void *conf)
{
    ngx_http_core_loc_conf_t  *clcf;

    clcf = ngx_http_conf_get_module_loc_conf(cf, ngx_http_core_module);
    clcf->handler = ngx_http_hello_world_handler;

    return NGX_CONF_OK;
}
```

`ngx_http_core_loc_conf_t.handler` 是 content 阶段的处理函数指针。
一旦设置，nginx 处理该 location 时就会直接调用它，不再走静态文件逻辑。

### 5. content handler

一个 content handler 的标准流程：

```c
static ngx_int_t
ngx_http_hello_world_handler(ngx_http_request_t *r)
{
    /* 1) 只允许 GET / HEAD */
    if (!(r->method & (NGX_HTTP_GET|NGX_HTTP_HEAD))) {
        return NGX_HTTP_NOT_ALLOWED;
    }

    /* 2) 丢弃请求体（keepalive 复用需要） */
    rc = ngx_http_discard_request_body(r);
    if (rc != NGX_OK) { return rc; }

    /* 3) 填响应头 */
    r->headers_out.status = NGX_HTTP_OK;
    r->headers_out.content_length_n = body.len;
    ngx_str_set(&r->headers_out.content_type, "text/plain");

    /* 4) 发响应头 */
    rc = ngx_http_send_header(r);
    if (rc == NGX_ERROR || rc > NGX_OK || r->header_only) {
        return rc;
    }

    /* 5) 构造 ngx_buf_t / ngx_chain_t 发响应体 */
    b = ngx_calloc_buf(r->pool);
    b->pos = body.data;
    b->last = body.data + body.len;
    b->memory = 1;
    b->last_buf = (r == r->main) ? 1 : 0;   /* 主请求才置 last_buf */
    b->last_in_chain = 1;

    out.buf = b;
    out.next = NULL;
    return ngx_http_output_filter(r, &out);
}
```

要点：

- `r->header_only`：HEAD 请求只发头。
- `last_buf` 只有**主请求**才能置位；子请求置位会提前结束整个响应。
- 响应体最后交给 `ngx_http_output_filter()`，让它经过 gzip、write 等过滤器写入 socket。

## 编译与运行

用项目根目录的一键脚本（推荐）：

```bash
./build.sh
```

也可以只编译一章：

```bash
cd ~/nginx-src/nginx-1.28.3
./configure --prefix=$HOME/nginx-inst --with-compat \
            --add-dynamic-module=/path/to/nginx-module-cookbook/chapter1
make -j"$(nproc)"
make install
cp objs/ngx_http_hello_world_module.so $HOME/nginx-inst/modules/
```

在 `nginx.conf` 中加载并配置：

```nginx
load_module modules/ngx_http_hello_world_module.so;

server {
    listen 18080;

    location /hello {
        hello_world;
    }
}
```

启动并验证：

```bash
$HOME/nginx-inst/sbin/nginx -t -p $HOME/nginx-inst/
$HOME/nginx-inst/sbin/nginx    -p $HOME/nginx-inst/

curl -i http://127.0.0.1:18080/hello
```

预期输出：

```text
HTTP/1.1 200 OK
Content-Type: text/plain
Content-Length: 13

Hello, World!
```

关闭：

```bash
$HOME/nginx-inst/sbin/nginx -s stop -p $HOME/nginx-inst/
```

## 常见坑

| 现象 | 原因与解决 |
| --- | --- |
| `module ... is not binary compatible` | 编译模块用的源码版本/配置与运行中的 nginx 不一致。必须用**同一份源码、同样的 `./configure` 参数**编译 nginx 与模块，并加 `--with-compat` |
| `unknown directive "hello_world"` | `load_module` 没写、路径不对，或模块没加载成功 |
| `nginx: [emerg] dlopen() ... failed` | `.so` 路径错误；`load_module` 的相对路径是相对 **prefix** 的 |
| 改了 `.c` 但行为没变 | 忘记 `make` + `cp .so` + `nginx -s reload`；注意 `reload` 不会重新 dlopen 已经加载的 `.so`，需重启 |
| `bind() to 0.0.0.0:8080 failed` | 端口被占用，换一个（本项目统一用 `18080`） |
<!-- 本章代码 begin:chapter1 -->
<!-- 本章代码 begin:chapter1 -->
<!-- 本章代码 begin:chapter1 -->

## 完整代码（ngx_http_hello_world_module.c）

> 本章模块的完整 C 源码，已带中文注释。由 [`scripts/sync-code-readme.sh`](../scripts/sync-code-readme.sh) 自动同步；以源码文件 [`ngx_http_hello_world_module.c`](ngx_http_hello_world_module.c) 为准。

<details>
<summary>展开 / 收起 ngx_http_hello_world_module.c（共 277 行）</summary>

```c
/*
 * ============================================================================
 *  ngx_http_hello_world_module.c
 * ----------------------------------------------------------------------------
 *  Nginx Module Cookbook —— 第 1 步：最小可用的 HTTP 模块（Hello World）
 *
 *  本示例演示一个 Nginx content handler 模块所需的最小完整结构：
 *
 *    1. 包含 nginx 的公共头文件；
 *    2. 定义配置指令（ngx_command_t）—— 这里定义了 `hello_world` 指令；
 *    3. 定义模块上下文（ngx_http_module_t）；
 *    4. 定义模块本体（ngx_module_t，全局唯一变量）；
 *    5. 实现内容处理函数（content handler），返回一段固定文本。
 *
 *  编译方式见同目录 README.md。
 *
 *  参考：https://nginx.org/en/docs/dev/development_guide.html
 * ============================================================================
 */

/*
 * 所有 nginx 模块都必须包含这两个头文件。
 *
 *   ngx_config.h —— 由 configure 生成的编译期配置（宏定义、类型长度等）；
 *   ngx_core.h   —— nginx 核心类型与函数（ngx_str_t、ngx_pool_t、日志等）。
 *
 * 如果是 HTTP 模块，还需要包含 ngx_http.h，它会间接包含 ngx_http_core_module.h
 * 等 HTTP 相关头文件。
 */
#include <ngx_config.h>
#include <ngx_core.h>
#include <ngx_http.h>


/* ----------------------------------------------------------------------------
 * 前置声明（forward declaration）
 *
 * nginx 的 C 代码规范要求：函数声明与定义分离，且声明放在文件顶部。
 * -------------------------------------------------------------------------- */

/* 配置指令 `hello_world` 的处理函数 */
static char *ngx_http_hello_world(ngx_conf_t *cf, ngx_command_t *cmd,
    void *conf);

/* 真正生成 HTTP 响应的内容处理函数 */
static ngx_int_t ngx_http_hello_world_handler(ngx_http_request_t *r);


/* ----------------------------------------------------------------------------
 * 1. 配置指令表
 *
 * ngx_command_t 描述“一条配置指令长什么样、出现在哪里、由谁来处理”。
 * 数组必须以 ngx_null_command 结尾。
 *
 * 字段含义（按顺序）：
 *   name   —— 指令名，出现在 nginx.conf 中，例如这里的 hello_world;
 *   type   —— 位标记，声明指令可出现的上下文以及参数个数；
 *   set    —— 处理该指令的回调函数；
 *   conf   —— 该指令写入哪一层配置结构（配合 offset 使用）；
 *   offset —— 配置结构内字段的偏移量（用 offsetof 计算）；
 *   post   —— 后置处理器或附加数据，这里用不到，填 NULL。
 * -------------------------------------------------------------------------- */
static ngx_command_t ngx_http_hello_world_commands[] = {

    { ngx_string("hello_world"),
      /*
       * NGX_HTTP_LOC_CONF —— 只允许出现在 location / if / limit_except 块中；
       * NGX_CONF_NOARGS    —— 该指令不接受任何参数。
       */
      NGX_HTTP_LOC_CONF|NGX_CONF_NOARGS,
      ngx_http_hello_world,
      NGX_HTTP_LOC_CONF_OFFSET,
      0,
      NULL },

      ngx_null_command
};


/* ----------------------------------------------------------------------------
 * 2. 模块上下文（ngx_http_module_t）
 *
 * 这是 HTTP 模块专属的“钩子集合”。nginx 在解析配置、初始化时会在不同阶段
 * 调用其中的函数。本示例只需要在解析到 hello_world 指令时替换 location 的
 * 内容处理函数，因此所有钩子都留空（NULL）。
 *
 * 各字段依次为：
 *   preconfiguration           —— 解析完 location 之前的回调（常用来注册变量）；
 *   postconfiguration          —— 全部配置解析完成后的回调（常用来注册 filter/phase）；
 *   create/init main conf      —— http {} 级配置的创建与初始化；
 *   create/merge server conf   —— server {} 级配置的创建与合并；
 *   create/merge location conf —— location {} 级配置的创建与合并。
 * -------------------------------------------------------------------------- */
static ngx_http_module_t ngx_http_hello_world_module_ctx = {
    NULL,                                  /* preconfiguration */
    NULL,                                  /* postconfiguration */

    NULL,                                  /* create main configuration */
    NULL,                                  /* init main configuration */

    NULL,                                  /* create server configuration */
    NULL,                                  /* merge server configuration */

    NULL,                                  /* create location configuration */
    NULL                                   /* merge location configuration */
};


/* ----------------------------------------------------------------------------
 * 3. 模块定义（ngx_module_t）
 *
 * 这是整个模块的“身份证”，必须是一个全局变量，且变量名要与 config 文件里
 * 的 ngx_module_name 完全一致。nginx 会通过这个名字找到模块。
 *
 * NGX_MODULE_V1          —— 填充结构体开头的私有字段（版本、签名等）；
 * NGX_MODULE_V1_PADDING  —— 填充结尾的保留字段。
 *
 * 中间的回调按 nginx 生命周期依次为：
 *   init master / init module / init process / init thread /
 *   exit thread / exit process / exit master
 * 本示例都不需要，填 NULL。
 * -------------------------------------------------------------------------- */
ngx_module_t ngx_http_hello_world_module = {
    NGX_MODULE_V1,
    &ngx_http_hello_world_module_ctx,      /* module context，指向 HTTP 上下文 */
    ngx_http_hello_world_commands,         /* module directives，指令表 */
    NGX_HTTP_MODULE,                       /* module type，模块类型 */

    NULL,                                  /* init master */
    NULL,                                  /* init module */
    NULL,                                  /* init process */
    NULL,                                  /* init thread */
    NULL,                                  /* exit thread */
    NULL,                                  /* exit process */
    NULL,                                  /* exit master */

    NGX_MODULE_V1_PADDING
};


/* 要返回给客户端的固定响应体。ngx_string() 会在编译期算出长度。 */
static ngx_str_t ngx_http_hello_world_body = ngx_string("Hello, World!");


/* ----------------------------------------------------------------------------
 * 4. 配置指令处理函数
 *
 * 当 nginx 在配置文件中遇到 `hello_world;` 时，就会调用本函数。
 *
 * 参数：
 *   cf   —— 配置解析上下文（包含当前 pool、log、正在解析的配置等）；
 *   cmd  —— 正在处理的 ngx_command_t；
 *   conf —— 由 cmd->conf / cmd->offset 决定的目标配置结构指针。
 *
 * 返回值：成功返回 NGX_CONF_OK，失败返回一段错误字符串（nginx 会打印它）。
 * -------------------------------------------------------------------------- */
static char *
ngx_http_hello_world(ngx_conf_t *cf, ngx_command_t *cmd, void *conf)
{
    ngx_http_core_loc_conf_t  *clcf;

    /*
     * 取出当前 location 的“核心配置” ngx_http_core_loc_conf_t。
     * 该结构里的 handler 字段就是该 location 的内容处理函数指针。
     * 只要设置了它，nginx 在处理该 location 的请求时就会直接调用我们的
     * 处理函数，而不会再走默认的静态文件等逻辑。
     */
    clcf = ngx_http_conf_get_module_loc_conf(cf, ngx_http_core_module);

    /* 注册内容处理函数 */
    clcf->handler = ngx_http_hello_world_handler;

    return NGX_CONF_OK;
}


/* ----------------------------------------------------------------------------
 * 5. 内容处理函数（content handler）
 *
 * 这是真正“生产” HTTP 响应的地方。一个典型 handler 的流程是：
 *
 *   1) 校验请求方法；
 *   2) 丢弃请求体（如果不需要读取）；
 *   3) 填写 r->headers_out（状态码、Content-Length、Content-Type 等）；
 *   4) 调用 ngx_http_send_header() 发送响应头；
 *   5) 构造 ngx_buf_t/ngx_chain_t，调用 ngx_http_output_filter() 发送响应体。
 *
 * 返回值遵循 nginx 约定：NGX_OK / NGX_ERROR / 或者一个 HTTP 状态码。
 * -------------------------------------------------------------------------- */
static ngx_int_t
ngx_http_hello_world_handler(ngx_http_request_t *r)
{
    ngx_int_t     rc;
    ngx_buf_t    *b;
    ngx_chain_t   out;

    /*
     * 只允许 GET 与 HEAD 方法。
     * NGX_HTTP_GET、NGX_HTTP_HEAD 是位掩码，因此用按位与判断。
     */
    if (!(r->method & (NGX_HTTP_GET|NGX_HTTP_HEAD))) {
        return NGX_HTTP_NOT_ALLOWED;
    }

    /*
     * 我们不关心请求体，主动丢弃它。
     * 这一步很重要：如果客户端还在发送请求体而服务端不读取，
     * 连接状态会变脏，nginx 需要用它来正确复用 keepalive 连接。
     */
    rc = ngx_http_discard_request_body(r);
    if (rc != NGX_OK) {
        return rc;
    }

    /* ---------- 填写响应头 ---------- */

    /* 状态码：200 OK */
    r->headers_out.status = NGX_HTTP_OK;

    /*
     * Content-Length。这里明确告诉客户端响应体长度；
     * 如果设置为 -1，nginx 会自动改用 chunked 传输编码。
     */
    r->headers_out.content_length_n = ngx_http_hello_world_body.len;

    /* Content-Type: text/plain */
    ngx_str_set(&r->headers_out.content_type, "text/plain");

    /* 发送响应头 */
    rc = ngx_http_send_header(r);

    /*
     * 判断是否需要继续发送响应体：
     *   rc == NGX_ERROR —— 出错；
     *   rc >  NGX_OK    —— 返回的是 HTTP 状态码（如 304），无需 body；
     *   r->header_only  —— HEAD 请求，只需要头。
     */
    if (rc == NGX_ERROR || rc > NGX_OK || r->header_only) {
        return rc;
    }

    /* ---------- 构造并发送响应体 ---------- */

    /* 从请求内存池申请一个 ngx_buf_t，并清零 */
    b = ngx_calloc_buf(r->pool);
    if (b == NULL) {
        return NGX_ERROR;
    }

    /*
     * memory = 1 表示这块 buf 指向的是内存（而不是文件）。
     * pos/last 是内存中数据的起止指针，长度 = last - pos。
     */
    b->pos = ngx_http_hello_world_body.data;
    b->last = b->pos + ngx_http_hello_world_body.len;
    b->memory = 1;

    /*
     * last_buf：表示整个请求输出的最后一块。
     *   只有“主请求”才置位；如果是子请求（r != r->main），不能置位，
     *   否则会提前结束整个响应。
     * last_in_chain：表示这块 buf 是当前这条 chain 的最后一块。
     */
    b->last_buf = (r == r->main) ? 1 : 0;
    b->last_in_chain = 1;

    /* 用 out 把这块 buf 串成一条 chain（只有一块，next 为 NULL） */
    out.buf = b;
    out.next = NULL;

    /*
     * 把响应体交给 body filter 链输出。
     * nginx 会依次经过 gzip、write 等过滤器，最终写入客户端 socket。
     */
    return ngx_http_output_filter(r, &out);
}
```

</details>

<!-- 本章代码 end:chapter1 -->
