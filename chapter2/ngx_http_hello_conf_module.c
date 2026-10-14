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
