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
<!-- 本章代码 begin:chapter7 -->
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
