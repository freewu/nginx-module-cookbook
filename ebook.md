![Nginx 模块开发手册](images/book_cover.png){ width=65% }

# Nginx 模块开发手册（电子书版）

> 由 `scripts/gen-docs.sh` 自动生成，可用 pandoc 转 epub/pdf：
> `bash scripts/build-ebook.sh`

## 目录

* [Chapter 1 - Hello World](#chapter-1)
* [Chapter 2 - 配置指令与分级配置](#chapter-2)
* [Chapter 3 - 阶段处理器（Phase Handler）](#chapter-3)
* [Chapter 4 - 自定义变量（Variables）](#chapter-4)
* [Chapter 5 - 响应头过滤器（Header Filter）](#chapter-5)
* [Chapter 6 - 响应体过滤器（Body Filter）](#chapter-6)
* [Chapter 7 - 子请求与内部鉴权（Subrequest）](#chapter-7)
* [Chapter 8 - 调试、常见问题与进阶路线](#chapter-8)

<a id="chapter-1"></a>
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

<a id="chapter-2"></a>
# Chapter 2 - 配置指令与分级配置

## 目标

让模块“可配置”：定义 `hello_text`、`hello_times` 两条指令，理解 nginx
配置的**三级结构（http / server / location）**和
**create → merge** 两个阶段，并在运行时用
`ngx_http_get_module_loc_conf()` 读取配置。

## 本节要点

- 自定义 location 级配置结构体；
- 用内置的 slot 处理函数 `ngx_conf_set_str_slot` / `ngx_conf_set_num_slot`
  完成解析，几乎不用写代码；
- 实现 `create_loc_conf` / `merge_loc_conf` 钩子；
- 用 `ngx_conf_merge_*` 宏处理“未配置”与默认值。

## 关键知识点

| 概念 | 说明 |
| --- | --- |
| 三级配置 | http → server → location，逐层继承、逐层覆盖 |
| `create_*_conf` | 申请配置结构并置“未设置”标记（`NGX_CONF_UNSET*`） |
| `merge_*_conf` | 把父级配置合并进子级，并给出最终默认值 |
| `NGX_CONF_UNSET` | 数值型“未设置”哨兵值 |
| `ngx_conf_set_str_slot` | 内置处理函数：把参数存成 `ngx_str_t` |
| `ngx_conf_set_num_slot` | 内置处理函数：把参数解析成 `ngx_int_t` |
| `ngx_conf_merge_str_value` | 字符串合并宏 |
| `ngx_conf_merge_value` | 数值合并宏 |
| `ngx_http_get_module_loc_conf` | 运行时按模块取当前请求的 loc conf |
| `cf->pool` | 配置内存池，配置解析完成/reload 时整体回收，无需手动 free |

## 代码讲解

### 1. 配置结构体

```c
typedef struct {
    ngx_str_t    text;    /* hello_text 的值 */
    ngx_int_t    times;   /* hello_times 的值 */
} ngx_http_hello_conf_loc_conf_t;
```

### 2. 指令表：用内置 slot 函数

```c
{ ngx_string("hello_text"),
  NGX_HTTP_LOC_CONF|NGX_CONF_TAKE1,
  ngx_conf_set_str_slot,                     /* 内置 */
  NGX_HTTP_LOC_CONF_OFFSET,
  offsetof(ngx_http_hello_conf_loc_conf_t, text),
  NULL },

{ ngx_string("hello_times"),
  NGX_HTTP_LOC_CONF|NGX_CONF_TAKE1,
  ngx_conf_set_num_slot,                     /* 内置 */
  NGX_HTTP_LOC_CONF_OFFSET,
  offsetof(ngx_http_hello_conf_loc_conf_t, times),
  NULL },
```

`conf` 字段说明“写到哪一级配置”，`offset` 说明“写到结构体的哪个字段”。
`offsetof()` 由 `<stddef.h>` 提供（`ngx_core.h` 已间接包含）。

### 3. 创建配置：一切置为“未设置”

```c
static void *
ngx_http_hello_conf_create_loc_conf(ngx_conf_t *cf)
{
    ngx_http_hello_conf_loc_conf_t  *conf;

    conf = ngx_pcalloc(cf->pool, sizeof(ngx_http_hello_conf_loc_conf_t));
    if (conf == NULL) {
        return NULL;
    }

    conf->times = NGX_CONF_UNSET;   /* 数值必须显式标记 */
    return conf;
}
```

`ngx_pcalloc` 已经清零，所以 `text.len == 0`，天然表示“未设置”。
数值型一定要显式赋 `NGX_CONF_UNSET`，否则默认值 0 无法和“未配置”区分。

### 4. 合并配置：实现继承与默认值

```c
ngx_conf_merge_str_value(conf->text, prev->text, "Hello, Nginx!");
ngx_conf_merge_value(conf->times, prev->times, 1);
```

这两个宏的语义都是：

```text
child 已设置 ? 用 child
             : (parent 已设置 ? 用 parent : 用默认值)
```

注意第三个参数是**默认值**，不是“父级”。宏的返回值可以用于错误判断，
这里直接用。

### 5. 运行时读取配置

```c
conf = ngx_http_get_module_loc_conf(r, ngx_http_hello_conf_module);
len  = conf->text.len * (size_t) conf->times;
```

对应的还有：

```c
ngx_http_get_module_srv_conf(r, module);    /* server 级 */
ngx_http_get_module_main_conf(r, module);   /* http 级   */
```

> **重要**：`r->loc_conf` 在 rewrite 阶段的 `rewrite ... last` 或
> `error_page` 内部跳转后可能改变。如果你需要“无论怎么跳转都保持原样”的值，
> 应在第一次访问时把它缓存到请求上下文里。

## 配置示例

```nginx
load_module modules/ngx_http_hello_conf_module.so;

server {
    listen 18080;

    location /conf {
        hello_conf;                          # 启用本模块的 handler
        hello_text  "Hello, Nginx Module! ";
        hello_times 3;
    }
}
```

## 编译与验证

```bash
./build.sh

$HOME/nginx-inst/sbin/nginx -t -p $HOME/nginx-inst/
$HOME/nginx-inst/sbin/nginx    -p $HOME/nginx-inst/

curl http://127.0.0.1:18080/conf
```

预期输出：

```text
Hello, Nginx Module! Hello, Nginx Module! Hello, Nginx Module!
```

故意写一个非法值，验证 merge 阶段的校验逻辑：

```nginx
hello_times 0;
```

```text
nginx: [emerg] hello_times must be greater than 0 in /.../nginx.conf:NN
```

## 常见坑

| 现象 | 原因与解决 |
| --- | --- |
| 默认值不生效 | `create_loc_conf` 忘了把数值字段设为 `NGX_CONF_UNSET` |
| `offsetof` 报未定义 | 忘了 `#include <ngx_core.h>`（它已包含 `<stddef.h>`） |
| 指令报了 “directive is not allowed here” | 用了 `NGX_HTTP_LOC_CONF` 却写在 `http {}` 里；按需加 `NGX_HTTP_MAIN_CONF`/`NGX_HTTP_SRV_CONF` |
| merge 里访问 `prev` 崩溃 | 父级配置的 create 钩子没写，或者偏移写错 |
<!-- 本章代码 begin:chapter2 -->

## 完整代码（ngx_http_hello_conf_module.c）

> 本章模块的完整 C 源码，已带中文注释。由 [`scripts/sync-code-readme.sh`](../scripts/sync-code-readme.sh) 自动同步；以源码文件 [`ngx_http_hello_conf_module.c`](ngx_http_hello_conf_module.c) 为准。

<details>
<summary>展开 / 收起 ngx_http_hello_conf_module.c（共 293 行）</summary>

```c
/*
 * ============================================================================
 *  ngx_http_hello_conf_module.c
 * ----------------------------------------------------------------------------
 *  Nginx Module Cookbook —— 第 2 步：带配置指令的模块
 *
 *  在第 1 步的基础上，本示例演示 HTTP 模块最重要的机制之一：分级配置。
 *
 *    - 定义两类配置指令：hello_text、hello_times；
 *    - 实现 location 级配置结构的创建（create）与合并（merge）；
 *    - 在内容处理函数中使用 ngx_http_get_module_loc_conf() 读取配置；
 *    - 利用 nginx 提供的内置 slot 处理函数完成字符串/数字解析。
 *
 *  配置示例：
 *
 *      location /hello {
 *          hello_text  "你好，Nginx 模块！";
 *          hello_times 3;
 *      }
 *
 *  说明：nginx 的配置是“继承 + 合并”的：http -> server -> location。
 *  create_*_conf 负责申请结构并置默认值（NGX_CONF_UNSET*），
 *  merge_*_conf 负责把父级配置合并到子级，并在都未配置时给出最终默认值。
 * ============================================================================
 */

#include <ngx_config.h>
#include <ngx_core.h>
#include <ngx_http.h>


/* ----------------------------------------------------------------------------
 * 本模块的 location 级配置结构。
 *
 * 字段初始值约定：
 *   ngx_str_t 用 NGX_CONF_UNSET 之外的“空标记”：通常用 { 0, NULL }，
 *             但更规范的做法是用 ngx_string("") 或配合 merge 宏判断 len==0。
 *   数值类型用 NGX_CONF_UNSET / NGX_CONF_UNSET_UINT / NGX_CONF_UNSET_SIZE 等。
 * -------------------------------------------------------------------------- */
typedef struct {
    ngx_str_t    text;    /* hello_text 指令的值：要输出的文本 */
    ngx_int_t    times;   /* hello_times 指令的值：重复次数 */
} ngx_http_hello_conf_loc_conf_t;


/* 前置声明 */
static void *ngx_http_hello_conf_create_loc_conf(ngx_conf_t *cf);
static char *ngx_http_hello_conf_merge_loc_conf(ngx_conf_t *cf,
    void *parent, void *child);
static char *ngx_http_hello_conf(ngx_conf_t *cf, ngx_command_t *cmd,
    void *conf);
static ngx_int_t ngx_http_hello_conf_handler(ngx_http_request_t *r);


/* ----------------------------------------------------------------------------
 * 配置指令表。
 *
 * 这两条指令都通过内置的 slot 处理函数完成解析：
 *   ngx_conf_set_str_slot  —— 把参数原样保存为 ngx_str_t；
 *   ngx_conf_set_num_slot  —— 把参数解析为 ngx_int_t。
 *
 * 它们都通过 cmd->offset 找到 loc conf 中对应的字段。
 * -------------------------------------------------------------------------- */
static ngx_command_t ngx_http_hello_conf_commands[] = {

    { ngx_string("hello_text"),
      NGX_HTTP_LOC_CONF|NGX_CONF_TAKE1,
      ngx_conf_set_str_slot,               /* 内置处理函数：保存字符串 */
      NGX_HTTP_LOC_CONF_OFFSET,
      offsetof(ngx_http_hello_conf_loc_conf_t, text),
      NULL },

    { ngx_string("hello_times"),
      NGX_HTTP_LOC_CONF|NGX_CONF_TAKE1,
      ngx_conf_set_num_slot,               /* 内置处理函数：解析数字 */
      NGX_HTTP_LOC_CONF_OFFSET,
      offsetof(ngx_http_hello_conf_loc_conf_t, times),
      NULL },

    /* 触发指令：出现它就把该 location 的内容处理函数换成我们的实现 */
    { ngx_string("hello_conf"),
      NGX_HTTP_LOC_CONF|NGX_CONF_NOARGS,
      ngx_http_hello_conf,
      NGX_HTTP_LOC_CONF_OFFSET,
      0,
      NULL },

      ngx_null_command
};


/* ----------------------------------------------------------------------------
 * 模块上下文。
 *
 * 与第 1 步不同，这里实现了 location 配置的 create / merge 钩子。
 * 另外两个（main/server）本示例用不到，保持 NULL。
 * -------------------------------------------------------------------------- */
static ngx_http_module_t ngx_http_hello_conf_module_ctx = {
    NULL,                                  /* preconfiguration */
    NULL,                                  /* postconfiguration */

    NULL,                                  /* create main configuration */
    NULL,                                  /* init main configuration */

    NULL,                                  /* create server configuration */
    NULL,                                  /* merge server configuration */

    ngx_http_hello_conf_create_loc_conf,   /* create location configuration */
    ngx_http_hello_conf_merge_loc_conf     /* merge location configuration */
};


/* 模块本体 */
ngx_module_t ngx_http_hello_conf_module = {
    NGX_MODULE_V1,
    &ngx_http_hello_conf_module_ctx,       /* module context */
    ngx_http_hello_conf_commands,          /* module directives */
    NGX_HTTP_MODULE,                       /* module type */
    NULL,                                  /* init master */
    NULL,                                  /* init module */
    NULL,                                  /* init process */
    NULL,                                  /* init thread */
    NULL,                                  /* exit thread */
    NULL,                                  /* exit process */
    NULL,                                  /* exit master */
    NGX_MODULE_V1_PADDING
};


/* ----------------------------------------------------------------------------
 * 创建 location 配置。
 *
 * nginx 在解析到新的 http/server/location 层级时会调用本函数。
 * 注意：必须把所有字段标记为“未设置”，这样 merge 阶段才知道该用默认值。
 * -------------------------------------------------------------------------- */
static void *
ngx_http_hello_conf_create_loc_conf(ngx_conf_t *cf)
{
    ngx_http_hello_conf_loc_conf_t  *conf;

    /*
     * ngx_pcalloc 从 cf->pool（配置内存池）申请内存并清零。
     * 配置相关的内存都挂在 cf->pool 上，配置解析完成或 reload 时会被整体回收，
     * 因此这里不需要（也不应该）手动 free。
     */
    conf = ngx_pcalloc(cf->pool, sizeof(ngx_http_hello_conf_loc_conf_t));
    if (conf == NULL) {
        return NULL;   /* 返回 NULL 表示内存申请失败，nginx 会报错退出 */
    }

    /*
     * ngx_str_t 的“未设置”约定为 { 0, NULL }。
     * pcalloc 已经清零，text.len 已经是 0，这里无需额外赋值。
     */

    /* 数字类型必须显式标记为 NGX_CONF_UNSET，merge 时才能识别 */
    conf->times = NGX_CONF_UNSET;

    return conf;
}


/* ----------------------------------------------------------------------------
 * 合并 location 配置。
 *
 * parent 是上层（例如 server 或 http）的配置，child 是当前层的配置。
 * 合并规则：如果 child 显式配置了就用自己的，否则继承 parent 的，
 * 如果两者都没有就使用第三个参数给出的默认值。
 * -------------------------------------------------------------------------- */
static char *
ngx_http_hello_conf_merge_loc_conf(ngx_conf_t *cf, void *parent, void *child)
{
    ngx_http_hello_conf_loc_conf_t  *prev = parent;
    ngx_http_hello_conf_loc_conf_t  *conf = child;

    /*
     * ngx_conf_merge_str_value：字符串合并。
     * 若 conf->text 为空则继承 prev->text，否则用最后的默认值 "Hello, Nginx!"。
     */
    ngx_conf_merge_str_value(conf->text, prev->text, "Hello, Nginx!");

    /*
     * ngx_conf_merge_value：数值合并。
     * 若 conf->times 为 NGX_CONF_UNSET 则继承 prev->times，否则默认为 1。
     * 注意第三个参数是默认值，返回的是 int（用于错误判断），这里忽略。
     */
    ngx_conf_merge_value(conf->times, prev->times, 1);

    /* 防御性检查：重复次数必须为正数 */
    if (conf->times <= 0) {
        ngx_conf_log_error(NGX_LOG_EMERG, cf, 0,
                           "hello_times must be greater than 0");
        return NGX_CONF_ERROR;
    }

    return NGX_CONF_OK;
}


/* 配置指令 hello_conf 的处理函数：替换 location 的内容处理函数 */
static char *
ngx_http_hello_conf(ngx_conf_t *cf, ngx_command_t *cmd, void *conf)
{
    ngx_http_core_loc_conf_t  *clcf;

    clcf = ngx_http_conf_get_module_loc_conf(cf, ngx_http_core_module);
    clcf->handler = ngx_http_hello_conf_handler;

    return NGX_CONF_OK;
}


/* ----------------------------------------------------------------------------
 * 内容处理函数。
 *
 * 这里演示如何在运行时读取本模块的 location 配置：
 *   ngx_http_get_module_loc_conf(r, ngx_http_hello_conf_module)
 *
 * 运行时读取配置还有另外两个宏（分别对应 srv/main 级）：
 *   ngx_http_get_module_srv_conf / ngx_http_get_module_main_conf
 * -------------------------------------------------------------------------- */
static ngx_int_t
ngx_http_hello_conf_handler(ngx_http_request_t *r)
{
    ngx_int_t                        rc;
    ngx_uint_t                       i;
    ngx_buf_t                       *b;
    ngx_chain_t                      out;
    u_char                          *p;
    size_t                           len;
    ngx_http_hello_conf_loc_conf_t  *conf;

    if (!(r->method & (NGX_HTTP_GET|NGX_HTTP_HEAD))) {
        return NGX_HTTP_NOT_ALLOWED;
    }

    rc = ngx_http_discard_request_body(r);
    if (rc != NGX_OK) {
        return rc;
    }

    /* 读取本模块的 location 配置 */
    conf = ngx_http_get_module_loc_conf(r, ngx_http_hello_conf_module);

    /*
     * 计算输出总长度 = 文本长度 * 次数。
     * 注意这里的文本来自配置文件，是已初始化的 ngx_str_t。
     */
    len = conf->text.len * (size_t) conf->times;

    /* 从请求内存池申请输出缓冲区（请求结束时随 pool 一起释放） */
    p = ngx_pnalloc(r->pool, len);
    if (p == NULL) {
        return NGX_ERROR;
    }

    /* 把文本重复 times 次写入缓冲区 */
    {
        u_char  *dst = p;

        for (i = 0; i < (ngx_uint_t) conf->times; i++) {
            dst = ngx_cpymem(dst, conf->text.data, conf->text.len);
        }
    }

    /* 填写响应头 */
    r->headers_out.status = NGX_HTTP_OK;
    r->headers_out.content_length_n = len;
    ngx_str_set(&r->headers_out.content_type, "text/plain; charset=utf-8");

    rc = ngx_http_send_header(r);
    if (rc == NGX_ERROR || rc > NGX_OK || r->header_only) {
        return rc;
    }

    /* 用刚申请的缓冲区构造响应体 */
    b = ngx_calloc_buf(r->pool);
    if (b == NULL) {
        return NGX_ERROR;
    }

    b->pos = p;
    b->last = p + len;
    b->memory = 1;
    b->last_buf = (r == r->main) ? 1 : 0;
    b->last_in_chain = 1;

    out.buf = b;
    out.next = NULL;

    return ngx_http_output_filter(r, &out);
}
```

</details>

<!-- 本章代码 end:chapter2 -->

<a id="chapter-3"></a>
# Chapter 3 - 阶段处理器（Phase Handler）

## 目标

理解 nginx 的**请求处理阶段（phase）**模型，并把处理函数注册到
`PREACCESS` 阶段，实现“按 User-Agent 拦截请求”（命中就返回 `403`）。

## 请求会经过哪些阶段

nginx 处理一个请求时，会依次经过下面这些阶段。第三方模块可以把处理函数
“挂”到某个阶段上（标 ❌ 的阶段不允许注册）：

| 阶段 | 说明 |
| --- | --- |
| `NGX_HTTP_POST_READ_PHASE` | 读完请求头之后 |
| `NGX_HTTP_SERVER_REWRITE_PHASE` | server 级 rewrite |
| `NGX_HTTP_FIND_CONFIG_PHASE` | 根据 URI 选择 location ❌ |
| `NGX_HTTP_REWRITE_PHASE` | location 级 rewrite |
| `NGX_HTTP_POST_REWRITE_PHASE` | rewrite 之后的重定向处理 ❌ |
| `NGX_HTTP_PREACCESS_PHASE` | 访问控制之前的通用阶段 ← **本章用这个** |
| `NGX_HTTP_ACCESS_PHASE` | 访问控制（`allow`/`deny`、`auth_basic`） |
| `NGX_HTTP_POST_ACCESS_PHASE` | `satisfy` 处理 ❌ |
| `NGX_HTTP_PRECONTENT_PHASE` | 生成内容之前（`try_files`、`mirror`） |
| `NGX_HTTP_CONTENT_PHASE` | 生成内容 |
| `NGX_HTTP_LOG_PHASE` | 写访问日志 |

> 阶段处理函数与 content handler 的**关键区别**：阶段处理函数在**每个请求**
> 上都会被调用（是否命中由函数自己判断），而 content handler 只处理命中
> 该 location 的请求。因此阶段处理函数要尽量轻量。

## 关键知识点

| 概念 | 说明 |
| --- | --- |
| `postconfiguration` | 配置全部解析完后调用，适合注册 phase / filter / variable |
| `ngx_http_core_main_conf_t` | HTTP 核心模块的 main 级配置，`phases[]` 数组就在这里 |
| `cmcf->phases[PHASE].handlers` | 某个阶段的处理函数数组 |
| `ngx_array_push` | 往动态数组追加一个元素 |
| `NGX_DECLINED` | 交给本阶段的下一个处理器 |
| `NGX_OK` | 本阶段通过，进入下一阶段 |
| `NGX_AGAIN` | 挂起，等异步事件完成后再继续 |
| 返回 HTTP 状态码 | 直接作为最终响应（终止后续阶段） |
| `ngx_strlcasestrn` | 不区分大小写的子串查找 |

## 代码讲解

### 1. 注册到 PREACCESS 阶段

```c
static ngx_int_t
ngx_http_hello_phase_init(ngx_conf_t *cf)
{
    ngx_http_handler_pt        *h;
    ngx_http_core_main_conf_t  *cmcf;

    cmcf = ngx_http_conf_get_module_main_conf(cf, ngx_http_core_module);

    h = ngx_array_push(&cmcf->phases[NGX_HTTP_PREACCESS_PHASE].handlers);
    if (h == NULL) {
        return NGX_ERROR;
    }
    *h = ngx_http_hello_phase_handler;

    return NGX_OK;
}
```

`ngx_http_hello_phase_init` 就是模块上下文的 **postconfiguration** 钩子。

### 2. 阶段处理函数的返回值约定

```c
if (conf->block_ua.len == 0) {
    return NGX_DECLINED;            /* 本模块不处理，继续下一个 */
}
if (ngx_strlcasestrn(...) != NULL) {
    return NGX_HTTP_FORBIDDEN;      /* 直接 403，终止整个请求 */
}
return NGX_DECLINED;
```

只要有**任何一个**阶段处理器返回了“非 `NGX_OK`/`NGX_DECLINED`/`NGX_AGAIN`/`NGX_DONE`”
的值（通常是 HTTP 状态码），nginx 就会把它当作请求的最终结果，
后面所有阶段都不再执行。

### 3. `ngx_strlcasestrn` 的用法

```c
ngx_strlcasestrn(ua->value.data,                 /* haystack 起点 */
                 ua->value.data + ua->value.len, /* haystack 终点（开区间） */
                 needle.data,
                 needle.len - 1)                 /* 注意：是 len-1 */
```

nginx 里 `ngx_strlcasestrn` 的最后一个参数是 `n`，函数内部比较的是
`n + 1` 个字节，因此要传 `needle.len - 1`。这点很容易踩错。

## 配置示例

```nginx
load_module modules/ngx_http_hello_phase_module.so;

server {
    listen 18080;

    location /phase {
        hello_phase_ua "curl";   # 拦截 User-Agent 含 curl 的请求
        hello_world;             # 通过之后由第 1 章的模块生成内容
    }
}
```

> ⚠️ **不要在该 location 里用 `return 200 "..."` 来演示拦截**。
> `return` 由 `ngx_http_rewrite_module` 在 **REWRITE 阶段**处理：
> 当状态码 `< 400` 或带响应文本时，它会立刻调用 `ngx_http_send_response()`
> 把响应发出去——这发生在 `PREACCESS` **之前**，于是你的阶段处理器根本
> 没机会执行。这是新手最容易困惑的一点。用 `hello_world;` 这类 content
> handler 才能把请求拖到 PREACCESS 之后再执行内容阶段。

## 编译与验证

```bash
./build.sh
$HOME/nginx-inst/sbin/nginx -p $HOME/nginx-inst/

# curl 自带 User-Agent: curl/x.y.z，命中关键字 → 403
curl -s -o /dev/null -w '%{http_code}\n' http://127.0.0.1:18080/phase
# 403

# 换一个 UA → 放行，交给 hello_world 输出
curl -s -A 'Mozilla/5.0' http://127.0.0.1:18080/phase
# Hello, World!
```

错误日志里可以看到拦截记录：

```bash
grep hello_phase $HOME/nginx-inst/logs/error.log
```

## 常见坑

| 现象 | 原因与解决 |
| --- | --- |
| 阶段处理器完全不执行 | location 用了 `return`/`rewrite ... break`，在更早的阶段就结束了请求 |
| `ngx_strlcasestrn` 匹配不到 | 最后一个参数漏了 `- 1` |
| 返回 `NGX_OK` 却没继续 | `NGX_OK` 只表示“本阶段通过”；想“跳过本模块”应返回 `NGX_DECLINED` |
| 想访问请求体 | PREACCESS 阶段请求体通常还没读，需要 `ngx_http_read_client_request_body` |
<!-- 本章代码 begin:chapter3 -->

## 完整代码（ngx_http_hello_phase_module.c）

> 本章模块的完整 C 源码，已带中文注释。由 [`scripts/sync-code-readme.sh`](../scripts/sync-code-readme.sh) 自动同步；以源码文件 [`ngx_http_hello_phase_module.c`](ngx_http_hello_phase_module.c) 为准。

<details>
<summary>展开 / 收起 ngx_http_hello_phase_module.c（共 220 行）</summary>

```c
/*
 * ============================================================================
 *  ngx_http_hello_phase_module.c
 * ----------------------------------------------------------------------------
 *  Nginx Module Cookbook —— 第 3 步：阶段处理器（phase handler）
 *
 *  HTTP 请求在 nginx 内部会依次经过一系列“阶段”（phase）。第三方模块可以把
 *  自己的处理函数注册到某个阶段，从而在请求处理流程的特定时机被调用。
 *
 *  阶段顺序（摘自开发指南）：
 *      NGX_HTTP_POST_READ_PHASE        读取完请求头之后
 *      NGX_HTTP_SERVER_REWRITE_PHASE   server 级 rewrite
 *      NGX_HTTP_FIND_CONFIG_PHASE      根据 URI 选择 location（不可注册）
 *      NGX_HTTP_REWRITE_PHASE          location 级 rewrite
 *      NGX_HTTP_POST_REWRITE_PHASE     rewrite 后重定向（不可注册）
 *      NGX_HTTP_PREACCESS_PHASE        访问控制之前的通用阶段
 *      NGX_HTTP_ACCESS_PHASE           访问控制（allow/deny、auth_basic）
 *      NGX_HTTP_POST_ACCESS_PHASE      satisfy 处理（不可注册）
 *      NGX_HTTP_PRECONTENT_PHASE       生成内容之前（try_files、mirror）
 *      NGX_HTTP_CONTENT_PHASE          生成内容
 *      NGX_HTTP_LOG_PHASE              访问日志
 *
 *  本示例在 PREACCESS 阶段注册处理器：如果 User-Agent 包含配置指定的关键字，
 *  就直接返回 403 Forbidden，从而在任何内容处理之前拦截请求。
 *
 *  配置示例：
 *
 *      location /hello {
 *          hello_block_ua "curl";          # 拦截 User-Agent 含 "curl" 的请求
 *          hello_world;                    # 复用第 1 步的内容处理指令？
 *      }
 *
 *  注意：本模块是独立编译的，指令名不能与其它模块冲突。这里改用
 *  hello_phase_ua 作为指令名。
 * ============================================================================
 */

#include <ngx_config.h>
#include <ngx_core.h>
#include <ngx_http.h>


/* location 级配置：要拦截的 User-Agent 关键字 */
typedef struct {
    ngx_str_t    block_ua;    /* 为空表示不拦截 */
} ngx_http_hello_phase_loc_conf_t;


/* 前置声明 */
static void *ngx_http_hello_phase_create_loc_conf(ngx_conf_t *cf);
static char *ngx_http_hello_phase_merge_loc_conf(ngx_conf_t *cf,
    void *parent, void *child);
static ngx_int_t ngx_http_hello_phase_init(ngx_conf_t *cf);
static ngx_int_t ngx_http_hello_phase_handler(ngx_http_request_t *r);


/* 指令表：只定义一条指令 hello_phase_ua */
static ngx_command_t ngx_http_hello_phase_commands[] = {

    { ngx_string("hello_phase_ua"),
      NGX_HTTP_LOC_CONF|NGX_CONF_TAKE1,
      ngx_conf_set_str_slot,
      NGX_HTTP_LOC_CONF_OFFSET,
      offsetof(ngx_http_hello_phase_loc_conf_t, block_ua),
      NULL },

      ngx_null_command
};


/* 模块上下文：postconfiguration 是本示例的重点 */
static ngx_http_module_t ngx_http_hello_phase_module_ctx = {
    NULL,                                  /* preconfiguration */
    ngx_http_hello_phase_init,             /* postconfiguration：注册阶段处理器 */

    NULL,                                  /* create main configuration */
    NULL,                                  /* init main configuration */

    NULL,                                  /* create server configuration */
    NULL,                                  /* merge server configuration */

    ngx_http_hello_phase_create_loc_conf,  /* create location configuration */
    ngx_http_hello_phase_merge_loc_conf    /* merge location configuration */
};


ngx_module_t ngx_http_hello_phase_module = {
    NGX_MODULE_V1,
    &ngx_http_hello_phase_module_ctx,      /* module context */
    ngx_http_hello_phase_commands,         /* module directives */
    NGX_HTTP_MODULE,                       /* module type */
    NULL,                                  /* init master */
    NULL,                                  /* init module */
    NULL,                                  /* init process */
    NULL,                                  /* init thread */
    NULL,                                  /* exit thread */
    NULL,                                  /* exit process */
    NULL,                                  /* exit master */
    NGX_MODULE_V1_PADDING
};


static void *
ngx_http_hello_phase_create_loc_conf(ngx_conf_t *cf)
{
    ngx_http_hello_phase_loc_conf_t  *conf;

    conf = ngx_pcalloc(cf->pool, sizeof(ngx_http_hello_phase_loc_conf_t));
    if (conf == NULL) {
        return NULL;
    }

    /* ngx_str_t 默认已由 pcalloc 清零；merge 时用 len==0 判断是否配置 */
    return conf;
}


static char *
ngx_http_hello_phase_merge_loc_conf(ngx_conf_t *cf, void *parent, void *child)
{
    ngx_http_hello_phase_loc_conf_t  *prev = parent;
    ngx_http_hello_phase_loc_conf_t  *conf = child;

    /* 默认值为空字符串：表示不拦截任何请求 */
    ngx_conf_merge_str_value(conf->block_ua, prev->block_ua, "");

    return NGX_CONF_OK;
}


/* ----------------------------------------------------------------------------
 * postconfiguration：把所有配置解析完成之后调用。
 *
 * 这里把本模块的阶段处理函数追加到 HTTP 核心模块的
 * PREACCESS 阶段处理器数组中。
 *
 * 步骤：
 *   1) 取出 HTTP 核心模块的 main 配置 ngx_http_core_main_conf_t；
 *   2) 用 ngx_array_push 在对应阶段的 handlers 数组末尾追加一个元素；
 *   3) 把函数指针写入该元素。
 * -------------------------------------------------------------------------- */
static ngx_int_t
ngx_http_hello_phase_init(ngx_conf_t *cf)
{
    ngx_http_handler_pt        *h;
    ngx_http_core_main_conf_t  *cmcf;

    cmcf = ngx_http_conf_get_module_main_conf(cf, ngx_http_core_module);

    /* 取得 PREACCESS 阶段的处理器数组，并压入一个新元素 */
    h = ngx_array_push(&cmcf->phases[NGX_HTTP_PREACCESS_PHASE].handlers);
    if (h == NULL) {
        return NGX_ERROR;
    }

    /* 写入我们的处理函数指针 */
    *h = ngx_http_hello_phase_handler;

    return NGX_OK;
}


/* ----------------------------------------------------------------------------
 * PREACCESS 阶段处理函数。
 *
 * 返回值约定：
 *   NGX_OK        —— 本阶段通过，进入下一个阶段；
 *   NGX_DECLINED  —— 交给本阶段的下一个处理器；若已是最后一个则进入下一阶段；
 *   NGX_AGAIN /
 *   NGX_DONE      —— 挂起，等异步事件完成后再继续；
 *   其它值（如 HTTP 状态码）—— 直接作为请求的最终结果返回给客户端。
 *
 * 注意：阶段处理函数在“每个请求”上都会被调用，因此实现要尽量轻量。
 * -------------------------------------------------------------------------- */
static ngx_int_t
ngx_http_hello_phase_handler(ngx_http_request_t *r)
{
    ngx_http_hello_phase_loc_conf_t  *conf;
    ngx_table_elt_t                  *ua;
    ngx_str_t                         needle;

    /* 读取本 location 的配置 */
    conf = ngx_http_get_module_loc_conf(r, ngx_http_hello_phase_module);

    /* 没有配置关键字，直接放行 */
    if (conf->block_ua.len == 0) {
        return NGX_DECLINED;
    }

    /* 取 User-Agent 请求头；不存在则放行 */
    ua = r->headers_in.user_agent;
    if (ua == NULL) {
        return NGX_DECLINED;
    }

    needle = conf->block_ua;

    /*
     * ngx_strlcasestrn：在 haystack 中不区分大小写地查找 needle。
     * 找到返回指向匹配位置的指针，否则返回 NULL。
     * 返回非 NULL 即表示命中，返回 403。
     */
    if (ngx_strlcasestrn(ua->value.data,
                         ua->value.data + ua->value.len,
                         needle.data, needle.len - 1)
        != NULL)
    {
        /* 打印一条警告日志，便于观察 */
        ngx_log_error(NGX_LOG_WARN, r->connection->log, 0,
                      "hello_phase: request blocked, uri=\"%V\" ua=\"%V\"",
                      &r->uri, &ua->value);

        /* 返回 HTTP 状态码即终止请求处理，直接响应 403 */
        return NGX_HTTP_FORBIDDEN;
    }

    /* 未命中，交给后续处理器 */
    return NGX_DECLINED;
}
```

</details>

<!-- 本章代码 end:chapter3 -->

<a id="chapter-4"></a>
# Chapter 4 - 自定义变量（Variables）

## 目标

向 nginx 注册两个自定义变量，并在配置文件里像内置变量一样使用：

| 变量 | 值 |
| --- | --- |
| `$hello_text` | 固定字符串 `Hello, Nginx!` |
| `$hello_uri_upper` | 当前请求 URI 的大写形式 |

## 变量：惰性求值

nginx 的变量是**按需计算**的：`$hello_uri_upper` 只有在被引用时
（`return`、`add_header`、`log_format`、`if`、`map`、`proxy_set_header` …）
才会调用求值函数。这让变量非常灵活，也意味着求值函数不能假设“一定会被调用”。

变量值会被缓存到 `r->variables[]` 数组里。若变量的值依赖会变化的上下文，
需要在注册时加 `NGX_HTTP_VAR_NOCACHEABLE` 标志。

## 关键知识点

| 概念 | 说明 |
| --- | --- |
| `preconfiguration` | 解析 location **之前**的钩子，用来注册变量（必须在这个时机） |
| `ngx_http_add_variable()` | 注册一个变量，返回 `ngx_http_variable_t *` |
| `var->get_handler` | 求值函数 |
| `ngx_http_variable_value_t` | 变量值的载体：`len` + `data` |
| `v->valid` | 值是否有效 |
| `v->no_cacheable` | 是否禁止缓存 |
| `v->not_found` | 变量是否存在 |
| `NGX_HTTP_VAR_CHANGEABLE` | 允许被后续的 `set` 指令覆盖 |
| `ngx_http_get_variable_index()` | 取另一个变量的下标（用于跨变量读取） |

## 代码讲解

### 1. 在 preconfiguration 注册变量

```c
static ngx_int_t
ngx_http_hello_variable_add_variables(ngx_conf_t *cf)
{
    ngx_http_variable_t  *var;

    var = ngx_http_add_variable(cf, &ngx_http_hello_text_var_name,
                                NGX_HTTP_VAR_CHANGEABLE);
    if (var == NULL) {
        return NGX_ERROR;
    }
    var->get_handler = ngx_http_hello_var_text;

    /* ... 同理注册 hello_uri_upper ... */

    return NGX_OK;
}
```

对应的模块上下文位置：

```c
static ngx_http_module_t ngx_http_hello_variable_module_ctx = {
    ngx_http_hello_variable_add_variables,  /* preconfiguration */
    NULL,                                   /* postconfiguration  */
    ...
};
```

### 2. 返回静态字符串（可缓存）

```c
static ngx_int_t
ngx_http_hello_var_text(ngx_http_request_t *r,
    ngx_http_variable_value_t *v, uintptr_t data)
{
    v->len  = sizeof("Hello, Nginx!") - 1;
    v->data = (u_char *) "Hello, Nginx!";

    v->valid = 1;
    v->no_cacheable = 0;   /* 允许缓存 */
    v->not_found = 0;

    return NGX_OK;
}
```

`v->data` 指向字面量（静态存储），不需要从内存池分配，也不会被释放。

### 3. 依赖请求的值：从 `r->pool` 分配

```c
p = ngx_pnalloc(r->pool, r->uri.len);
if (p == NULL) {
    return NGX_ERROR;
}

for (i = 0; i < r->uri.len; i++) {
    p[i] = r->uri.data[i];
    if (p[i] >= 'a' && p[i] <= 'z') {
        p[i] -= 0x20;               /* 转大写 */
    }
}

v->len  = r->uri.len;
v->data = p;
```

> **注意**：nginx **没有** `ngx_strupper()` 这类按长度转大写的接口
> （只有 `ngx_strlow()` 做小写）。而且 `ngx_str_t` **不保证以 `\0` 结尾**，
> 不能直接用 `strlen`/`strcpy`。所以这里显式逐字节遍历。

### 4. 读取别的变量

如果需要在一个变量的求值函数里读取另一个变量：

```c
static ngx_int_t  my_index;

/* preconfiguration 阶段 */
my_index = ngx_http_get_variable_index(cf, &name);

/* 求值阶段 */
vv = ngx_http_get_indexed_variable(r, my_index);
if (vv == NULL || vv->not_found) {
    /* 处理“未找到” */
}
```

## 配置示例

```nginx
load_module modules/ngx_http_hello_variable_module.so;

server {
    listen 18080;

    log_format hello '$remote_addr "$request" '
                     'hello_text=$hello_text '
                     'hello_uri_upper=$hello_uri_upper';
    access_log logs/access.log hello;

    location /var {
        return 200 "hello_text=$hello_text\nhello_uri_upper=$hello_uri_upper\n";
    }
}
```

## 编译与验证

```bash
./build.sh
$HOME/nginx-inst/sbin/nginx -p $HOME/nginx-inst/

curl http://127.0.0.1:18080/var
```

预期输出：

```text
hello_text=Hello, Nginx!
hello_uri_upper=/VAR
```

访问日志里也能看到这两个变量被求值：

```bash
tail -1 $HOME/nginx-inst/logs/access.log
```

## 常见坑

| 现象 | 原因与解决 |
| --- | --- |
| 变量名冲突，启动报错 | 变量名必须全局唯一；换一个前缀（本项目统一用 `hello_`） |
| 变量值乱码 / 越界 | `ngx_str_t` 不是 C 字符串，用 `len` 控制长度，别用 `strlen` |
| 变量在 `if`/log 里为空 | 求值函数返回了 `NGX_ERROR`，或忘了设置 `v->valid = 1` |
| 值该变却没变 | 值依赖上下文时忘了 `no_cacheable = 1`，或注册时漏了 `NGX_HTTP_VAR_NOCACHEABLE` |
| 注册时机太晚 | 变量必须在 **preconfiguration** 注册；postconfiguration 里注册会失败 |
<!-- 本章代码 begin:chapter4 -->

## 完整代码（ngx_http_hello_variable_module.c）

> 本章模块的完整 C 源码，已带中文注释。由 [`scripts/sync-code-readme.sh`](../scripts/sync-code-readme.sh) 自动同步；以源码文件 [`ngx_http_hello_variable_module.c`](ngx_http_hello_variable_module.c) 为准。

<details>
<summary>展开 / 收起 ngx_http_hello_variable_module.c（共 187 行）</summary>

```c
/*
 * ============================================================================
 *  ngx_http_hello_variable_module.c
 * ----------------------------------------------------------------------------
 *  Nginx Module Cookbook —— 第 4 步：自定义变量（variables）
 *
 *  变量是 nginx 配置里非常灵活的“惰性求值”机制。变量只在真正被引用时才计算，
 *  例如被 log_format、add_header、return、if、map 等使用。
 *
 *  本示例注册两个变量：
 *
 *      $hello_text      —— 固定字符串 "Hello, Nginx!"
 *      $hello_uri_upper —— 当前请求 URI 的大写形式
 *
 *  配置示例：
 *
 *      location /hello {
 *          return 200 "text=$hello_text uri=$hello_uri_upper\n";
 *      }
 *
 *      log_format hello '$remote_addr "$request" $hello_text $hello_uri_upper';
 *
 *  关键 API：
 *      ngx_http_add_variable()          —— 注册一个变量（通常在 preconfiguration）
 *      ngx_http_get_variable_index()    —— 拿到变量下标，用于读取别的变量
 *      ngx_http_get_indexed_variable()  —— 按下标读取变量值
 * ============================================================================
 */

#include <ngx_config.h>
#include <ngx_core.h>
#include <ngx_http.h>


/* 前置声明 */
static ngx_int_t ngx_http_hello_variable_add_variables(ngx_conf_t *cf);
static ngx_int_t ngx_http_hello_var_text(ngx_http_request_t *r,
    ngx_http_variable_value_t *v, uintptr_t data);
static ngx_int_t ngx_http_hello_var_uri_upper(ngx_http_request_t *r,
    ngx_http_variable_value_t *v, uintptr_t data);


/*
 * 变量名。必须用 ngx_string() 初始化，且 data 是全局静态存储，
 * 生命周期贯穿整个进程。
 */
static ngx_str_t ngx_http_hello_text_var_name = ngx_string("hello_text");
static ngx_str_t ngx_http_hello_upper_var_name = ngx_string("hello_uri_upper");


/* 本模块没有配置指令，指令表用 ngx_null_command 空表即可 */
static ngx_command_t ngx_http_hello_variable_commands[] = {
      ngx_null_command
};


/* 模块上下文：在 preconfiguration 阶段注册变量 */
static ngx_http_module_t ngx_http_hello_variable_module_ctx = {
    ngx_http_hello_variable_add_variables, /* preconfiguration */
    NULL,                                  /* postconfiguration */

    NULL,                                  /* create main configuration */
    NULL,                                  /* init main configuration */

    NULL,                                  /* create server configuration */
    NULL,                                  /* merge server configuration */

    NULL,                                  /* create location configuration */
    NULL                                   /* merge location configuration */
};


ngx_module_t ngx_http_hello_variable_module = {
    NGX_MODULE_V1,
    &ngx_http_hello_variable_module_ctx,   /* module context */
    ngx_http_hello_variable_commands,      /* module directives */
    NGX_HTTP_MODULE,                       /* module type */
    NULL,                                  /* init master */
    NULL,                                  /* init module */
    NULL,                                  /* init process */
    NULL,                                  /* init thread */
    NULL,                                  /* exit thread */
    NULL,                                  /* exit process */
    NULL,                                  /* exit master */
    NGX_MODULE_V1_PADDING
};


/* ----------------------------------------------------------------------------
 * preconfiguration：注册变量。
 *
 * ngx_http_add_variable() 返回的 var 需要设置 get_handler（求值函数）。
 * 这里给两个变量分别绑定求值函数。
 *
 * 第三个参数 flags 常用值：
 *   NGX_HTTP_VAR_CHANGEABLE —— 允许被后续的 set 指令覆盖；
 *   NGX_HTTP_VAR_NOCACHEABLE—— 禁止缓存（每次引用都重新求值）。
 * -------------------------------------------------------------------------- */
static ngx_int_t
ngx_http_hello_variable_add_variables(ngx_conf_t *cf)
{
    ngx_http_variable_t  *var;

    /* ---- $hello_text ---- */
    var = ngx_http_add_variable(cf, &ngx_http_hello_text_var_name,
                                NGX_HTTP_VAR_CHANGEABLE);
    if (var == NULL) {
        return NGX_ERROR;
    }
    var->get_handler = ngx_http_hello_var_text;

    /* ---- $hello_uri_upper ---- */
    var = ngx_http_add_variable(cf, &ngx_http_hello_upper_var_name,
                                NGX_HTTP_VAR_CHANGEABLE);
    if (var == NULL) {
        return NGX_ERROR;
    }
    var->get_handler = ngx_http_hello_var_uri_upper;

    return NGX_OK;
}


/* ----------------------------------------------------------------------------
 * $hello_text 求值函数：始终返回固定字符串。
 *
 * 参数：
 *   r    —— 当前请求；
 *   v    —— 输出参数，把结果填进去；
 *   data —— 注册变量时通过 var->data 传入的附加整数（这里未使用）。
 * -------------------------------------------------------------------------- */
static ngx_int_t
ngx_http_hello_var_text(ngx_http_request_t *r,
    ngx_http_variable_value_t *v, uintptr_t data)
{
    /* 让 v 指向一个静态字符串：不需要从内存池分配 */
    v->len = sizeof("Hello, Nginx!") - 1;
    v->data = (u_char *) "Hello, Nginx!";

    v->valid = 1;         /* 值有效 */
    v->no_cacheable = 0;  /* 允许缓存（多次引用只算一次） */
    v->not_found = 0;     /* 变量存在 */

    return NGX_OK;
}


/* ----------------------------------------------------------------------------
 * $hello_uri_upper 求值函数：返回当前 URI 的大写形式。
 *
 * 由于结果依赖请求内容，必须从 r->pool 分配内存并拷贝后转大写。
 * -------------------------------------------------------------------------- */
static ngx_int_t
ngx_http_hello_var_uri_upper(ngx_http_request_t *r,
    ngx_http_variable_value_t *v, uintptr_t data)
{
    u_char      *p;
    ngx_uint_t   i;

    /* 从请求内存池申请与 URI 等长的缓冲区 */
    p = ngx_pnalloc(r->pool, r->uri.len);
    if (p == NULL) {
        return NGX_ERROR;
    }

    /*
     * 拷贝并逐字节转大写。
     * 注意 nginx 没有 ngx_strupper(length) 这样的接口（ngx_strlow 只做小写），
     * 所以这里显式遍历。URI 不保证以 '\0' 结尾，不能依赖字符串长度函数。
     */
    for (i = 0; i < r->uri.len; i++) {
        p[i] = r->uri.data[i];
        if (p[i] >= 'a' && p[i] <= 'z') {
            p[i] -= 0x20;   /* 'a'(0x61) -> 'A'(0x41) */
        }
    }

    v->len = r->uri.len;
    v->data = p;

    v->valid = 1;
    v->no_cacheable = 0;
    v->not_found = 0;

    return NGX_OK;
}
```

</details>

<!-- 本章代码 end:chapter4 -->

<a id="chapter-5"></a>
# Chapter 5 - 响应头过滤器（Header Filter）

## 目标

实现一个响应头过滤器，给所有状态码为 `200` 的响应追加一个自定义头：

```text
X-Hello: <配置的值>
```

## 过滤器链模型

nginx 的过滤器是一条**单向链表**，处理完之后调用“下一个”过滤器。
全局链头由两个变量维护：

```c
ngx_http_output_header_filter_pt  ngx_http_top_header_filter;
ngx_http_output_body_filter_pt    ngx_http_top_body_filter;
```

- `ngx_http_send_header()` 从 `ngx_http_top_header_filter` 开始跑；
- `ngx_http_output_filter()` 从 `ngx_http_top_body_filter` 开始跑。

模块在 **postconfiguration** 阶段把自己“插到链头”：

```c
ngx_http_next_header_filter = ngx_http_top_header_filter;  /* 保存旧的链头 */
ngx_http_top_header_filter  = ngx_http_hello_header_filter; /* 自己当新链头 */
```

于是**注册越晚的过滤器越先执行**。官方模块的顺序可以在 `config` 文件里用
`ngx_module_order` 精细控制。

## 关键知识点

| 概念 | 说明 |
| --- | --- |
| `ngx_http_output_header_filter_pt` | 头过滤器函数指针类型 |
| `ngx_http_top_header_filter` | 头过滤器链的链头 |
| `ngx_http_next_header_filter` | 本模块保存的“下一个”过滤器（文件级 static） |
| `r->headers_out.headers` | 响应头列表（`ngx_list_t`，元素 `ngx_table_elt_t`） |
| `ngx_list_push()` | 往响应头列表追加一项 |
| `h->hash = 1` | 标记该头有效（`0` 表示已删除，不会输出） |
| `ngx_str_set` | 给 `ngx_str_t` 赋静态字符串（编译期算长度） |

## 代码讲解

### 1. 注册过滤器

```c
static ngx_http_output_header_filter_pt  ngx_http_next_header_filter;

static ngx_int_t
ngx_http_hello_header_filter_init(ngx_conf_t *cf)
{
    ngx_http_next_header_filter = ngx_http_top_header_filter;
    ngx_http_top_header_filter  = ngx_http_hello_header_filter;
    return NGX_OK;
}
```

`ngx_http_next_header_filter` 必须是**文件级静态变量**，因为过滤器链是
**每个 worker 进程**一份的全局状态。

### 2. 头过滤器实现

```c
static ngx_int_t
ngx_http_hello_header_filter(ngx_http_request_t *r)
{
    ngx_table_elt_t  *h;

    conf = ngx_http_get_module_loc_conf(r, ngx_http_hello_header_filter_module);

    /* 不满足条件就透传 */
    if (conf->value.len == 0 || r->headers_out.status != NGX_HTTP_OK) {
        return ngx_http_next_header_filter(r);
    }

    h = ngx_list_push(&r->headers_out.headers);
    if (h == NULL) {
        return NGX_ERROR;
    }

    h->hash    = 1;                       /* 有效 */
    ngx_str_set(&h->key, "X-Hello");
    h->value   = conf->value;

    return ngx_http_next_header_filter(r);   /* 千万别忘了这一句 */
}
```

**无论是否修改响应，最后都必须调用 `ngx_http_next_header_filter(r)`**，
否则整条链会断掉，客户端永远收不到响应头。

### 3. 关于 `hash` 与“删除头”

nginx 不真的从列表里删除元素，而是把 `hash` 置 `0`。后续生成响应头时
只输出 `hash != 0` 的项。要删除一个内置头，用对应的 `ngx_http_clear_*` 宏，
例如 `ngx_http_clear_content_length(r)`。

## 配置示例

```nginx
load_module modules/ngx_http_hello_header_filter_module.so;

server {
    listen 18080;

    location /hdr {
        hello_header_value "world";
        return 200 "look at the X-Hello response header\n";
    }
}
```

## 编译与验证

```bash
./build.sh
$HOME/nginx-inst/sbin/nginx -p $HOME/nginx-inst/

curl -sI http://127.0.0.1:18080/hdr | tr -d '\r' | grep -i x-hello
```

预期输出：

```text
X-Hello: world
```

## 常见坑

| 现象 | 原因与解决 |
| --- | --- |
| 客户端挂起 / 收不到响应 | 忘记在最末尾调用 `ngx_http_next_header_filter(r)` |
| 头重复出现多次 | reload 前没重启；或 `ngx_list_push` 前没做去重检查 |
| `X-Hello` 不输出 | 忘了 `h->hash = 1` |
| 顺序不符合预期 | 过滤器顺序与注册顺序相反；用 `ngx_module_order` 显式排序 |
| 想看完整响应头 | `curl -sI`，或 `curl -sv` 查看原始头 |
<!-- 本章代码 begin:chapter5 -->

## 完整代码（ngx_http_hello_header_filter_module.c）

> 本章模块的完整 C 源码，已带中文注释。由 [`scripts/sync-code-readme.sh`](../scripts/sync-code-readme.sh) 自动同步；以源码文件 [`ngx_http_hello_header_filter_module.c`](ngx_http_hello_header_filter_module.c) 为准。

<details>
<summary>展开 / 收起 ngx_http_hello_header_filter_module.c（共 200 行）</summary>

```c
/*
 * ============================================================================
 *  ngx_http_hello_header_filter_module.c
 * ----------------------------------------------------------------------------
 *  Nginx Module Cookbook —— 第 5 步：响应头过滤器（header filter）
 *
 *  过滤器的本质是一条“单向链表”：每个过滤器在处理完之后调用“下一个”过滤器。
 *  nginx 用两个全局变量维护响应头过滤器链：
 *
 *      ngx_http_top_header_filter   —— 链头，ngx_http_send_header() 从这里开始
 *      ngx_http_top_body_filter     —— 链头，ngx_http_output_filter() 从这里开始
 *
 *  模块的 postconfiguration 阶段把自己“插到链头”：
 *
 *      static ngx_http_output_header_filter_pt ngx_http_next_header_filter;
 *
 *      ngx_http_next_header_filter = ngx_http_top_header_filter;
 *      ngx_http_top_header_filter  = my_header_filter;
 *
 *  这样在过滤器里调用 ngx_http_next_header_filter(r) 就能继续往下走。
 *
 *  本示例：给所有状态码为 200 的响应追加一个响应头
 *
 *      X-Hello: <配置的值>
 *
 *  配置示例：
 *
 *      location / {
 *          hello_header_value "world";
 *      }
 * ============================================================================
 */

#include <ngx_config.h>
#include <ngx_core.h>
#include <ngx_http.h>


/* location 级配置：x-hello 头的值；为空则不添加 */
typedef struct {
    ngx_str_t    value;
} ngx_http_hello_header_filter_loc_conf_t;


/* 前置声明 */
static void *ngx_http_hello_header_filter_create_loc_conf(ngx_conf_t *cf);
static char *ngx_http_hello_header_filter_merge_loc_conf(ngx_conf_t *cf,
    void *parent, void *child);
static ngx_int_t ngx_http_hello_header_filter_init(ngx_conf_t *cf);
static ngx_int_t ngx_http_hello_header_filter(ngx_http_request_t *r);


/* 指令表 */
static ngx_command_t ngx_http_hello_header_filter_commands[] = {

    { ngx_string("hello_header_value"),
      NGX_HTTP_LOC_CONF|NGX_HTTP_LIF_CONF|NGX_CONF_TAKE1,
      ngx_conf_set_str_slot,
      NGX_HTTP_LOC_CONF_OFFSET,
      offsetof(ngx_http_hello_header_filter_loc_conf_t, value),
      NULL },

      ngx_null_command
};


/* 模块上下文：postconfiguration 里完成过滤器注册 */
static ngx_http_module_t ngx_http_hello_header_filter_module_ctx = {
    NULL,                                              /* preconfiguration */
    ngx_http_hello_header_filter_init,                 /* postconfiguration */

    NULL,                                              /* create main configuration */
    NULL,                                              /* init main configuration */

    NULL,                                              /* create server configuration */
    NULL,                                              /* merge server configuration */

    ngx_http_hello_header_filter_create_loc_conf,      /* create location configuration */
    ngx_http_hello_header_filter_merge_loc_conf        /* merge location configuration */
};


ngx_module_t ngx_http_hello_header_filter_module = {
    NGX_MODULE_V1,
    &ngx_http_hello_header_filter_module_ctx,          /* module context */
    ngx_http_hello_header_filter_commands,             /* module directives */
    NGX_HTTP_MODULE,                                   /* module type */
    NULL,                                              /* init master */
    NULL,                                              /* init module */
    NULL,                                              /* init process */
    NULL,                                              /* init thread */
    NULL,                                              /* exit thread */
    NULL,                                              /* exit process */
    NULL,                                              /* exit master */
    NGX_MODULE_V1_PADDING
};


/*
 * 保存“下一个”头过滤器。必须是文件级静态变量，
 * 因为 nginx 的过滤器链是全局的（每个 worker 进程一份）。
 */
static ngx_http_output_header_filter_pt  ngx_http_next_header_filter;


static void *
ngx_http_hello_header_filter_create_loc_conf(ngx_conf_t *cf)
{
    ngx_http_hello_header_filter_loc_conf_t  *conf;

    conf = ngx_pcalloc(cf->pool,
                       sizeof(ngx_http_hello_header_filter_loc_conf_t));
    if (conf == NULL) {
        return NULL;
    }

    return conf;
}


static char *
ngx_http_hello_header_filter_merge_loc_conf(ngx_conf_t *cf, void *parent,
    void *child)
{
    ngx_http_hello_header_filter_loc_conf_t  *prev = parent;
    ngx_http_hello_header_filter_loc_conf_t  *conf = child;

    /* 默认空字符串：不添加响应头 */
    ngx_conf_merge_str_value(conf->value, prev->value, "");

    return NGX_CONF_OK;
}


/* ----------------------------------------------------------------------------
 * postconfiguration：把本模块的头过滤器插入链条头部。
 *
 * 注册顺序与执行顺序相反：越晚注册的越先执行。
 * 对于 filter 模块，也可以用 config 里的 ngx_module_order 精确控制顺序。
 * -------------------------------------------------------------------------- */
static ngx_int_t
ngx_http_hello_header_filter_init(ngx_conf_t *cf)
{
    /* 保存旧链头，作为“下一个”过滤器 */
    ngx_http_next_header_filter = ngx_http_top_header_filter;

    /* 把自己设为新链头 */
    ngx_http_top_header_filter = ngx_http_hello_header_filter;

    return NGX_OK;
}


/* ----------------------------------------------------------------------------
 * 头过滤器实现。
 *
 * 关键点：
 *   1) 无论是否修改，最后都必须调用 ngx_http_next_header_filter(r)；
 *   2) 只处理我们关心的响应（这里仅处理 200）；
 *   3) 通过 ngx_list_push(&r->headers_out.headers) 追加响应头。
 * -------------------------------------------------------------------------- */
static ngx_int_t
ngx_http_hello_header_filter(ngx_http_request_t *r)
{
    ngx_http_hello_header_filter_loc_conf_t  *conf;
    ngx_table_elt_t                          *h;

    /* 读取本 location 的配置 */
    conf = ngx_http_get_module_loc_conf(r, ngx_http_hello_header_filter_module);

    /* 未配置值，或状态码不是 200，直接交给下一个过滤器 */
    if (conf->value.len == 0 || r->headers_out.status != NGX_HTTP_OK) {
        return ngx_http_next_header_filter(r);
    }

    /*
     * 追加一个响应头。
     * headers_out.headers 是一个 ngx_list_t，元素类型为 ngx_table_elt_t。
     */
    h = ngx_list_push(&r->headers_out.headers);
    if (h == NULL) {
        return NGX_ERROR;
    }

    /*
     * hash = 1 表示该头部有效，会被输出；
     * 若某处需要“删除”一个头部，可以把 hash 置 0（例如 ngx_http_clear_*）。
     */
    h->hash = 1;

    /* 头部名固定为 X-Hello，注意这里不会做重复检查 */
    ngx_str_set(&h->key, "X-Hello");

    /* 头部值直接复制配置里的字符串 */
    h->value = conf->value;

    /* 继续调用下一个头过滤器 */
    return ngx_http_next_header_filter(r);
}
```

</details>

<!-- 本章代码 end:chapter5 -->

<a id="chapter-6"></a>
# Chapter 6 - 响应体过滤器（Body Filter）

## 目标

实现一个“文本替换”响应体过滤器：把响应体里的指定字符串替换成另一个字符串。

```nginx
hello_sub_filter "nginx" "Nginx";
```

效果：`hello nginx, i love nginx` → `hello Nginx, i love Nginx`。

这是最能体现 body filter 工作机制的例子，同时也是细节最多、最容易出错的一章。

## 关键知识点

| 概念 | 说明 |
| --- | --- |
| `ngx_http_output_body_filter_pt` | 体过滤器函数指针类型 |
| `ngx_http_top_body_filter` | 体过滤器链的链头 |
| `ngx_chain_t` | 缓冲区链，`body filter` 的输入输出都是它 |
| `ngx_buf_t` | 一块缓冲区，`pos`/`last` 是内存数据的起止 |
| `ngx_buf_special(b)` | 判断是否为“特殊缓冲区”（flush、last_buf 等，无数据） |
| `ngx_buf_in_memory(b)` | 判断是否为内存缓冲区（区别于 sendfile 的文件缓冲区） |
| `ngx_http_clear_content_length(r)` | 把 `Content-Length` 置为 -1，改用 chunked |
| `ngx_alloc_chain_link()` | 申请一个新的 `ngx_chain_t` 节点 |
| `ngx_calloc_buf()` | 申请并清零一个 `ngx_buf_t` |

## body filter 的三大铁律

1. **传入链的节点归调用者所有**：可以读它的 `buf`，但**不能**复用它的
   `ngx_chain_t` 节点，必须自己 `ngx_alloc_chain_link()` 申请新节点。
2. **改了长度就要清 `Content-Length`**：在**头过滤器**里调用
   `ngx_http_clear_content_length(r)`，让 nginx 自动改用 chunked 传输编码。
3. **结束标记要继承**：新缓冲区的 `last_buf` / `last_in_chain` / `flush`
   必须从原缓冲区继承，否则响应无法正常结束（客户端会一直等）。

## 代码讲解

### 1. 同时注册头、体两个过滤器

```c
static ngx_int_t
ngx_http_hello_body_filter_init(ngx_conf_t *cf)
{
    ngx_http_next_header_filter = ngx_http_top_header_filter;
    ngx_http_top_header_filter  = ngx_http_hello_body_filter_header_filter;

    ngx_http_next_body_filter = ngx_http_top_body_filter;
    ngx_http_top_body_filter  = ngx_http_hello_body_filter_body_filter;

    return NGX_OK;
}
```

过滤器模块通常都要**成对**注册：头过滤器负责调整 `Content-Length`，
体过滤器负责改数据。

### 2. 头过滤器：让 Content-Length 失效

```c
if (!conf->enable
    || r->headers_out.status != NGX_HTTP_OK
    || r->headers_out.content_encoding              /* 已 gzip，别乱动 */
    || r->headers_out.status == NGX_HTTP_PARTIAL_CONTENT)  /* Range 请求 */
{
    return ngx_http_next_header_filter(r);
}

ngx_http_clear_content_length(r);
ngx_http_clear_accept_ranges(r);
```

`ngx_http_clear_content_length(r)` 会把 `content_length_n` 置为 `-1`，
nginx 便会自动使用 `Transfer-Encoding: chunked`。

### 3. 体过滤器：构造新的缓冲区链

```c
out = NULL;
ll  = &out;                         /* ll 指向“链尾的 next 指针” */

for (cl = in; cl; cl = cl->next) {
    b = cl->buf;

    /* 特殊缓冲区、文件缓冲区、空缓冲区：原样透传 */
    if (ngx_buf_special(b) || !ngx_buf_in_memory(b)
        || b->pos == NULL || b->last <= b->pos)
    {
        append(&ll, b);
        continue;
    }

    /* 统计匹配次数 -> 计算新长度 -> 申请新内存 -> 逐段拷贝 */
    ...
    nb = ngx_calloc_buf(r->pool);
    nb->pos = newdata;
    nb->last = newdata + newlen;
    nb->memory = 1;
    nb->temporary = 1;
    nb->last_buf      = b->last_buf;        /* 继承结束标记 */
    nb->last_in_chain = b->last_in_chain;
    nb->flush         = b->flush;

    append(&ll, nb);
}

return ngx_http_next_body_filter(r, out);
```

`ll`（`ngx_chain_t ***`）是一个“二级指针技巧”：它始终指向链尾的
`next` 指针，因此追加节点时不需要额外判断“链是否为空”。

### 4. 追加节点

```c
static ngx_int_t
ngx_http_hello_body_filter_append(ngx_http_request_t *r, ngx_chain_t ***ll,
    ngx_buf_t *b)
{
    ngx_chain_t  *cl;

    cl = ngx_alloc_chain_link(r->pool);   /* 必须新申请节点 */
    if (cl == NULL) {
        return NGX_ERROR;
    }

    cl->buf  = b;
    cl->next = NULL;

    **ll = cl;            /* 接到链尾 */
    *ll  = &cl->next;     /* 更新链尾指针 */

    return NGX_OK;
}
```

## 配置示例

```nginx
load_module modules/ngx_http_hello_body_filter_module.so;

server {
    listen 18080;

    location /sub {
        hello_sub_filter "nginx" "Nginx";
        return 200 "hello nginx, i love nginx\n";
    }
}
```

## 编译与验证

```bash
./build.sh
$HOME/nginx-inst/sbin/nginx -p $HOME/nginx-inst/

curl -s http://127.0.0.1:18080/sub
# hello Nginx, i love Nginx

# 因为改了长度，响应不再有 Content-Length，而是 chunked
curl -sI http://127.0.0.1:18080/sub | tr -d '\r' | grep -i -E 'transfer|content-length'
```

## 本示例的局限（生产请用官方 `sub_filter`）

| 局限 | 说明 |
| --- | --- |
| 不跨缓冲区匹配 | 只在单个 `ngx_buf_t` 内部查找，pattern 被切到两块缓冲区之间就会漏 |
| 区分大小写 | 没有做大小写不敏感匹配 |
| 不处理文件缓冲区 | `sendfile` 产生的文件缓冲区会原样透传（不做替换） |
| 不做字符集/编码处理 | 直接按字节比较 |

真实业务里请优先使用官方 `ngx_http_sub_module`（配置指令 `sub_filter`、
`sub_filter_once`、`sub_filter_types`）。

## 常见坑

| 现象 | 原因与解决 |
| --- | --- |
| 响应一直不结束 / 客户端超时 | 新缓冲区没继承 `last_buf` / `last_in_chain` |
| 复用了传入链的节点导致崩溃/乱码 | 传入的 `ngx_chain_t` 归调用者，必须自己 `ngx_alloc_chain_link()` |
| 长度对不上 / 响应被截断 | 忘了清 `Content-Length`，或 `newlen` 算错 |
| gzip 之后插入了乱码 | 在头过滤器里没排除 `content_encoding` |
| 静态文件替换不生效 | 文件走的是文件缓冲区（`ngx_buf_in_memory` 为假），本示例直接透传 |
<!-- 本章代码 begin:chapter6 -->

## 完整代码（ngx_http_hello_body_filter_module.c）

> 本章模块的完整 C 源码，已带中文注释。由 [`scripts/sync-code-readme.sh`](../scripts/sync-code-readme.sh) 自动同步；以源码文件 [`ngx_http_hello_body_filter_module.c`](ngx_http_hello_body_filter_module.c) 为准。

<details>
<summary>展开 / 收起 ngx_http_hello_body_filter_module.c（共 397 行）</summary>

```c
/*
 * ============================================================================
 *  ngx_http_hello_body_filter_module.c
 * ----------------------------------------------------------------------------
 *  Nginx Module Cookbook —— 第 6 步：响应体过滤器（body filter）
 *
 *  本示例实现一个“文本替换过滤器”，把响应体中的 pattern 替换为 replacement。
 *  这是最能体现 body filter 工作机制的例子，同时也是最需要注意细节的例子。
 *
 *  核心要点：
 *
 *    1. body filter 收到的是“缓冲区链” ngx_chain_t，必须逐块处理；
 *    2. 传入链的 chain 节点属于调用者，不能复用或修改，必须自己申请节点；
 *    3. 修改了响应体长度后，必须在“头过滤器”里把 Content-Length 清掉，
 *       改用 chunked 传输（content_length_n = -1）；
 *    4. 非内存缓冲区（如 sendfile 的文件缓冲区）、特殊缓冲区直接透传。
 *
 *  配置示例：
 *
 *      location /hello {
 *          hello_sub_filter "nginx" "Nginx";   # 把 nginx 替换成 Nginx
 *          return 200 "hello nginx, i love nginx\n";
 *      }
 *
 *  局限性（生产环境请使用官方 ngx_http_sub_module / sub_filter）：
 *    - 只在单个缓冲区内部做替换，不处理跨缓冲区边界的匹配；
 *    - 不做大小写不敏感的匹配。
 * ============================================================================
 */

#include <ngx_config.h>
#include <ngx_core.h>
#include <ngx_http.h>


/* location 级配置 */
typedef struct {
    ngx_flag_t   enable;        /* 是否启用替换 */
    ngx_str_t    pattern;       /* 被替换的字符串 */
    ngx_str_t    replacement;   /* 用来替换的字符串 */
} ngx_http_hello_body_filter_loc_conf_t;


/* 前置声明 */
static void *ngx_http_hello_body_filter_create_loc_conf(ngx_conf_t *cf);
static char *ngx_http_hello_body_filter_merge_loc_conf(ngx_conf_t *cf,
    void *parent, void *child);
static char *ngx_http_hello_body_filter(ngx_conf_t *cf, ngx_command_t *cmd,
    void *conf);
static ngx_int_t ngx_http_hello_body_filter_init(ngx_conf_t *cf);
static ngx_int_t ngx_http_hello_body_filter_header_filter(ngx_http_request_t *r);
static ngx_int_t ngx_http_hello_body_filter_body_filter(ngx_http_request_t *r,
    ngx_chain_t *in);
static u_char *ngx_http_hello_body_filter_search(u_char *p, u_char *last,
    u_char *pat, size_t plen);
static ngx_int_t ngx_http_hello_body_filter_append(ngx_http_request_t *r,
    ngx_chain_t ***ll, ngx_buf_t *b);


/*
 * 指令：hello_sub_filter <pattern> <replacement>;
 * 因为要接收两个参数，这里不使用内置的 slot 函数，而是自己实现 set 回调。
 */
static ngx_command_t ngx_http_hello_body_filter_commands[] = {

    { ngx_string("hello_sub_filter"),
      NGX_HTTP_LOC_CONF|NGX_HTTP_LIF_CONF|NGX_CONF_TAKE2,
      ngx_http_hello_body_filter,
      NGX_HTTP_LOC_CONF_OFFSET,
      0,
      NULL },

      ngx_null_command
};


/* 模块上下文：postconfiguration 注册头、体两个过滤器 */
static ngx_http_module_t ngx_http_hello_body_filter_module_ctx = {
    NULL,                                          /* preconfiguration */
    ngx_http_hello_body_filter_init,               /* postconfiguration */

    NULL,                                          /* create main configuration */
    NULL,                                          /* init main configuration */

    NULL,                                          /* create server configuration */
    NULL,                                          /* merge server configuration */

    ngx_http_hello_body_filter_create_loc_conf,    /* create location configuration */
    ngx_http_hello_body_filter_merge_loc_conf      /* merge location configuration */
};


ngx_module_t ngx_http_hello_body_filter_module = {
    NGX_MODULE_V1,
    &ngx_http_hello_body_filter_module_ctx,        /* module context */
    ngx_http_hello_body_filter_commands,           /* module directives */
    NGX_HTTP_MODULE,                               /* module type */
    NULL,                                          /* init master */
    NULL,                                          /* init module */
    NULL,                                          /* init process */
    NULL,                                          /* init thread */
    NULL,                                          /* exit thread */
    NULL,                                          /* exit process */
    NULL,                                          /* exit master */
    NGX_MODULE_V1_PADDING
};


/* 过滤器链上的“下一个”节点 */
static ngx_http_output_header_filter_pt  ngx_http_next_header_filter;
static ngx_http_output_body_filter_pt    ngx_http_next_body_filter;


static void *
ngx_http_hello_body_filter_create_loc_conf(ngx_conf_t *cf)
{
    ngx_http_hello_body_filter_loc_conf_t  *conf;

    conf = ngx_pcalloc(cf->pool,
                       sizeof(ngx_http_hello_body_filter_loc_conf_t));
    if (conf == NULL) {
        return NULL;
    }

    /* 布尔型配置必须显式标记为 NGX_CONF_UNSET */
    conf->enable = NGX_CONF_UNSET;

    return conf;
}


static char *
ngx_http_hello_body_filter_merge_loc_conf(ngx_conf_t *cf, void *parent,
    void *child)
{
    ngx_http_hello_body_filter_loc_conf_t  *prev = parent;
    ngx_http_hello_body_filter_loc_conf_t  *conf = child;

    /* 默认关闭 */
    ngx_conf_merge_value(conf->enable, prev->enable, 0);

    /* pattern / replacement 只有在启用了自定义 set 函数时才有值，
     * 因此这里不需要 merge（未启用时保持空即可）。 */

    return NGX_CONF_OK;
}


/* 自定义指令处理函数：解析两个参数 */
static char *
ngx_http_hello_body_filter(ngx_conf_t *cf, ngx_command_t *cmd, void *conf)
{
    ngx_http_hello_body_filter_loc_conf_t  *flcf = conf;
    ngx_str_t                              *value;

    /* 防重：同一条指令配置两次要报错 */
    if (flcf->enable != NGX_CONF_UNSET) {
        return "is duplicate";
    }

    /*
     * cf->args 是本条指令的所有参数（含指令名本身）。
     * value[0] 是指令名，value[1]、value[2] 才是参数。
     * 配置文件里解析出来的字符串是存放在 cf->pool 中的，且以 '\0' 结尾。
     */
    value = cf->args->elts;

    if (value[1].len == 0) {
        ngx_conf_log_error(NGX_LOG_EMERG, cf, 0,
                           "hello_sub_filter pattern must not be empty");
        return NGX_CONF_ERROR;
    }

    flcf->pattern = value[1];
    flcf->replacement = value[2];
    flcf->enable = 1;

    return NGX_CONF_OK;
}


/* 把本模块的头、体过滤器分别插入对应链条的头部 */
static ngx_int_t
ngx_http_hello_body_filter_init(ngx_conf_t *cf)
{
    ngx_http_next_header_filter = ngx_http_top_header_filter;
    ngx_http_top_header_filter = ngx_http_hello_body_filter_header_filter;

    ngx_http_next_body_filter = ngx_http_top_body_filter;
    ngx_http_top_body_filter = ngx_http_hello_body_filter_body_filter;

    return NGX_OK;
}


/* ----------------------------------------------------------------------------
 * 头过滤器：既然我们可能会改变响应体长度，就必须让 Content-Length 失效。
 *
 * ngx_http_clear_content_length(r) 宏会：
 *   - 把 content_length_n 置为 -1（表示长度未知）；
 *   - 把 headers_out.content_length 头部标记为无效。
 * 这样 nginx 会自动改用 chunked 传输编码。
 * -------------------------------------------------------------------------- */
static ngx_int_t
ngx_http_hello_body_filter_header_filter(ngx_http_request_t *r)
{
    ngx_http_hello_body_filter_loc_conf_t  *conf;

    conf = ngx_http_get_module_loc_conf(r, ngx_http_hello_body_filter_module);

    /* 未启用，或状态码不是 200，或已经有 Content-Encoding（例如 gzip 后），
     * 或返回的是 206 Partial Content（Range 请求），都直接透传。 */
    if (!conf->enable
        || r->headers_out.status != NGX_HTTP_OK
        || r->headers_out.content_encoding
        || r->headers_out.status == NGX_HTTP_PARTIAL_CONTENT)
    {
        return ngx_http_next_header_filter(r);
    }

    ngx_http_clear_content_length(r);
    ngx_http_clear_accept_ranges(r);

    return ngx_http_next_header_filter(r);
}


/* ----------------------------------------------------------------------------
 * 体过滤器：真正做替换的地方。
 * -------------------------------------------------------------------------- */
static ngx_int_t
ngx_http_hello_body_filter_body_filter(ngx_http_request_t *r, ngx_chain_t *in)
{
    ngx_http_hello_body_filter_loc_conf_t  *conf;
    ngx_chain_t                            *cl, *out, **ll;
    ngx_buf_t                              *b, *nb;
    u_char                                 *p, *q, *dst, *newdata;
    size_t                                  len, newlen, plen, rlen;
    ngx_uint_t                              n;

    conf = ngx_http_get_module_loc_conf(r, ngx_http_hello_body_filter_module);

    /* 未启用，或者根本没有响应体，直接交给下一个过滤器 */
    if (!conf->enable || in == NULL || conf->pattern.len == 0) {
        return ngx_http_next_body_filter(r, in);
    }

    plen = conf->pattern.len;
    rlen = conf->replacement.len;

    /* out 是我们要构造的新链；ll 指向“最后一个节点的 next 指针” */
    out = NULL;
    ll = &out;

    for (cl = in; cl; cl = cl->next) {
        b = cl->buf;

        /*
         * 特殊缓冲区（如 flush/last_buf 标记）以及文件缓冲区不做替换，
         * 原样透传（但仍需为它们申请属于本模块的 chain 节点）。
         */
        if (ngx_buf_special(b) || !ngx_buf_in_memory(b)
            || b->pos == NULL || b->last <= b->pos)
        {
            if (ngx_http_hello_body_filter_append(r, &ll, b) != NGX_OK) {
                return NGX_ERROR;
            }
            continue;
        }

        /* ---- 统计当前缓冲区内的匹配次数 ---- */
        len = b->last - b->pos;
        n = 0;
        p = b->pos;
        while ((q = ngx_http_hello_body_filter_search(p, b->last,
                                                      conf->pattern.data,
                                                      plen))
               != NULL)
        {
            n++;
            p = q + plen;
        }

        /* 没有匹配，原样透传 */
        if (n == 0) {
            if (ngx_http_hello_body_filter_append(r, &ll, b) != NGX_OK) {
                return NGX_ERROR;
            }
            continue;
        }

        /* ---- 计算替换后的新长度 ---- */
        if (rlen >= plen) {
            newlen = len + n * (rlen - plen);
        } else {
            newlen = len - n * (plen - rlen);
        }

        /* 从请求内存池申请新缓冲区 */
        newdata = ngx_pnalloc(r->pool, newlen ? newlen : 1);
        if (newdata == NULL) {
            return NGX_ERROR;
        }

        /* ---- 执行替换 ---- */
        dst = newdata;
        p = b->pos;
        while ((q = ngx_http_hello_body_filter_search(p, b->last,
                                                      conf->pattern.data,
                                                      plen))
               != NULL)
        {
            /* 拷贝匹配点之前的内容 */
            dst = ngx_cpymem(dst, p, q - p);
            /* 拷贝替换内容 */
            if (rlen) {
                dst = ngx_cpymem(dst, conf->replacement.data, rlen);
            }
            p = q + plen;
        }
        /* 拷贝最后一段尾部 */
        dst = ngx_cpymem(dst, p, b->last - p);

        /* ---- 构造新的 ngx_buf_t ---- */
        nb = ngx_calloc_buf(r->pool);
        if (nb == NULL) {
            return NGX_ERROR;
        }

        nb->pos = newdata;
        nb->last = newdata + newlen;
        nb->memory = 1;
        nb->temporary = 1;

        /* 继承原缓冲区的结束标记，否则响应无法正常结束 */
        nb->last_buf = b->last_buf;
        nb->last_in_chain = b->last_in_chain;
        nb->flush = b->flush;

        if (ngx_http_hello_body_filter_append(r, &ll, nb) != NGX_OK) {
            return NGX_ERROR;
        }
    }

    /* 把构造好的新链交给下一个 body filter */
    return ngx_http_next_body_filter(r, out);
}


/* 在 [p, last) 范围内查找 pat（长度为 plen），返回匹配起点或 NULL */
static u_char *
ngx_http_hello_body_filter_search(u_char *p, u_char *last, u_char *pat,
    size_t plen)
{
    if (plen == 0) {
        return NULL;
    }

    while ((size_t) (last - p) >= plen) {
        if (*p == *pat && ngx_memcmp(p, pat, plen) == 0) {
            return p;
        }
        p++;
    }

    return NULL;
}


/*
 * 追加一个缓冲区到输出链。
 *
 * 注意：**必须** 申请新的 ngx_chain_t，不能复用传入链的节点，
 * 因为传入链的节点归调用者所有。
 *
 * ll 是“指向最后一个节点 next 指针的指针”，初始指向 &out。
 */
static ngx_int_t
ngx_http_hello_body_filter_append(ngx_http_request_t *r, ngx_chain_t ***ll,
    ngx_buf_t *b)
{
    ngx_chain_t  *cl;

    cl = ngx_alloc_chain_link(r->pool);
    if (cl == NULL) {
        return NGX_ERROR;
    }

    cl->buf = b;
    cl->next = NULL;

    **ll = cl;          /* 接到链尾 */
    *ll = &cl->next;    /* 更新链尾指针的地址 */

    return NGX_OK;
}
```

</details>

<!-- 本章代码 end:chapter6 -->

<a id="chapter-7"></a>
# Chapter 7 - 子请求与内部鉴权（Subrequest）

## 目标

实现一个“内部鉴权”模块，行为类似官方 `auth_request`：

1. 对配置了 `hello_subrequest <uri>` 的 location，在 **ACCESS 阶段**发起一个
   **子请求**；
2. 子请求访问一个 `internal` 的内部 location，由它决定放行还是拒绝；
3. 子请求返回 `2xx` 就放行主请求，否则以子请求的状态码拒绝。

```nginx
location = /auth {
    internal;
    if ($arg_token = "secret") { return 200; }
    return 403;
}

location /protected {
    hello_subrequest /auth;
    hello_world;
}
```

## 什么是子请求

子请求（subrequest）是 nginx 内部发起的一个“请求中的请求”。它不是 HTTP
重定向，也不会产生新的网络连接：客户端的请求体、连接都复用主请求的。

典型用途：

- 访问鉴权（`auth_request`）；
- `ssi` / `addition` 模块拼接内容；
- `mirror` 复制流量；
- 上游健康检查等。

### 异步模型：这是本章的核心

子请求是**异步**的。发起后主请求不能继续往下走，否则子请求还没完成就
往下执行了。nginx 的做法是：

```text
ACCESS 阶段处理器 发起子请求 -> return NGX_AGAIN（挂起）
        │
        ▼
   子请求异步执行，访问 /auth
        │
        ▼
   子请求完成 -> 调用 post_subrequest 回调（设置 ctx->status）
        │
        ▼
   nginx 重新调用 ACCESS 阶段处理器（此时 ctx->done == 1）
        │
        ├─ 2xx  -> return NGX_OK     （放行，进入 CONTENT 阶段）
        └─ 其它 -> return 状态码      （拒绝）
```

因为要跨越多轮事件循环保存中间状态，我们必须使用**请求上下文**（module ctx）。

## 关键知识点

| 概念 | 说明 |
| --- | --- |
| `NGX_HTTP_ACCESS_PHASE` | 注册鉴权处理器的阶段 |
| `ngx_http_subrequest()` | 创建并启动一个子请求 |
| `ngx_http_post_subrequest_t` | 子请求完成回调（`handler` + `data`） |
| `NGX_HTTP_SUBREQUEST_WAITED` | 主请求等待子请求完成 |
| `ngx_http_get_module_ctx` / `ngx_http_set_ctx` | 读写请求级上下文 |
| `NGX_AGAIN` | 阶段处理器挂起 |
| `internal;` | 该 location 只允许内部请求访问 |
| `sr->header_only = 1` | 只取子请求的状态，不要它的响应体 |
| `sr->parent` | 子请求指向主请求的指针 |

## 代码讲解

### 1. 注册到 ACCESS 阶段

```c
h = ngx_array_push(&cmcf->phases[NGX_HTTP_ACCESS_PHASE].handlers);
*h = ngx_http_hello_subrequest_handler;
```

（`ACCESS` 阶段正是 `allow`/`deny`、`auth_basic` 所在的阶段。）

### 2. 请求上下文与回调结构

```c
typedef struct {
    ngx_uint_t          done;        /* 子请求是否已完成 */
    ngx_uint_t          status;      /* 子请求响应的状态码 */
    ngx_http_request_t *subrequest;  /* 子请求对象 */
} ngx_http_hello_subrequest_ctx_t;
```

### 3. ACCESS 处理器：第一次进入 vs 恢复后进入

```c
ctx = ngx_http_get_module_ctx(r, ngx_http_hello_subrequest_module);

if (ctx != NULL) {
    if (!ctx->done) {
        return NGX_AGAIN;                 /* 子请求还没完成，继续等 */
    }

    if (ctx->status >= NGX_HTTP_OK
        && ctx->status < NGX_HTTP_SPECIAL_RESPONSE)
    {
        return NGX_OK;                    /* 2xx 放行 */
    }
    return (ngx_int_t) ctx->status;       /* 其它状态码直接拒绝 */
}
```

> 关键理解：同一个函数**会被调用两次**。第一次 `ctx == NULL`（发起子请求），
> 第二次 `ctx != NULL && ctx->done`（子请求完成后 nginx 重新跑阶段）。

### 4. 发起子请求

```c
ctx = ngx_pcalloc(r->pool, sizeof(ngx_http_hello_subrequest_ctx_t));

ps = ngx_pcalloc(r->pool, sizeof(ngx_http_post_subrequest_t));
ps->handler = ngx_http_hello_subrequest_done;
ps->data    = ctx;

if (ngx_http_subrequest(r, &slcf->uri, &r->args, &sr, ps,
                        NGX_HTTP_SUBREQUEST_WAITED) != NGX_OK)
{
    return NGX_ERROR;
}

sr->request_body = ngx_pcalloc(r->pool, sizeof(ngx_http_request_body_t));
sr->header_only  = 1;          /* 只要状态码，不要响应体 */

ctx->subrequest = sr;
ngx_http_set_ctx(r, ctx, ngx_http_hello_subrequest_module);

return NGX_AGAIN;              /* 挂起 */
```

**关于 `args` 参数**：`ngx_http_subrequest()` 的 `args` 传 `NULL` **并不会**
自动继承主请求的查询参数，而是得到一个空的 `args`，于是子请求里的
`$arg_xxx` 全部为空。要让子请求共享主请求的查询串，必须显式传 `&r->args`。
（这一点文档里没有强调，很容易踩坑。）

### 5. 完成回调

```c
static ngx_int_t
ngx_http_hello_subrequest_done(ngx_http_request_t *r, void *data, ngx_int_t rc)
{
    ngx_http_hello_subrequest_ctx_t  *ctx = data;

    ctx->done   = 1;
    ctx->status = r->headers_out.status;   /* 注意 r 是子请求 */

    return rc;
}
```

回调的第一个参数 `r` 是**子请求**，不是主请求（主请求是 `r->parent`）；
`data` 就是我们创建子请求时传入的 `ctx`。

## 配置示例

```nginx
load_module modules/ngx_http_hello_subrequest_module.so;

server {
    listen 18080;

    location = /auth {
        internal;                             # 禁止外部直接访问
        if ($arg_token = "secret") {
            return 200;
        }
        return 403;
    }

    location /protected {
        hello_subrequest /auth;               # 先鉴权
        hello_world;                          # 通过后返回 Hello, World!
    }
}
```

## 编译与验证

```bash
./build.sh
$HOME/nginx-inst/sbin/nginx -p $HOME/nginx-inst/

# 无 token -> 403
curl -s -o /dev/null -w '%{http_code}\n' http://127.0.0.1:18080/protected

# 正确 token -> 200 + Hello, World!
curl -s -w '\n%{http_code}\n' 'http://127.0.0.1:18080/protected?token=secret'

# 错误 token -> 403
curl -s -o /dev/null -w '%{http_code}\n' 'http://127.0.0.1:18080/protected?token=bad'
```

错误日志会打印子请求的状态码：

```bash
grep hello_subrequest $HOME/nginx-inst/logs/error.log
```

## 常见坑

| 现象 | 原因与解决 |
| --- | --- |
| 子请求里 `$arg_xxx` 全为空 | `ngx_http_subrequest()` 的 `args` 传了 `NULL`，应传 `&r->args` |
| 请求一直挂起不返回 | 处理器返回了 `NGX_AGAIN` 却没设置 `post_subrequest` 回调，没人恢复阶段 |
| 死循环 / “subrequests cycle” | 子请求又打到了同一个会发起子请求的 location；用 `internal` + 独立 URI |
| 状态码不准 | 读的是 `r->headers_out.status`（子请求的），不是主请求的 |
| 处理器被调用两次导致重复发子请求 | 忘了用 ctx 判断；第二次进入时 `ctx != NULL` |
| `nested in-memory subrequest` 报错 | 在 in-memory 子请求里又发起子请求，nginx 不支持 |
<!-- 本章代码 begin:chapter7 -->

## 完整代码（ngx_http_hello_subrequest_module.c）

> 本章模块的完整 C 源码，已带中文注释。由 [`scripts/sync-code-readme.sh`](../scripts/sync-code-readme.sh) 自动同步；以源码文件 [`ngx_http_hello_subrequest_module.c`](ngx_http_hello_subrequest_module.c) 为准。

<details>
<summary>展开 / 收起 ngx_http_hello_subrequest_module.c（共 286 行）</summary>

```c
/*
 * ============================================================================
 *  ngx_http_hello_subrequest_module.c
 * ----------------------------------------------------------------------------
 *  Nginx Module Cookbook —— 第 7 步：子请求（subrequest）与访问阶段
 *
 *  本示例实现一个“内部鉴权”模块，效果类似官方的 auth_request：
 *
 *      - 对配置了 hello_subrequest 的 location，在 ACCESS 阶段发起一个子请求；
 *      - 子请求访问一个内部 location（internal），由它决定放行还是拒绝；
 *      - 子请求返回 2xx 则放行，否则以子请求的状态码拒绝主请求。
 *
 *  这是 nginx 模块开发中非常典型的“异步”模式：
 *
 *      访问阶段处理器返回 NGX_AGAIN 挂起 -> 子请求异步执行 ->
 *      子请求完成回调设置状态 -> nginx 重新调用访问阶段处理器 ->
 *      此时根据子请求结果返回 NGX_OK 或状态码。
 *
 *  配置示例：
 *
 *      location = /auth {
 *          internal;
 *          if ($arg_token = "secret") { return 200; }
 *          return 403;
 *      }
 *
 *      location /protected {
 *          hello_subrequest /auth;
 *          hello_world;            # 鉴权通过后返回 Hello, World!
 *      }
 *
 *  访问方式：
 *      curl 'http://127.0.0.1:18080/protected?token=secret'   # 200
 *      curl 'http://127.0.0.1:18080/protected'               # 403
 * ============================================================================
 */

#include <ngx_config.h>
#include <ngx_core.h>
#include <ngx_http.h>


/* location 级配置：要请求的内部鉴权 URI */
typedef struct {
    ngx_str_t              uri;
} ngx_http_hello_subrequest_loc_conf_t;


/*
 * 请求级上下文。
 *
 * 由于要经历“发起子请求 -> 等待 -> 子请求完成 -> 恢复阶段处理”，
 * 中间状态必须保存下来。nginx 为每个模块在每个请求上提供了一个
 * void* 槽位（module ctx），用来存放这类信息。
 */
typedef struct {
    ngx_uint_t          done;         /* 子请求是否已完成 */
    ngx_uint_t          status;       /* 子请求响应的状态码 */
    ngx_http_request_t *subrequest;   /* 子请求对象 */
} ngx_http_hello_subrequest_ctx_t;


/* 前置声明 */
static void *ngx_http_hello_subrequest_create_loc_conf(ngx_conf_t *cf);
static char *ngx_http_hello_subrequest_merge_loc_conf(ngx_conf_t *cf,
    void *parent, void *child);
static ngx_int_t ngx_http_hello_subrequest_init(ngx_conf_t *cf);
static ngx_int_t ngx_http_hello_subrequest_handler(ngx_http_request_t *r);
static ngx_int_t ngx_http_hello_subrequest_done(ngx_http_request_t *r,
    void *data, ngx_int_t rc);


/* 指令表 */
static ngx_command_t ngx_http_hello_subrequest_commands[] = {

    { ngx_string("hello_subrequest"),
      NGX_HTTP_LOC_CONF|NGX_HTTP_LIF_CONF|NGX_CONF_TAKE1,
      ngx_conf_set_str_slot,
      NGX_HTTP_LOC_CONF_OFFSET,
      offsetof(ngx_http_hello_subrequest_loc_conf_t, uri),
      NULL },

      ngx_null_command
};


/* 模块上下文：postconfiguration 中注册 ACCESS 阶段处理器 */
static ngx_http_module_t ngx_http_hello_subrequest_module_ctx = {
    NULL,                                          /* preconfiguration */
    ngx_http_hello_subrequest_init,                /* postconfiguration */

    NULL,                                          /* create main configuration */
    NULL,                                          /* init main configuration */

    NULL,                                          /* create server configuration */
    NULL,                                          /* merge server configuration */

    ngx_http_hello_subrequest_create_loc_conf,     /* create location configuration */
    ngx_http_hello_subrequest_merge_loc_conf       /* merge location configuration */
};


ngx_module_t ngx_http_hello_subrequest_module = {
    NGX_MODULE_V1,
    &ngx_http_hello_subrequest_module_ctx,         /* module context */
    ngx_http_hello_subrequest_commands,            /* module directives */
    NGX_HTTP_MODULE,                               /* module type */
    NULL,                                          /* init master */
    NULL,                                          /* init module */
    NULL,                                          /* init process */
    NULL,                                          /* init thread */
    NULL,                                          /* exit thread */
    NULL,                                          /* exit process */
    NULL,                                          /* exit master */
    NGX_MODULE_V1_PADDING
};


static void *
ngx_http_hello_subrequest_create_loc_conf(ngx_conf_t *cf)
{
    ngx_http_hello_subrequest_loc_conf_t  *conf;

    conf = ngx_pcalloc(cf->pool,
                       sizeof(ngx_http_hello_subrequest_loc_conf_t));
    if (conf == NULL) {
        return NULL;
    }

    /* uri 已由 pcalloc 清零，merge 时用 len == 0 判断未配置 */
    return conf;
}


static char *
ngx_http_hello_subrequest_merge_loc_conf(ngx_conf_t *cf, void *parent,
    void *child)
{
    ngx_http_hello_subrequest_loc_conf_t  *prev = parent;
    ngx_http_hello_subrequest_loc_conf_t  *conf = child;

    /* 默认空字符串：不启用鉴权 */
    ngx_conf_merge_str_value(conf->uri, prev->uri, "");

    return NGX_CONF_OK;
}


/* 把处理函数注册到 ACCESS 阶段 */
static ngx_int_t
ngx_http_hello_subrequest_init(ngx_conf_t *cf)
{
    ngx_http_handler_pt        *h;
    ngx_http_core_main_conf_t  *cmcf;

    cmcf = ngx_http_conf_get_module_main_conf(cf, ngx_http_core_module);

    h = ngx_array_push(&cmcf->phases[NGX_HTTP_ACCESS_PHASE].handlers);
    if (h == NULL) {
        return NGX_ERROR;
    }

    *h = ngx_http_hello_subrequest_handler;

    return NGX_OK;
}


/* ----------------------------------------------------------------------------
 * ACCESS 阶段处理器。
 *
 * 第一次进入：发起子请求，返回 NGX_AGAIN，让出执行权；
 * 子请求完成后再进入：此时 ctx->done == 1，根据子请求状态放行或拒绝。
 * -------------------------------------------------------------------------- */
static ngx_int_t
ngx_http_hello_subrequest_handler(ngx_http_request_t *r)
{
    ngx_http_request_t                       *sr;
    ngx_http_post_subrequest_t               *ps;
    ngx_http_hello_subrequest_ctx_t          *ctx;
    ngx_http_hello_subrequest_loc_conf_t     *slcf;

    slcf = ngx_http_get_module_loc_conf(r, ngx_http_hello_subrequest_module);

    /* 未配置，直接放行 */
    if (slcf->uri.len == 0) {
        return NGX_DECLINED;
    }

    ctx = ngx_http_get_module_ctx(r, ngx_http_hello_subrequest_module);

    if (ctx != NULL) {
        /* 子请求尚未完成：继续等待 */
        if (!ctx->done) {
            return NGX_AGAIN;
        }

        ngx_log_error(NGX_LOG_INFO, r->connection->log, 0,
                      "hello_subrequest: auth subrequest status=%ui",
                      ctx->status);

        /* 子请求返回 2xx：放行，进入后续阶段 */
        if (ctx->status >= NGX_HTTP_OK
            && ctx->status < NGX_HTTP_SPECIAL_RESPONSE)
        {
            return NGX_OK;
        }

        /* 其它状态：直接用作主请求的最终结果（例如 403） */
        return (ngx_int_t) ctx->status;
    }

    /*
     * 第一次进入：创建上下文与子请求。
     */
    ctx = ngx_pcalloc(r->pool, sizeof(ngx_http_hello_subrequest_ctx_t));
    if (ctx == NULL) {
        return NGX_ERROR;
    }

    ps = ngx_pcalloc(r->pool, sizeof(ngx_http_post_subrequest_t));
    if (ps == NULL) {
        return NGX_ERROR;
    }
    ps->handler = ngx_http_hello_subrequest_done;
    ps->data = ctx;

    /*
     * 发起子请求：
     *   - uri 为内部 location；
     *   - args 传 &r->args，让子请求继承主请求的查询参数
     *     （注意：传 NULL 并不会自动继承，而是得到一个空的 args，
     *       这样 $arg_xxx 变量在子请求里会全部为空）；
     *   - ps 是完成回调；
     *   - NGX_HTTP_SUBREQUEST_WAITED 表示主请求会等待该子请求完成。
     */
    if (ngx_http_subrequest(r, &slcf->uri, &r->args, &sr, ps,
                            NGX_HTTP_SUBREQUEST_WAITED)
        != NGX_OK)
    {
        return NGX_ERROR;
    }

    /*
     * 给子请求一个“假的”请求体结构，避免它去读取客户端请求体，
     * 也避免真实请求体被意外关闭。
     */
    sr->request_body = ngx_pcalloc(r->pool, sizeof(ngx_http_request_body_t));
    if (sr->request_body == NULL) {
        return NGX_ERROR;
    }

    /* 鉴权子请求只需要状态码，不需要响应体 */
    sr->header_only = 1;

    ctx->subrequest = sr;

    /* 把上下文挂到主请求上 */
    ngx_http_set_ctx(r, ctx, ngx_http_hello_subrequest_module);

    /*
     * 返回 NGX_AGAIN：挂起阶段处理，等子请求完成后再恢复。
     */
    return NGX_AGAIN;
}


/* ----------------------------------------------------------------------------
 * 子请求完成回调。
 *
 * 注意：参数 r 是「子请求」，不是主请求（主请求是 r->parent）。
 * data 就是创建子请求时传入的 ps->data，即我们的 ctx。
 * -------------------------------------------------------------------------- */
static ngx_int_t
ngx_http_hello_subrequest_done(ngx_http_request_t *r, void *data,
    ngx_int_t rc)
{
    ngx_http_hello_subrequest_ctx_t  *ctx = data;

    /* 记录子请求的状态码，并标记完成 */
    ctx->done = 1;
    ctx->status = r->headers_out.status;

    return rc;
}
```

</details>

<!-- 本章代码 end:chapter7 -->

<a id="chapter-8"></a>
# Chapter 8 - 调试、常见问题与进阶路线

本章没有新代码，用于把前面 7 章串联起来，并给出定位问题、继续深入的方法。

## 一、模块的编译形态

| 形态 | 编译方式 | 加载方式 | 适用场景 |
| --- | --- | --- | --- |
| 静态模块 | `./configure --add-module=...` | 编进 nginx 二进制 | 生产、要求极致性能 |
| 动态模块 | `./configure --add-dynamic-module=...` | `load_module modules/xxx.so` | 开发调试、可选功能（本项目） |

动态模块必须加 `--with-compat`，并且**编译用的源码与运行中的 nginx 必须
完全一致**（同版本、同样的 `./configure` 参数）。否则会出现：

```text
nginx: [emerg] module "/.../xxx.so" is not binary compatible
```

## 二、调试手段

### 1. 日志（最常用）

```c
ngx_log_error(NGX_LOG_ERR,  r->connection->log, 0, "value=%V", &r->uri);
ngx_log_error(NGX_LOG_WARN, r->connection->log, 0, "%ui", n);
ngx_log_error(NGX_LOG_INFO, r->connection->log, 0, "debug msg");
```

`error_log logs/error.log info;` 打开 `info` 级别；`debug` 级别需要编译时加
`--with-debug`。

### 2. `ngx_log_debug*`（编译期开关，零成本）

```c
ngx_log_debug1(NGX_LOG_DEBUG_HTTP, r->connection->log, 0,
               "uri: %V", &r->uri);
ngx_log_debug2(NGX_LOG_DEBUG_HTTP, r->connection->log, 0,
               "status=%ui len=%uz", r->headers_out.status, len);
```

这套宏在不支持 debug 的构建里会被编译成空语句，**没有运行时开销**，
是阅读官方源码时最常看到的调试方式。

### 3. gdb 附加到 worker

```bash
# 编译时保留调试符号（默认带 -g）
./configure --with-debug --with-compat ...

# 只起一个 worker，方便调试
# nginx.conf: worker_processes 1;  master_process off;
gdb --args $HOME/nginx-inst/sbin/nginx -p $HOME/nginx-inst/ -c conf/nginx.conf
```

在 `ngx_http_hello_world_handler` 等函数上下断点即可。
`master_process off;` 让 nginx 在前台单进程运行，输出直接打在终端。

### 4. 配置检查

```bash
$HOME/nginx-inst/sbin/nginx -t -p $HOME/nginx-inst/     # 只检查配置
$HOME/nginx-inst/sbin/nginx -T -p $HOME/nginx-inst/     # 打印最终生效配置
```

## 三、常见问题速查

| 现象 | 排查方向 |
| --- | --- |
| `unknown directive` | `load_module` 没写 / 路径错；或指令的 `NGX_HTTP_*_CONF` 位没覆盖当前上下文 |
| `module is not binary compatible` | 源码版本或 configure 参数与 nginx 二进制不一致；确认加了 `--with-compat` |
| 段错误 | 多半是缓冲区越界、`ngx_str_t` 当成 C 字符串用、或过滤器没处理 `NULL`/特殊缓冲区 |
| `worker process ... exited on signal 11` | 看 `error.log` 里的 backtrace；用 gdb 复现 |
| 响应卡住/超时 | body filter 没继承 `last_buf`；或忘记调用 `ngx_http_next_*_filter()` |
| 改长度后响应被截断 | 忘了 `ngx_http_clear_content_length(r)` |
| 变量在 log 里为空 | 求值函数没设 `v->valid`；或在错误时机注册 |
| 阶段处理器不执行 | 更早的阶段（如 `return`）已经结束请求 |

## 四、核心 API 速记

### 内存池

```c
ngx_palloc(pool, size);        /* 不对齐（未清零） */
ngx_pnalloc(pool, size);       /* 不对齐 */
ngx_pcalloc(pool, size);       /* 对齐且清零 */
ngx_pfree(pool, p);            /* 一般不用，随 pool 回收 */
```

- `r->pool`：请求内存池，请求结束回收；
- `cf->pool`：配置内存池，reload 时回收；
- `ngx_cycle->pool`：进程级内存池。

### 字符串

```c
ngx_str_t s = ngx_string("abc");   /* 编译期算长度 */
ngx_str_set(&s, "abc");            /* 运行时赋静态串 */
ngx_str_null(&s);                  /* 置为空 */
ngx_strlow(dst, src, n);           /* 小写（没有 strupper） */
```

> `ngx_str_t` **不是**以 `\0` 结尾的 C 字符串，长度请看 `.len`。

### 缓冲区与链

```c
ngx_buf_t   *b = ngx_calloc_buf(r->pool);
b->pos = ...; b->last = ...;
b->memory = 1;                       /* 内存缓冲 */
b->last_buf = (r == r->main) ? 1 : 0;/* 整个响应最后一块 */
b->last_in_chain = 1;                /* 当前链最后一块 */

ngx_chain_t *cl = ngx_alloc_chain_link(r->pool);
cl->buf = b; cl->next = NULL;
```

### 配置合并宏

```c
ngx_conf_merge_value(dst, prev, default);        /* 数值 */
ngx_conf_merge_str_value(dst, prev, "default");  /* 字符串 */
ngx_conf_merge_off_value(dst, prev, default);    /* off_t */
ngx_conf_merge_size_value(dst, prev, default);   /* size_t */
ngx_conf_merge_uint_value(dst, prev, default);   /* ngx_uint_t */
ngx_conf_merge_ptr_value(dst, prev, default);    /* 指针 */
```

## 五、接下来学什么

1. **upstream / 负载均衡**：实现 `NGX_HTTP_UPSTREAM_MODULE`，自定义
   `round-robin`、`least_conn` 之外的调度算法（`ngx_http_upstream_rr_peer_t`
   等），参考官方 `ngx_http_upstream_ip_hash_module`。
2. **子请求取响应体**：本章第 7 章只取了状态码；用
   `NGX_HTTP_SUBREQUEST_IN_MEMORY` + body filter 捕获子请求响应体，
   可实现 `addition` 模块的效果。
3. **共享内存与定时器**：`ngx_shared_memory_add()`、`slab` 分配器、
   `ngx_event_t` 定时器，可实现限流、缓存、健康检查。
4. **upstream 与 proxy 模块**：自定义上游协议（如 gRPC、Dubbo）。
5. **阅读官方源码**：从 `ngx_http_*_filter_module.c`、
   `ngx_http_auth_request_module.c`、`ngx_http_sub_module.c` 开始。

## 六、官方资料

- Nginx 开发指南：<https://nginx.org/en/docs/dev/development_guide.html>
- 源码：<https://github.com/nginx/nginx>
- 邮件列表 / 社区模块：<https://nginx.org/en/community.html>

> 建议把开发指南通读一遍（本项目所有章节都可在指南里找到对应章节），
> 再对照 `src/http/modules/` 下的官方模块源码逐行阅读。

