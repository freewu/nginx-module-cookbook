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
<!-- 本章代码 begin:chapter3 -->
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
