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
