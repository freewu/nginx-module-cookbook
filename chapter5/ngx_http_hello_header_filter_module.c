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
